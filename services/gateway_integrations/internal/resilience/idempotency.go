package resilience

import (
	"bufio"
	"context"
	"crypto/sha256"
	"database/sql"
	"encoding/hex"
	"errors"
	"fmt"
	"net"
	"strconv"
	"strings"
	"sync"
	"time"
)

var ErrIdempotencyConflict = errors.New("idempotency key already committed with different payload")

type IdempotencyRecord struct {
	Key           string
	PayloadDigest string
	StatusCode    int
	ResponseBody  []byte
	CreatedAt     time.Time
}

// IdempotencyStore prevents duplicate M-PESA callbacks and duplicate B2B/B2C disbursements.
type IdempotencyStore interface {
	// CheckOrReserve returns (existingRecord, true, nil) if already committed with matching digest,
	// ErrIdempotencyConflict if digest differs, or (nil, false, nil) when freshly reserved.
	CheckOrReserve(ctx context.Context, key string, payload []byte) (*IdempotencyRecord, bool, error)
	Commit(ctx context.Context, key string, payload []byte, statusCode int, responseBody []byte) error
	Release(ctx context.Context, key string) error
}

func DigestPayload(payload []byte) string {
	sum := sha256.Sum256(payload)
	return hex.EncodeToString(sum[:])
}

// MemoryIdempotencyStore is a thread-safe in-memory store for unit tests and single-node verification.
type MemoryIdempotencyStore struct {
	mu      sync.Mutex
	records map[string]IdempotencyRecord
	inflight map[string]string
}

func NewMemoryIdempotencyStore() *MemoryIdempotencyStore {
	return &MemoryIdempotencyStore{
		records:  make(map[string]IdempotencyRecord),
		inflight: make(map[string]string),
	}
}

func (s *MemoryIdempotencyStore) CheckOrReserve(_ context.Context, key string, payload []byte) (*IdempotencyRecord, bool, error) {
	if key == "" {
		return nil, false, errors.New("idempotency key cannot be empty")
	}
	digest := DigestPayload(payload)

	s.mu.Lock()
	defer s.mu.Unlock()

	if rec, ok := s.records[key]; ok {
		if rec.PayloadDigest != digest {
			return nil, false, ErrIdempotencyConflict
		}
		cp := rec
		cp.ResponseBody = append([]byte(nil), rec.ResponseBody...)
		return &cp, true, nil
	}
	if inflightDigest, busy := s.inflight[key]; busy {
		if inflightDigest != digest {
			return nil, false, ErrIdempotencyConflict
		}
		return &IdempotencyRecord{
			Key:           key,
			PayloadDigest: digest,
			StatusCode:    202,
			ResponseBody:  []byte(`{"status":"IN_FLIGHT"}`),
		}, true, nil
	}
	s.inflight[key] = digest
	return nil, false, nil
}

func (s *MemoryIdempotencyStore) Commit(_ context.Context, key string, payload []byte, statusCode int, responseBody []byte) error {
	digest := DigestPayload(payload)
	s.mu.Lock()
	defer s.mu.Unlock()
	delete(s.inflight, key)
	s.records[key] = IdempotencyRecord{
		Key:           key,
		PayloadDigest: digest,
		StatusCode:    statusCode,
		ResponseBody:  append([]byte(nil), responseBody...),
		CreatedAt:     time.Now().UTC(),
	}
	return nil
}

func (s *MemoryIdempotencyStore) Release(_ context.Context, key string) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	delete(s.inflight, key)
	return nil
}

// PostgresIdempotencyStore persists distributed gateway idempotency keys in PostgreSQL 17.
type PostgresIdempotencyStore struct {
	db *sql.DB
}

func NewPostgresIdempotencyStore(db *sql.DB) *PostgresIdempotencyStore {
	return &PostgresIdempotencyStore{db: db}
}

func (p *PostgresIdempotencyStore) EnsureTable(ctx context.Context) error {
	_, err := p.db.ExecContext(ctx, `
		CREATE TABLE IF NOT EXISTS gateway_idempotency_keys (
			idem_key        TEXT PRIMARY KEY,
			payload_digest  TEXT NOT NULL,
			status_code     INTEGER NOT NULL DEFAULT 0,
			response_body   BYTEA NOT NULL DEFAULT ''::bytea,
			committed       BOOLEAN NOT NULL DEFAULT FALSE,
			created_at      TIMESTAMPTZ NOT NULL DEFAULT now()
		)`)
	return err
}

func (p *PostgresIdempotencyStore) CheckOrReserve(ctx context.Context, key string, payload []byte) (*IdempotencyRecord, bool, error) {
	digest := DigestPayload(payload)
	res, err := p.db.ExecContext(ctx, `
		INSERT INTO gateway_idempotency_keys (idem_key, payload_digest, committed)
		VALUES ($1, $2, FALSE)
		ON CONFLICT (idem_key) DO NOTHING`, key, digest)
	if err != nil {
		return nil, false, err
	}
	affected, err := res.RowsAffected()
	if err != nil {
		return nil, false, err
	}
	if affected == 1 {
		return nil, false, nil
	}

	var storedDigest string
	var statusCode int
	var body []byte
	var committed bool
	var created time.Time
	err = p.db.QueryRowContext(ctx, `
		SELECT payload_digest, status_code, response_body, committed, created_at
		FROM gateway_idempotency_keys
		WHERE idem_key = $1`, key).Scan(&storedDigest, &statusCode, &body, &committed, &created)
	if err != nil {
		return nil, false, err
	}
	if storedDigest != digest {
		return nil, false, ErrIdempotencyConflict
	}
	if !committed {
		statusCode = 202
		body = []byte(`{"status":"IN_FLIGHT"}`)
	}
	return &IdempotencyRecord{
		Key:           key,
		PayloadDigest: storedDigest,
		StatusCode:    statusCode,
		ResponseBody:  body,
		CreatedAt:     created,
	}, true, nil
}

func (p *PostgresIdempotencyStore) Commit(ctx context.Context, key string, payload []byte, statusCode int, responseBody []byte) error {
	digest := DigestPayload(payload)
	_, err := p.db.ExecContext(ctx, `
		UPDATE gateway_idempotency_keys
		SET status_code = $2, response_body = $3, committed = TRUE
		WHERE idem_key = $1 AND payload_digest = $4`,
		key, statusCode, responseBody, digest)
	return err
}

func (p *PostgresIdempotencyStore) Release(ctx context.Context, key string) error {
	_, err := p.db.ExecContext(ctx, `
		DELETE FROM gateway_idempotency_keys WHERE idem_key = $1 AND committed = FALSE`, key)
	return err
}

// RedisRESPIdempotencyStore implements atomic distributed idempotency via raw Redis RESP (SET key val NX EX).
type RedisRESPIdempotencyStore struct {
	addr string
	ttl  time.Duration
}

func NewRedisRESPIdempotencyStore(addr string, ttl time.Duration) *RedisRESPIdempotencyStore {
	if ttl <= 0 {
		ttl = 24 * time.Hour
	}
	return &RedisRESPIdempotencyStore{addr: addr, ttl: ttl}
}

func (r *RedisRESPIdempotencyStore) execRESP(ctx context.Context, args ...string) (string, error) {
	dialer := net.Dialer{Timeout: 3 * time.Second}
	conn, err := dialer.DialContext(ctx, "tcp", r.addr)
	if err != nil {
		return "", err
	}
	defer conn.Close()

	var sb strings.Builder
	sb.WriteString(fmt.Sprintf("*%d\r\n", len(args)))
	for _, a := range args {
		sb.WriteString(fmt.Sprintf("$%d\r\n%s\r\n", len(a), a))
	}
	if _, err := conn.Write([]byte(sb.String())); err != nil {
		return "", err
	}
	reader := bufio.NewReader(conn)
	line, err := reader.ReadString('\n')
	if err != nil {
		return "", err
	}
	line = strings.TrimRight(line, "\r\n")
	if strings.HasPrefix(line, "-") {
		return "", errors.New(strings.TrimPrefix(line, "-"))
	}
	if strings.HasPrefix(line, "$") {
		n, _ := strconv.Atoi(strings.TrimPrefix(line, "$"))
		if n < 0 {
			return "", nil
		}
		buf := make([]byte, n+2)
		if _, err := reader.Read(buf); err != nil {
			return "", err
		}
		return string(buf[:n]), nil
	}
	return line, nil
}

func (r *RedisRESPIdempotencyStore) CheckOrReserve(ctx context.Context, key string, payload []byte) (*IdempotencyRecord, bool, error) {
	digest := DigestPayload(payload)
	ttlSec := strconv.FormatInt(int64(r.ttl.Seconds()), 10)
	redisKey := "shopy:idem:" + key
	reply, err := r.execRESP(ctx, "SET", redisKey, "LOCK:"+digest, "NX", "EX", ttlSec)
	if err != nil {
		return nil, false, err
	}
	if reply == "+OK" {
		return nil, false, nil
	}
	existing, err := r.execRESP(ctx, "GET", redisKey)
	if err != nil {
		return nil, false, err
	}
	parts := strings.SplitN(existing, ":", 3)
	if len(parts) < 2 || parts[1] != digest {
		return nil, false, ErrIdempotencyConflict
	}
	if parts[0] == "LOCK" {
		return &IdempotencyRecord{
			Key:           key,
			PayloadDigest: digest,
			StatusCode:    202,
			ResponseBody:  []byte(`{"status":"IN_FLIGHT"}`),
		}, true, nil
	}
	return &IdempotencyRecord{
		Key:           key,
		PayloadDigest: digest,
		StatusCode:    200,
		ResponseBody:  []byte(parts[2]),
	}, true, nil
}

func (r *RedisRESPIdempotencyStore) Commit(ctx context.Context, key string, payload []byte, _ int, responseBody []byte) error {
	digest := DigestPayload(payload)
	ttlSec := strconv.FormatInt(int64(r.ttl.Seconds()), 10)
	_, err := r.execRESP(ctx, "SET", "shopy:idem:"+key, "DONE:"+digest+":"+string(responseBody), "EX", ttlSec)
	return err
}

func (r *RedisRESPIdempotencyStore) Release(ctx context.Context, key string) error {
	_, err := r.execRESP(ctx, "DEL", "shopy:idem:"+key)
	return err
}

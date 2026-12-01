package resilience

import (
	"crypto/ed25519"
	"crypto/hmac"
	"crypto/rand"
	"crypto/sha256"
	"crypto/subtle"
	"crypto/tls"
	"crypto/x509"
	"encoding/hex"
	"errors"
	"fmt"
	"net/http"
	"strconv"
	"strings"
	"time"
)

const (
	HeaderServiceID = "X-Shopy-Service-Id"
	HeaderTimestamp = "X-Shopy-Timestamp"
	HeaderNonce     = "X-Shopy-Nonce"
	HeaderEd25519   = "X-Shopy-Ed25519-Sig"
)

var (
	ErrUnauthorizedService = errors.New("unauthorized mTLS or Ed25519 service token")
	ErrWebhookSignature    = errors.New("invalid webhook HMAC signature")
)

// BuildMTLSServerConfig configures strict TLS 1.3 with mandatory client certificate verification.
func BuildMTLSServerConfig(serverCert tls.Certificate, clientCAPool *x509.CertPool) *tls.Config {
	return &tls.Config{
		MinVersion:   tls.VersionTLS13,
		Certificates: []tls.Certificate{serverCert},
		ClientCAs:    clientCAPool,
		ClientAuth:   tls.RequireAndVerifyClientCert,
	}
}

// BuildMTLSClientConfig configures strict TLS 1.3 client mutual authentication.
func BuildMTLSClientConfig(clientCert tls.Certificate, rootCAPool *x509.CertPool, serverName string) *tls.Config {
	return &tls.Config{
		MinVersion:   tls.VersionTLS13,
		Certificates: []tls.Certificate{clientCert},
		RootCAs:      rootCAPool,
		ServerName:   serverName,
	}
}

// SignServiceHeaders attaches short-lived Ed25519 zero-trust service auth headers to an HTTP request.
func SignServiceHeaders(req *http.Request, serviceID string, priv ed25519.PrivateKey, body []byte, now time.Time) error {
	if len(priv) != ed25519.PrivateKeySize {
		return ErrUnauthorizedService
	}
	var nonceBytes [12]byte
	if _, err := rand.Read(nonceBytes[:]); err != nil {
		return err
	}
	tsStr := strconv.FormatInt(now.UTC().Unix(), 10)
	nonceHex := hex.EncodeToString(nonceBytes[:])
	msg := canonicalServiceAuthBytes(serviceID, tsStr, nonceHex, req.Method, req.URL.Path, body)
	sig := ed25519.Sign(priv, msg)

	req.Header.Set(HeaderServiceID, serviceID)
	req.Header.Set(HeaderTimestamp, tsStr)
	req.Header.Set(HeaderNonce, nonceHex)
	req.Header.Set(HeaderEd25519, hex.EncodeToString(sig))
	return nil
}

// VerifyServiceHeaders validates Ed25519 service signature and 60-second anti-replay window.
func VerifyServiceHeaders(
	hdr http.Header,
	method, path string,
	body []byte,
	trustedKeys map[string]ed25519.PublicKey,
	now time.Time,
) (string, error) {
	svcID := hdr.Get(HeaderServiceID)
	tsStr := hdr.Get(HeaderTimestamp)
	nonceHex := hdr.Get(HeaderNonce)
	sigHex := hdr.Get(HeaderEd25519)

	pub, ok := trustedKeys[svcID]
	if !ok || len(pub) != ed25519.PublicKeySize || nonceHex == "" {
		return "", ErrUnauthorizedService
	}
	ts, err := strconv.ParseInt(tsStr, 10, 64)
	if err != nil {
		return "", ErrUnauthorizedService
	}
	diff := now.UTC().Unix() - ts
	if diff < -60 || diff > 60 {
		return "", fmt.Errorf("%w: timestamp outside 60s window", ErrUnauthorizedService)
	}
	sig, err := hex.DecodeString(sigHex)
	if err != nil || len(sig) != ed25519.SignatureSize {
		return "", ErrUnauthorizedService
	}

	msg := canonicalServiceAuthBytes(svcID, tsStr, nonceHex, method, path, body)
	if !ed25519.Verify(pub, msg, sig) {
		return "", ErrUnauthorizedService
	}
	return svcID, nil
}

func canonicalServiceAuthBytes(serviceID, ts, nonce, method, path string, body []byte) []byte {
	bodySum := sha256.Sum256(body)
	return []byte(fmt.Sprintf("%s|%s|%s|%s|%s|%x", serviceID, ts, nonce, method, path, bodySum))
}

// VerifyHMACSHA256Hex verifies a hex-encoded HMAC-SHA256 header (with optional "sha256=" prefix).
func VerifyHMACSHA256Hex(secret, payload []byte, providedHeader string) error {
	cleaned := strings.TrimSpace(providedHeader)
	cleaned = strings.TrimPrefix(cleaned, "sha256=")
	provided, err := hex.DecodeString(cleaned)
	if err != nil || len(provided) != sha256.Size {
		return ErrWebhookSignature
	}
	mac := hmac.New(sha256.New, secret)
	mac.Write(payload)
	expected := mac.Sum(nil)
	if subtle.ConstantTimeCompare(provided, expected) != 1 {
		return ErrWebhookSignature
	}
	return nil
}

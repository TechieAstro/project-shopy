package resilience

import (
	"context"
	"errors"
	"sync"
	"time"
)

var (
	ErrCircuitOpen    = errors.New("circuit breaker is open")
	ErrRateLimited    = errors.New("token bucket rate limit exceeded")
	ErrRetriesExhaust = errors.New("operation failed after exponential backoff retries")
)

type CircuitState int

const (
	StateClosed CircuitState = iota
	StateOpen
	StateHalfOpen
)

// CircuitBreaker implements Closed -> Open -> HalfOpen state transitions with exponential cooldown backoff.
type CircuitBreaker struct {
	mu               sync.Mutex
	state            CircuitState
	failures         int
	openCount        int
	failureThreshold int
	baseCooldown     time.Duration
	maxCooldown      time.Duration
	openedAt         time.Time
	nowFn            func() time.Time
}

func NewCircuitBreaker(failureThreshold int, baseCooldown, maxCooldown time.Duration) *CircuitBreaker {
	return NewCircuitBreakerWithClock(failureThreshold, baseCooldown, maxCooldown, time.Now)
}

func NewCircuitBreakerWithClock(
	failureThreshold int,
	baseCooldown, maxCooldown time.Duration,
	nowFn func() time.Time,
) *CircuitBreaker {
	if failureThreshold < 1 {
		failureThreshold = 3
	}
	if baseCooldown <= 0 {
		baseCooldown = 100 * time.Millisecond
	}
	if maxCooldown < baseCooldown {
		maxCooldown = baseCooldown
	}
	return &CircuitBreaker{
		state:            StateClosed,
		failureThreshold: failureThreshold,
		baseCooldown:     baseCooldown,
		maxCooldown:      maxCooldown,
		nowFn:            nowFn,
	}
}

func (cb *CircuitBreaker) currentCooldownLocked() time.Duration {
	shift := cb.openCount - 1
	if shift < 0 {
		shift = 0
	}
	if shift > 10 {
		shift = 10
	}
	cd := cb.baseCooldown << shift
	if cd > cb.maxCooldown || cd <= 0 {
		return cb.maxCooldown
	}
	return cd
}

func (cb *CircuitBreaker) State() CircuitState {
	cb.mu.Lock()
	defer cb.mu.Unlock()
	if cb.state == StateOpen && cb.nowFn().Sub(cb.openedAt) >= cb.currentCooldownLocked() {
		cb.state = StateHalfOpen
	}
	return cb.state
}

func (cb *CircuitBreaker) AllowRequest() bool {
	cb.mu.Lock()
	defer cb.mu.Unlock()
	switch cb.state {
	case StateClosed:
		return true
	case StateOpen:
		if cb.nowFn().Sub(cb.openedAt) >= cb.currentCooldownLocked() {
			cb.state = StateHalfOpen
			return true
		}
		return false
	case StateHalfOpen:
		return true
	default:
		return false
	}
}

func (cb *CircuitBreaker) RecordSuccess() {
	cb.mu.Lock()
	defer cb.mu.Unlock()
	cb.state = StateClosed
	cb.failures = 0
	cb.openCount = 0
}

func (cb *CircuitBreaker) RecordFailure() {
	cb.mu.Lock()
	defer cb.mu.Unlock()
	cb.failures++
	if cb.state == StateHalfOpen || cb.failures >= cb.failureThreshold {
		cb.state = StateOpen
		cb.openedAt = cb.nowFn()
		cb.openCount++
	}
}

// Execute runs fn guarded by the circuit breaker and optional token bucket, retrying transient
// errors with exponential backoff up to maxAttempts.
func ExecuteWithBackoff(
	ctx context.Context,
	cb *CircuitBreaker,
	tb *TokenBucket,
	maxAttempts int,
	initialBackoff time.Duration,
	fn func(context.Context) error,
) error {
	if maxAttempts < 1 {
		maxAttempts = 1
	}
	backoff := initialBackoff
	var lastErr error

	for attempt := 0; attempt < maxAttempts; attempt++ {
		if ctx.Err() != nil {
			return ctx.Err()
		}
		if tb != nil && !tb.Allow() {
			return ErrRateLimited
		}
		if cb != nil && !cb.AllowRequest() {
			return ErrCircuitOpen
		}

		err := fn(ctx)
		if err == nil {
			if cb != nil {
				cb.RecordSuccess()
			}
			return nil
		}
		lastErr = err
		if cb != nil {
			cb.RecordFailure()
		}
		if attempt+1 < maxAttempts && backoff > 0 {
			timer := time.NewTimer(backoff)
			select {
			case <-ctx.Done():
				timer.Stop()
				return ctx.Err()
			case <-timer.C:
			}
			backoff *= 2
		}
	}
	if lastErr != nil {
		return errors.Join(ErrRetriesExhaust, lastErr)
	}
	return ErrRetriesExhaust
}

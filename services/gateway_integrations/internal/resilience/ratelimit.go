package resilience

import (
	"sync"
	"time"
)

// TokenBucket implements a thread-safe monotonic token-bucket rate limiter.
type TokenBucket struct {
	mu         sync.Mutex
	capacity   float64
	tokens     float64
	refillRate float64 // tokens per second
	lastRefill time.Time
	nowFn      func() time.Time
}

// NewTokenBucket creates a rate limiter allowing bursts up to `capacity` and sustained `ratePerSec`.
func NewTokenBucket(capacity int, ratePerSec float64) *TokenBucket {
	return NewTokenBucketWithClock(capacity, ratePerSec, time.Now)
}

// NewTokenBucketWithClock creates a deterministic clock-injectable token bucket for testing.
func NewTokenBucketWithClock(capacity int, ratePerSec float64, nowFn func() time.Time) *TokenBucket {
	if capacity < 1 {
		capacity = 1
	}
	if ratePerSec <= 0 {
		ratePerSec = 1
	}
	return &TokenBucket{
		capacity:   float64(capacity),
		tokens:     float64(capacity),
		refillRate: ratePerSec,
		lastRefill: nowFn(),
		nowFn:      nowFn,
	}
}

// Allow attempts to consume 1 token without blocking.
func (tb *TokenBucket) Allow() bool {
	tb.mu.Lock()
	defer tb.mu.Unlock()

	now := tb.nowFn()
	if now.After(tb.lastRefill) {
		elapsed := now.Sub(tb.lastRefill).Seconds()
		tb.tokens += elapsed * tb.refillRate
		if tb.tokens > tb.capacity {
			tb.tokens = tb.capacity
		}
		tb.lastRefill = now
	}
	if tb.tokens >= 1.0 {
		tb.tokens -= 1.0
		return true
	}
	return false
}

// Package ratelimit provides two small in-memory guards used by the HTTP
// layer: a token bucket per key (IP / email) and a failure tracker that
// temporarily locks an account after repeated bad passwords.
//
// Everything here is process-local and resets on restart. That is acceptable
// for a single-instance deployment; it is not a substitute for a WAF.
package ratelimit

import (
	"context"
	"sync"
	"time"
)

type bucket struct {
	tokens float64
	last   time.Time
}

// Limiter is a keyed token bucket.
type Limiter struct {
	mu      sync.Mutex
	buckets map[string]*bucket
	now     func() time.Time
	idleTTL time.Duration
}

// New returns a limiter with the given idle-entry TTL.
func New(idleTTL time.Duration) *Limiter {
	if idleTTL <= 0 {
		idleTTL = 10 * time.Minute
	}
	return &Limiter{
		buckets: make(map[string]*bucket),
		now:     time.Now,
		idleTTL: idleTTL,
	}
}

// Allow consumes one token for key.
//
// burst is the bucket size (maximum instantaneous requests), refill is the
// sustained rate in tokens per second.
func (l *Limiter) Allow(key string, burst, refill float64) bool {
	if burst <= 0 {
		return false
	}
	now := l.now()

	l.mu.Lock()
	defer l.mu.Unlock()

	b, ok := l.buckets[key]
	if !ok {
		l.buckets[key] = &bucket{tokens: burst - 1, last: now}
		return true
	}

	elapsed := now.Sub(b.last).Seconds()
	if elapsed > 0 {
		b.tokens += elapsed * refill
		if b.tokens > burst {
			b.tokens = burst
		}
		b.last = now
	}
	if b.tokens < 1 {
		return false
	}
	b.tokens--
	return true
}

// RunGC drops buckets that have been idle longer than the TTL.
// It blocks until ctx is cancelled.
func (l *Limiter) RunGC(ctx context.Context, every time.Duration) {
	if every <= 0 {
		every = time.Minute
	}
	t := time.NewTicker(every)
	defer t.Stop()
	for {
		select {
		case <-ctx.Done():
			return
		case <-t.C:
			cutoff := l.now().Add(-l.idleTTL)
			l.mu.Lock()
			for k, b := range l.buckets {
				if b.last.Before(cutoff) {
					delete(l.buckets, k)
				}
			}
			l.mu.Unlock()
		}
	}
}

// Failures tracks consecutive credential failures and locks a key for a
// fixed window once the limit is reached.
type Failures struct {
	mu      sync.Mutex
	entries map[string]*failEntry
	now     func() time.Time
}

type failEntry struct {
	count     int
	lockedTo  time.Time
	lastTouch time.Time
}

// NewFailures returns an empty tracker.
func NewFailures() *Failures {
	return &Failures{entries: make(map[string]*failEntry), now: time.Now}
}

// Locked reports whether key is currently locked out.
func (f *Failures) Locked(key string) bool {
	f.mu.Lock()
	defer f.mu.Unlock()
	e, ok := f.entries[key]
	if !ok {
		return false
	}
	return f.now().Before(e.lockedTo)
}

// Fail records one failure and returns true if the key is now locked.
func (f *Failures) Fail(key string, limit int, lockFor time.Duration) bool {
	if limit <= 0 {
		return false
	}
	now := f.now()

	f.mu.Lock()
	defer f.mu.Unlock()

	e, ok := f.entries[key]
	if !ok {
		e = &failEntry{}
		f.entries[key] = e
	}
	e.lastTouch = now
	e.count++
	if e.count >= limit {
		e.lockedTo = now.Add(lockFor)
		e.count = 0
		return true
	}
	return false
}

// Reset clears the failure state for a key (call on successful login).
func (f *Failures) Reset(key string) {
	f.mu.Lock()
	delete(f.entries, key)
	f.mu.Unlock()
}

// RunGC forgets idle entries.
func (f *Failures) RunGC(ctx context.Context, every, idleTTL time.Duration) {
	if every <= 0 {
		every = time.Minute
	}
	if idleTTL <= 0 {
		idleTTL = time.Hour
	}
	t := time.NewTicker(every)
	defer t.Stop()
	for {
		select {
		case <-ctx.Done():
			return
		case <-t.C:
			cutoff := f.now().Add(-idleTTL)
			f.mu.Lock()
			for k, e := range f.entries {
				if e.lastTouch.Before(cutoff) && f.now().After(e.lockedTo) {
					delete(f.entries, k)
				}
			}
			f.mu.Unlock()
		}
	}
}

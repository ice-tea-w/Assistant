package httpapi

import (
	"context"
	"log/slog"
	"net"
	"net/http"
	"runtime/debug"
	"strings"
	"time"

	"assistant/account/internal/auth"
	"assistant/account/internal/store"
)

type ctxKey int

const authCtxKey ctxKey = iota

// authContext is what requireAuth attaches to the request context.
type authContext struct {
	User  *store.User
	Token *store.Token
}

func userFrom(r *http.Request) *authContext {
	v, _ := r.Context().Value(authCtxKey).(*authContext)
	return v
}

func bearerToken(r *http.Request) string {
	h := r.Header.Get("Authorization")
	const prefix = "Bearer "
	if len(h) <= len(prefix) || !strings.EqualFold(h[:len(prefix)], prefix) {
		return ""
	}
	return strings.TrimSpace(h[len(prefix):])
}

// clientIP returns the TCP peer address. X-Forwarded-For is intentionally
// ignored: with no trusted proxy in front, trusting it would let any client
// forge its own rate-limit key.
func clientIP(r *http.Request) string {
	host, _, err := net.SplitHostPort(r.RemoteAddr)
	if err != nil {
		return r.RemoteAddr
	}
	return host
}

func (a *API) securityHeaders(next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("X-Content-Type-Options", "nosniff")
		w.Header().Set("Cache-Control", "no-store")
		w.Header().Set("Referrer-Policy", "no-referrer")
		if r.TLS != nil {
			w.Header().Set("Strict-Transport-Security", "max-age=31536000")
		}
		next.ServeHTTP(w, r)
	})
}

type statusWriter struct {
	http.ResponseWriter
	status int
	bytes  int
}

func (w *statusWriter) WriteHeader(code int) {
	if w.status == 0 {
		w.status = code
	}
	w.ResponseWriter.WriteHeader(code)
}

func (w *statusWriter) Write(b []byte) (int, error) {
	if w.status == 0 {
		w.status = http.StatusOK
	}
	n, err := w.ResponseWriter.Write(b)
	w.bytes += n
	return n, err
}

func (a *API) logRequests(next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		start := time.Now()
		sw := &statusWriter{ResponseWriter: w}
		next.ServeHTTP(sw, r)
		if sw.status == 0 {
			sw.status = http.StatusOK
		}
		a.log.Log(r.Context(), slog.LevelInfo, "http",
			"method", r.Method,
			"path", r.URL.Path,
			"status", sw.status,
			"bytes", sw.bytes,
			"ip", clientIP(r),
			"dur_ms", time.Since(start).Milliseconds(),
		)
	})
}

func (a *API) recoverPanics(next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		defer func() {
			if v := recover(); v != nil {
				a.log.Error("panic in handler",
					"path", r.URL.Path,
					"panic", v,
					"stack", string(debug.Stack()))
				// If the handler already wrote a header we cannot fix it,
				// but net/http will just drop the connection.
				a.fail(w, http.StatusInternalServerError, codeInternal, "服务器内部错误")
			}
		}()
		next.ServeHTTP(w, r)
	})
}

// requireAuth validates an access token and puts the user on the context.
func (a *API) requireAuth(next http.HandlerFunc) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		raw := bearerToken(r)
		if raw == "" {
			a.fail(w, http.StatusUnauthorized, codeUnauthorized, "缺少访问令牌")
			return
		}
		ctx := r.Context()
		tok, err := a.store.TokenByDigest(ctx, auth.HashToken(raw))
		if err != nil {
			a.fail(w, http.StatusUnauthorized, codeUnauthorized, "访问令牌无效")
			return
		}
		if tok.Kind != store.KindAccess || tok.Revoked() || tok.ExpiresAt <= a.now().Unix() {
			a.fail(w, http.StatusUnauthorized, codeUnauthorized, "访问令牌已失效")
			return
		}
		u, err := a.store.UserByID(ctx, tok.UserID)
		if err != nil || u.Status != "active" {
			a.fail(w, http.StatusUnauthorized, codeUnauthorized, "账号不可用")
			return
		}
		r = r.WithContext(context.WithValue(ctx, authCtxKey, &authContext{User: u, Token: tok}))
		next(w, r)
	}
}

// audit writes best-effort; a broken audit table must not fail the request.
func (a *API) audit(ctx context.Context, event, userID, deviceID, ip, detail string) {
	err := a.store.AppendAudit(ctx, store.AuditEntry{
		Event:    event,
		UserID:   userID,
		DeviceID: deviceID,
		IP:       ip,
		Detail:   detail,
	})
	if err != nil {
		a.log.Warn("写审计日志失败", "event", event, "err", err)
	}
}

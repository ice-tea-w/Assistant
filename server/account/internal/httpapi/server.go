package httpapi

import (
	"context"
	"log/slog"
	"net/http"
	"time"

	"assistant/account/internal/auth"
	"assistant/account/internal/config"
	"assistant/account/internal/ratelimit"
	"assistant/account/internal/store"
)

// argonConcurrency caps simultaneous Argon2id computations.
//
// m=19 MiB each; three in flight is ~57 MiB of transient allocation, which is
// all a 2 GiB Windows host can spare after the OS. Requests beyond the cap get
// 429 immediately — queueing them would just move the memory spike, not avoid it.
const argonConcurrency = 3

// API holds every dependency the handlers need.
type API struct {
	store    *store.Store
	cfg      *config.Config
	log      *slog.Logger
	limiter  *ratelimit.Limiter
	failures *ratelimit.Failures
	argonSem chan struct{}

	// dummyHash is verified when the account does not exist so that a failed
	// login costs the same wall time either way (defeats user enumeration by
	// timing).
	dummyHash string

	// now is a seam for tests.
	now func() time.Time

	startedAt int64
}

// New builds the API. It pre-computes the dummy hash, which costs one Argon2id
// run (~30 ms) at startup.
func New(st *store.Store, cfg *config.Config, log *slog.Logger) (*API, error) {
	dummy, err := auth.HashPassword("timing-equalisation-dummy-password")
	if err != nil {
		return nil, err
	}
	return &API{
		store:     st,
		cfg:       cfg,
		log:       log,
		limiter:   ratelimit.New(10 * time.Minute),
		failures:  ratelimit.NewFailures(),
		argonSem:  make(chan struct{}, argonConcurrency),
		dummyHash: dummy,
		now:       time.Now,
		startedAt: time.Now().Unix(),
	}, nil
}

// Handler returns the fully wrapped HTTP handler.
func (a *API) Handler() http.Handler {
	mux := http.NewServeMux()

	mux.HandleFunc("GET /healthz", a.handleHealth)

	mux.HandleFunc("POST /v1/auth/register", a.handleRegister)
	mux.HandleFunc("POST /v1/auth/login", a.handleLogin)
	mux.HandleFunc("POST /v1/auth/refresh", a.handleRefresh)
	mux.HandleFunc("POST /v1/auth/logout", a.requireAuth(a.handleLogout))

	mux.HandleFunc("GET /v1/me", a.requireAuth(a.handleMe))

	mux.HandleFunc("GET /v1/devices", a.requireAuth(a.handleListDevices))
	mux.HandleFunc("POST /v1/devices/self/addr", a.requireAuth(a.handleSetAddr))
	mux.HandleFunc("POST /v1/devices/{id}/approve", a.requireAuth(a.handleApproveDevice))
	mux.HandleFunc("DELETE /v1/devices/{id}", a.requireAuth(a.handleDeleteDevice))

	mux.HandleFunc("/", a.handleNotFound)

	var h http.Handler = mux
	h = a.recoverPanics(h)
	h = a.logRequests(h)
	h = a.securityHeaders(h)
	return h
}

// StartBackgroundGC runs the limiters' cleanup loops until ctx is cancelled.
func (a *API) StartBackgroundGC(ctx context.Context) {
	go a.limiter.RunGC(ctx, time.Minute)
	go a.failures.RunGC(ctx, time.Minute, time.Hour)
}

type healthResponse struct {
	OK        bool   `json:"ok"`
	Version   string `json:"version"`
	DBOk      bool   `json:"dbOk"`
	StartedAt int64  `json:"startedAt"`
}

func (a *API) handleHealth(w http.ResponseWriter, r *http.Request) {
	ctx, cancel := context.WithTimeout(r.Context(), 2*time.Second)
	defer cancel()

	dbOK := a.store.Ping(ctx) == nil
	status := http.StatusOK
	if !dbOK {
		status = http.StatusServiceUnavailable
	}
	writeJSON(w, status, healthResponse{
		OK:        dbOK,
		Version:   a.cfg.Version,
		DBOk:      dbOK,
		StartedAt: a.startedAt,
	})
}

func (a *API) handleNotFound(w http.ResponseWriter, r *http.Request) {
	a.fail(w, http.StatusNotFound, codeNotFound, "接口不存在")
}

// acquireArgon reserves one Argon2 slot without blocking.
func (a *API) acquireArgon() (release func(), ok bool) {
	select {
	case a.argonSem <- struct{}{}:
		return func() { <-a.argonSem }, true
	default:
		return func() {}, false
	}
}

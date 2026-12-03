package main

import (
	"context"
	"errors"
	"fmt"
	"io"
	"log/slog"
	"net/http"
	"os"
	"os/signal"
	"path/filepath"
	"syscall"
	"time"

	"assistant/account/internal/config"
	"assistant/account/internal/httpapi"
	"assistant/account/internal/store"
)

// version is overridden at build time:
//
//	go build -ldflags "-X main.version=0.1.0" ./cmd/account
var version = "0.1.0-dev"

func main() {
	cfg, err := config.Load(version)
	if err != nil {
		fmt.Fprintln(os.Stderr, "配置错误:", err)
		os.Exit(2)
	}

	if cfg.ShowVersion {
		fmt.Println(version)
		return
	}

	// A Windows service starts in C:\Windows\System32, so relative paths would
	// land there. Anchor them to the executable's directory instead.
	anchorPaths(cfg)

	serviceMode := isServiceMode()
	logger, closeLog := newLogger(cfg, serviceMode)
	defer closeLog()

	if cfg.Backup != "" {
		if err := runBackup(cfg, logger); err != nil {
			logger.Error("备份失败", "err", err)
			os.Exit(1)
		}
		return
	}

	logger.Info("启动",
		"version", cfg.Version,
		"db", cfg.DBPath,
		"tls", cfg.TLSEnabled(),
		"service", serviceMode,
	)

	ran, err := runAsService(cfg, logger)
	if err != nil {
		logger.Error("服务模式运行失败", "err", err)
		os.Exit(1)
	}
	if ran {
		return
	}

	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()

	if err := runServer(ctx, cfg, logger); err != nil {
		logger.Error("服务退出", "err", err)
		os.Exit(1)
	}
}

func anchorPaths(cfg *config.Config) {
	exe, err := os.Executable()
	if err != nil {
		return
	}
	base := filepath.Dir(exe)
	if !filepath.IsAbs(cfg.DBPath) {
		cfg.DBPath = filepath.Join(base, cfg.DBPath)
	}
	if cfg.TLSCert != "" && !filepath.IsAbs(cfg.TLSCert) {
		cfg.TLSCert = filepath.Join(base, cfg.TLSCert)
	}
	if cfg.TLSKey != "" && !filepath.IsAbs(cfg.TLSKey) {
		cfg.TLSKey = filepath.Join(base, cfg.TLSKey)
	}
	if cfg.Backup != "" && !filepath.IsAbs(cfg.Backup) {
		cfg.Backup = filepath.Join(base, cfg.Backup)
	}
}

func newLogger(cfg *config.Config, toFile bool) (*slog.Logger, func()) {
	level := slog.LevelInfo
	if cfg.Debug {
		level = slog.LevelDebug
	}

	var w io.Writer = os.Stdout
	closer := func() {}

	if toFile {
		dir := filepath.Join(filepath.Dir(cfg.DBPath), "logs")
		if err := os.MkdirAll(dir, 0o755); err == nil {
			name := filepath.Join(dir, "account-"+time.Now().Format("20060102")+".log")
			if f, err := os.OpenFile(name, os.O_CREATE|os.O_APPEND|os.O_WRONLY, 0o600); err == nil {
				w = f
				closer = func() { _ = f.Close() }
			}
		}
	}

	h := slog.NewTextHandler(w, &slog.HandlerOptions{Level: level})
	return slog.New(h), closer
}

func runBackup(cfg *config.Config, logger *slog.Logger) error {
	st, err := store.Open(cfg.DBPath)
	if err != nil {
		return err
	}
	defer st.Close()

	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Minute)
	defer cancel()

	if err := st.Backup(ctx, cfg.Backup); err != nil {
		return err
	}
	logger.Info("备份完成", "dest", cfg.Backup)
	return nil
}

// runServer blocks until ctx is cancelled or the listener fails.
func runServer(ctx context.Context, cfg *config.Config, logger *slog.Logger) error {
	st, err := store.Open(cfg.DBPath)
	if err != nil {
		return err
	}
	defer st.Close()

	api, err := httpapi.New(st, cfg, logger)
	if err != nil {
		return err
	}
	api.StartBackgroundGC(ctx)

	srv := &http.Server{
		Addr:              cfg.Addr,
		Handler:           api.Handler(),
		ReadHeaderTimeout: 10 * time.Second,
		ReadTimeout:       30 * time.Second,
		WriteTimeout:      30 * time.Second,
		IdleTimeout:       120 * time.Second,
		MaxHeaderBytes:    1 << 20,
	}

	errCh := make(chan error, 1)
	go func() {
		if cfg.TLSEnabled() {
			logger.Info("HTTPS 监听", "addr", cfg.Addr)
			errCh <- srv.ListenAndServeTLS(cfg.TLSCert, cfg.TLSKey)
			return
		}
		logger.Warn("HTTP 监听（未启用 TLS，仅限回环调试或前置反向代理）", "addr", cfg.Addr)
		errCh <- srv.ListenAndServe()
	}()

	go func() {
		<-ctx.Done()
		shutdownCtx, cancel := context.WithTimeout(context.Background(), 15*time.Second)
		defer cancel()
		if err := srv.Shutdown(shutdownCtx); err != nil {
			logger.Warn("优雅关闭超时", "err", err)
		}
	}()

	err = <-errCh
	if err != nil && !errors.Is(err, http.ErrServerClosed) {
		return err
	}
	return nil
}

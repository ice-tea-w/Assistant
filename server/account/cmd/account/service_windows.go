//go:build windows

package main

import (
	"context"
	"log/slog"

	"golang.org/x/sys/windows/svc"

	"assistant/account/internal/config"
)

// serviceName is what `sc.exe create` must use.
const serviceName = "AssistantAccount"

func isServiceMode() bool {
	ok, err := svc.IsWindowsService()
	return err == nil && ok
}

func runAsService(cfg *config.Config, log *slog.Logger) (bool, error) {
	if !isServiceMode() {
		return false, nil
	}
	if err := svc.Run(serviceName, &serviceHandler{cfg: cfg, log: log}); err != nil {
		return true, err
	}
	return true, nil
}

type serviceHandler struct {
	cfg *config.Config
	log *slog.Logger
}

func (h *serviceHandler) Execute(_ []string, r <-chan svc.ChangeRequest, changes chan<- svc.Status) (bool, uint32) {
	changes <- svc.Status{State: svc.StartPending}

	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()

	errCh := make(chan error, 1)
	go func() { errCh <- runServer(ctx, h.cfg, h.log) }()

	changes <- svc.Status{State: svc.Running, Accepts: svc.AcceptStop | svc.AcceptShutdown}

	for {
		select {
		case err := <-errCh:
			if err != nil {
				h.log.Error("服务异常退出", "err", err)
				return false, 1
			}
			return false, 0

		case c := <-r:
			switch c.Cmd {
			case svc.Stop, svc.Shutdown:
				h.log.Info("收到服务停止请求")
				changes <- svc.Status{State: svc.StopPending}
				cancel()
				<-errCh
				return false, 0
			case svc.Interrogate:
				changes <- svc.Status{State: svc.Running, Accepts: svc.AcceptStop | svc.AcceptShutdown}
			}
		}
	}
}

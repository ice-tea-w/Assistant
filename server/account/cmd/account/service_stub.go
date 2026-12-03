//go:build !windows

package main

import (
	"log/slog"

	"assistant/account/internal/config"
)

func isServiceMode() bool { return false }

func runAsService(_ *config.Config, _ *slog.Logger) (bool, error) {
	return false, nil
}

package config

import (
	"flag"
	"fmt"
	"os"
	"time"
)

// Config is the fully resolved runtime configuration.
type Config struct {
	Addr       string
	DBPath     string
	TLSCert    string
	TLSKey     string
	Console    bool
	Backup     string
	BackupKeep int
	AccessTTL  time.Duration
	RefreshTTL time.Duration
	Version    string
	Debug      bool
	ShowVersion bool
}

// Load parses flags (falling back to environment variables, then defaults).
// It must be called exactly once, from main.
func Load(version string) (*Config, error) {
	cfg := &Config{Version: version}

	flag.StringVar(&cfg.Addr, "addr", env("ACCOUNT_ADDR", ":8443"),
		"监听地址，例如 :8443")
	flag.StringVar(&cfg.DBPath, "db", env("ACCOUNT_DB", "account.db"),
		"SQLite 数据库路径")
	flag.StringVar(&cfg.TLSCert, "tls-cert", os.Getenv("ACCOUNT_TLS_CERT"),
		"服务器证书链（PEM）；与 -tls-key 同时给出才启用 TLS")
	flag.StringVar(&cfg.TLSKey, "tls-key", os.Getenv("ACCOUNT_TLS_KEY"),
		"服务器私钥（PEM）")
	flag.BoolVar(&cfg.Console, "console", false,
		"强制前台运行（调试用）；默认在 Windows 服务里自动识别")
	flag.StringVar(&cfg.Backup, "backup", "",
		"执行一次 VACUUM INTO 备份到该路径后退出")
	flag.IntVar(&cfg.BackupKeep, "backup-keep", 14,
		"备份保留份数（配合目录清理脚本使用）")
	flag.DurationVar(&cfg.AccessTTL, "access-ttl", 30*time.Minute,
		"access token 有效期")
	flag.DurationVar(&cfg.RefreshTTL, "refresh-ttl", 30*24*time.Hour,
		"refresh token 有效期")
	flag.BoolVar(&cfg.Debug, "debug", false, "输出 debug 级日志")
	flag.BoolVar(&cfg.ShowVersion, "version", false, "打印版本后退出")

	flag.Parse()

	if cfg.Addr == "" {
		return nil, fmt.Errorf("addr 不能为空")
	}
	if (cfg.TLSCert == "") != (cfg.TLSKey == "") {
		return nil, fmt.Errorf("tls-cert 与 tls-key 必须同时提供（或同时省略）")
	}
	if cfg.AccessTTL <= 0 || cfg.RefreshTTL <= 0 {
		return nil, fmt.Errorf("token 有效期必须为正")
	}
	if cfg.AccessTTL >= cfg.RefreshTTL {
		return nil, fmt.Errorf("access-ttl 必须小于 refresh-ttl")
	}
	return cfg, nil
}

// TLSEnabled reports whether the server should terminate TLS itself.
// Plain HTTP is only acceptable behind a reverse proxy or for loopback tests.
func (c *Config) TLSEnabled() bool { return c.TLSCert != "" && c.TLSKey != "" }

func env(key, def string) string {
	if v := os.Getenv(key); v != "" {
		return v
	}
	return def
}

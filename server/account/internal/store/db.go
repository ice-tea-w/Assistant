// Package store owns the SQLite database: schema, migrations, and every
// query. Handlers never touch SQL directly.
//
// Concurrency model (see design doc §3): a single writer. We cap the pool at
// one connection so that WAL + busy_timeout are enough and no statement can
// observe a half-applied transaction from another goroutine.
package store

import (
	"context"
	"database/sql"
	"errors"
	"fmt"
	"net/url"
	"path/filepath"
	"strings"
	"time"

	sqlite "modernc.org/sqlite"
)

// schemaVersion is the current PRAGMA user_version.
const schemaVersion = 1

// Store wraps *sql.DB with the domain queries.
type Store struct {
	db *sql.DB
}

// Open opens (creating if needed) the database at path and applies migrations.
// A database written by a newer schema is rejected rather than downgraded.
func Open(path string) (*Store, error) {
	abs, err := filepath.Abs(path)
	if err != nil {
		return nil, fmt.Errorf("store: 解析数据库路径失败: %w", err)
	}

	db, err := sql.Open("sqlite", dsn(abs))
	if err != nil {
		return nil, fmt.Errorf("store: 打开数据库失败: %w", err)
	}
	// Single writer. SQLite serialises writes anyway; a pool >1 only adds
	// SQLITE_BUSY surfaces we would then have to retry.
	db.SetMaxOpenConns(1)
	db.SetMaxIdleConns(1)
	db.SetConnMaxLifetime(0)

	if err := db.PingContext(context.Background()); err != nil {
		db.Close()
		return nil, fmt.Errorf("store: 连接数据库失败: %w", err)
	}

	s := &Store{db: db}
	if err := s.migrate(context.Background()); err != nil {
		db.Close()
		return nil, err
	}
	return s, nil
}

// dsn builds a file: URI. All pragmas go in the query string so they are
// applied to every connection the pool opens.
func dsn(abs string) string {
	p := filepath.ToSlash(abs)
	if !strings.HasPrefix(p, "/") {
		p = "/" + p
	}
	u := url.URL{Scheme: "file", Path: p}
	u.RawQuery = strings.Join([]string{
		"_pragma=journal_mode(WAL)",
		"_pragma=busy_timeout(5000)",
		"_pragma=foreign_keys(1)",
		"_pragma=synchronous(NORMAL)",
	}, "&")
	return u.String()
}

// Close releases the database.
func (s *Store) Close() error { return s.db.Close() }

// Ping is used by /healthz.
func (s *Store) Ping(ctx context.Context) error { return s.db.PingContext(ctx) }

// Backup writes a consistent snapshot with VACUUM INTO. The destination must
// not already exist (SQLite refuses to overwrite).
func (s *Store) Backup(ctx context.Context, dest string) error {
	safe := strings.ReplaceAll(filepath.ToSlash(dest), "'", "''")
	_, err := s.db.ExecContext(ctx, "VACUUM INTO '"+safe+"'")
	if err != nil {
		return fmt.Errorf("store: 备份失败: %w", err)
	}
	return nil
}

// DeleteExpiredTokens removes tokens that expired (or were revoked) before
// the given unix time. Returns the number of rows deleted.
func (s *Store) DeleteExpiredTokens(ctx context.Context, before int64) (int64, error) {
	res, err := s.db.ExecContext(ctx,
		`DELETE FROM tokens WHERE expires_at < ? OR (revoked_at IS NOT NULL AND revoked_at < ?)`,
		before, before)
	if err != nil {
		return 0, err
	}
	return res.RowsAffected()
}

func (s *Store) migrate(ctx context.Context) error {
	var v int
	if err := s.db.QueryRowContext(ctx, "PRAGMA user_version").Scan(&v); err != nil {
		return fmt.Errorf("store: 读取 schema 版本失败: %w", err)
	}
	if v > schemaVersion {
		return fmt.Errorf("store: 数据库 schema 版本 %d 高于本程序支持的 %d，拒绝启动", v, schemaVersion)
	}
	if v == schemaVersion {
		return nil
	}

	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return fmt.Errorf("store: 开始迁移事务失败: %w", err)
	}
	defer tx.Rollback()

	if v < 1 {
		for i, stmt := range schemaV1 {
			if _, err := tx.ExecContext(ctx, stmt); err != nil {
				return fmt.Errorf("store: 应用 schema v1 第 %d 条失败: %w", i+1, err)
			}
		}
	}

	// PRAGMA does not accept placeholders; schemaVersion is a compile-time
	// constant, so formatting it in is safe.
	if _, err := tx.ExecContext(ctx, fmt.Sprintf("PRAGMA user_version = %d", schemaVersion)); err != nil {
		return fmt.Errorf("store: 写入 schema 版本失败: %w", err)
	}
	if err := tx.Commit(); err != nil {
		return fmt.Errorf("store: 提交迁移失败: %w", err)
	}
	return nil
}

// isUniqueViolation recognises SQLITE_CONSTRAINT_UNIQUE (2067) and
// SQLITE_CONSTRAINT_PRIMARYKEY (1555).
func isUniqueViolation(err error) bool {
	if err == nil {
		return false
	}
	var se *sqlite.Error
	if errors.As(err, &se) {
		switch se.Code() {
		case 2067, 1555:
			return true
		}
	}
	return false
}

func nowUnix() int64 { return time.Now().Unix() }

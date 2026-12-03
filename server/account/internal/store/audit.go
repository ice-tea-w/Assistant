package store

import (
	"context"
	"fmt"
)

// AuditEntry is one append-only record. Detail must never contain a password,
// a raw token, or a full request body.
type AuditEntry struct {
	TS       int64
	Event    string
	UserID   string
	DeviceID string
	IP       string
	Detail   string
}

// AppendAudit writes one record. Callers should treat failure as non-fatal
// (log it, continue): auditing must not take the service down.
func (s *Store) AppendAudit(ctx context.Context, e AuditEntry) error {
	if e.TS == 0 {
		e.TS = nowUnix()
	}
	_, err := s.db.ExecContext(ctx,
		`INSERT INTO audit_log (ts, event, user_id, device_id, ip, detail) VALUES (?, ?, ?, ?, ?, ?)`,
		e.TS, e.Event, e.UserID, e.DeviceID, e.IP, e.Detail)
	if err != nil {
		return fmt.Errorf("store: 写审计日志失败: %w", err)
	}
	return nil
}

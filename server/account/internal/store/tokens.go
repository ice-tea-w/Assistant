package store

import (
	"context"
	"database/sql"
	"errors"
	"fmt"
)

// Token kinds.
const (
	KindAccess  = "access"
	KindRefresh = "refresh"
)

// Token is one issued credential. Digest is SHA-256(raw token).
type Token struct {
	Digest    []byte
	UserID    string
	DeviceID  string
	Kind      string
	FamilyID  string
	IssuedAt  int64
	ExpiresAt int64
	RevokedAt sql.NullInt64
}

// Revoked reports whether the row has been revoked.
func (t *Token) Revoked() bool { return t.RevokedAt.Valid }

// InsertToken stores a freshly issued token.
func (s *Store) InsertToken(ctx context.Context, t *Token) error {
	_, err := s.db.ExecContext(ctx,
		`INSERT INTO tokens (token_hash, user_id, device_id, kind, family_id, issued_at, expires_at, revoked_at)
		 VALUES (?, ?, ?, ?, ?, ?, ?, NULL)`,
		t.Digest, t.UserID, t.DeviceID, t.Kind, t.FamilyID, t.IssuedAt, t.ExpiresAt)
	if err != nil {
		if isUniqueViolation(err) {
			return ErrConflict
		}
		return fmt.Errorf("store: 写入 token 失败: %w", err)
	}
	return nil
}

// TokenByDigest returns the token row, or ErrNotFound.
func (s *Store) TokenByDigest(ctx context.Context, digest []byte) (*Token, error) {
	var t Token
	err := s.db.QueryRowContext(ctx,
		`SELECT token_hash, user_id, device_id, kind, family_id, issued_at, expires_at, revoked_at
		 FROM tokens WHERE token_hash = ?`, digest).
		Scan(&t.Digest, &t.UserID, &t.DeviceID, &t.Kind, &t.FamilyID, &t.IssuedAt, &t.ExpiresAt, &t.RevokedAt)
	if errors.Is(err, sql.ErrNoRows) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("store: 读取 token 失败: %w", err)
	}
	return &t, nil
}

// RevokeToken marks one token revoked (idempotent).
func (s *Store) RevokeToken(ctx context.Context, digest []byte, at int64) error {
	_, err := s.db.ExecContext(ctx,
		`UPDATE tokens SET revoked_at = ? WHERE token_hash = ? AND revoked_at IS NULL`, at, digest)
	return err
}

// RevokeFamily revokes every token in a rotation family.
// This is what a detected refresh-token replay triggers.
func (s *Store) RevokeFamily(ctx context.Context, familyID string, at int64) error {
	_, err := s.db.ExecContext(ctx,
		`UPDATE tokens SET revoked_at = ? WHERE family_id = ? AND revoked_at IS NULL`, at, familyID)
	return err
}

// RevokeDeviceTokens revokes every token issued to one (user, device).
// Called when a device is deleted.
func (s *Store) RevokeDeviceTokens(ctx context.Context, userID, deviceID string, at int64) error {
	_, err := s.db.ExecContext(ctx,
		`UPDATE tokens SET revoked_at = ?
		 WHERE user_id = ? AND device_id = ? AND revoked_at IS NULL`, at, userID, deviceID)
	return err
}

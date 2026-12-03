package store

import (
	"context"
	"database/sql"
	"errors"
	"fmt"
)

// Device states.
const (
	DevicePending = "pending"
	DeviceActive  = "active"
	DeviceRevoked = "revoked"
)

// Device is one registered client machine.
type Device struct {
	ID          string
	UserID      string
	Name        string
	Platform    string
	Fingerprint string
	State       string
	LastIP      string
	LastPort    int
	LastSeen    int64
	CreatedAt   int64
}

// UpsertDevice registers a device on first login and refreshes its metadata
// afterwards.
//
// A device id is globally unique. If another account already owns it we return
// ErrConflict instead of silently stealing the row — otherwise anyone who
// learns a device id could move it between accounts.
func (s *Store) UpsertDevice(ctx context.Context, d *Device) error {
	if d.State == "" {
		d.State = DeviceActive
	}
	now := nowUnix()

	var owner string
	err := s.db.QueryRowContext(ctx, `SELECT user_id FROM devices WHERE id = ?`, d.ID).Scan(&owner)
	switch {
	case errors.Is(err, sql.ErrNoRows):
		_, err = s.db.ExecContext(ctx,
			`INSERT INTO devices (id, user_id, name, platform, fingerprint, state, last_ip, last_port, last_seen, created_at)
			 VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)`,
			d.ID, d.UserID, d.Name, d.Platform, d.Fingerprint, d.State, d.LastIP, d.LastPort, now, now)
		if err != nil {
			if isUniqueViolation(err) {
				return ErrConflict
			}
			return fmt.Errorf("store: 注册设备失败: %w", err)
		}
		d.CreatedAt = now
		d.LastSeen = now
		return nil
	case err != nil:
		return fmt.Errorf("store: 查询设备失败: %w", err)
	case owner != d.UserID:
		return ErrConflict
	}

	// Empty fingerprint must not erase a previously reported one.
	_, err = s.db.ExecContext(ctx,
		`UPDATE devices
		    SET name = ?,
		        platform = ?,
		        last_seen = ?,
		        fingerprint = CASE WHEN ? = '' THEN fingerprint ELSE ? END
		  WHERE id = ? AND user_id = ?`,
		d.Name, d.Platform, now, d.Fingerprint, d.Fingerprint, d.ID, d.UserID)
	if err != nil {
		return fmt.Errorf("store: 更新设备失败: %w", err)
	}
	d.LastSeen = now
	return nil
}

const deviceColumns = `id, user_id, name, platform, fingerprint, state, last_ip, last_port, last_seen, created_at`

// ListDevices returns every device owned by userID, newest first.
func (s *Store) ListDevices(ctx context.Context, userID string) ([]Device, error) {
	rows, err := s.db.QueryContext(ctx,
		`SELECT `+deviceColumns+` FROM devices WHERE user_id = ? ORDER BY created_at DESC`, userID)
	if err != nil {
		return nil, fmt.Errorf("store: 列出设备失败: %w", err)
	}
	defer rows.Close()

	out := make([]Device, 0, 4)
	for rows.Next() {
		d, err := scanDevice(rows)
		if err != nil {
			return nil, err
		}
		out = append(out, *d)
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("store: 遍历设备失败: %w", err)
	}
	return out, nil
}

// DeviceOwner returns the user id owning deviceID (used before creating an
// account, to avoid an orphaned user when the device id is already taken).
func (s *Store) DeviceOwner(ctx context.Context, deviceID string) (string, error) {
	var owner string
	err := s.db.QueryRowContext(ctx, `SELECT user_id FROM devices WHERE id = ?`, deviceID).Scan(&owner)
	if errors.Is(err, sql.ErrNoRows) {
		return "", ErrNotFound
	}
	if err != nil {
		return "", fmt.Errorf("store: 查询设备归属失败: %w", err)
	}
	return owner, nil
}

// Device returns one device scoped to its owner, or ErrNotFound.
func (s *Store) Device(ctx context.Context, userID, deviceID string) (*Device, error) {
	d, err := scanDevice(s.db.QueryRowContext(ctx,
		`SELECT `+deviceColumns+` FROM devices WHERE id = ? AND user_id = ?`, deviceID, userID))
	if err != nil {
		return nil, err
	}
	return d, nil
}

// SetDeviceAddr records the address a device reports as reachable.
// ip is taken from the TCP peer (trustworthy); port is self-reported.
func (s *Store) SetDeviceAddr(ctx context.Context, userID, deviceID, ip string, port int) error {
	res, err := s.db.ExecContext(ctx,
		`UPDATE devices SET last_ip = ?, last_port = ?, last_seen = ? WHERE id = ? AND user_id = ?`,
		ip, port, nowUnix(), deviceID, userID)
	if err != nil {
		return fmt.Errorf("store: 更新设备地址失败: %w", err)
	}
	if n, _ := res.RowsAffected(); n == 0 {
		return ErrNotFound
	}
	return nil
}

// SetDeviceState transitions a device (pending -> active, or -> revoked).
func (s *Store) SetDeviceState(ctx context.Context, userID, deviceID, state string) error {
	res, err := s.db.ExecContext(ctx,
		`UPDATE devices SET state = ? WHERE id = ? AND user_id = ?`, state, deviceID, userID)
	if err != nil {
		return fmt.Errorf("store: 更新设备状态失败: %w", err)
	}
	if n, _ := res.RowsAffected(); n == 0 {
		return ErrNotFound
	}
	return nil
}

// DeleteDevice removes a device row.
func (s *Store) DeleteDevice(ctx context.Context, userID, deviceID string) error {
	res, err := s.db.ExecContext(ctx,
		`DELETE FROM devices WHERE id = ? AND user_id = ?`, deviceID, userID)
	if err != nil {
		return fmt.Errorf("store: 删除设备失败: %w", err)
	}
	if n, _ := res.RowsAffected(); n == 0 {
		return ErrNotFound
	}
	return nil
}

func scanDevice(row RowScanner) (*Device, error) {
	var d Device
	err := row.Scan(&d.ID, &d.UserID, &d.Name, &d.Platform, &d.Fingerprint,
		&d.State, &d.LastIP, &d.LastPort, &d.LastSeen, &d.CreatedAt)
	if errors.Is(err, sql.ErrNoRows) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("store: 读取设备失败: %w", err)
	}
	return &d, nil
}

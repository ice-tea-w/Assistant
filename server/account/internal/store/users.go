package store

import (
	"context"
	"database/sql"
	"errors"
	"fmt"

	"assistant/account/internal/auth"
)

// User is one account row.
type User struct {
	ID            string
	Email         string
	EmailVerified bool
	PasswordHash  string
	Status        string
	CreatedAt     int64
	UpdatedAt     int64
}

// RowScanner is satisfied by both *sql.Row and *sql.Rows.
type RowScanner interface {
	Scan(dest ...any) error
}

const userColumns = `id, email, email_verified, password_hash, status, created_at, updated_at`

// CreateUser inserts a new account. Email must already be normalised.
func (s *Store) CreateUser(ctx context.Context, email, passwordHash string) (*User, error) {
	id, err := auth.RandomID(16)
	if err != nil {
		return nil, err
	}
	now := nowUnix()
	_, err = s.db.ExecContext(ctx,
		`INSERT INTO users (id, email, email_verified, password_hash, status, created_at, updated_at)
		 VALUES (?, ?, 0, ?, 'active', ?, ?)`,
		id, email, passwordHash, now, now)
	if err != nil {
		if isUniqueViolation(err) {
			return nil, ErrEmailTaken
		}
		return nil, fmt.Errorf("store: 创建用户失败: %w", err)
	}
	return &User{
		ID:            id,
		Email:         email,
		EmailVerified: false,
		PasswordHash:  passwordHash,
		Status:        "active",
		CreatedAt:     now,
		UpdatedAt:     now,
	}, nil
}

// UserByEmail looks an account up by its normalised email.
func (s *Store) UserByEmail(ctx context.Context, email string) (*User, error) {
	return scanUser(s.db.QueryRowContext(ctx,
		`SELECT `+userColumns+` FROM users WHERE email = ?`, email))
}

// UserByID looks an account up by id.
func (s *Store) UserByID(ctx context.Context, id string) (*User, error) {
	return scanUser(s.db.QueryRowContext(ctx,
		`SELECT `+userColumns+` FROM users WHERE id = ?`, id))
}

// SetEmailVerified flips the verified flag.
func (s *Store) SetEmailVerified(ctx context.Context, id string, verified bool) error {
	v := 0
	if verified {
		v = 1
	}
	_, err := s.db.ExecContext(ctx,
		`UPDATE users SET email_verified = ?, updated_at = ? WHERE id = ?`, v, nowUnix(), id)
	return err
}

func scanUser(row RowScanner) (*User, error) {
	var u User
	var verified int
	err := row.Scan(&u.ID, &u.Email, &verified, &u.PasswordHash, &u.Status, &u.CreatedAt, &u.UpdatedAt)
	if errors.Is(err, sql.ErrNoRows) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("store: 读取用户失败: %w", err)
	}
	u.EmailVerified = verified != 0
	return &u, nil
}

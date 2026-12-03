package store

import "errors"

var (
	// ErrNotFound is returned when a row does not exist.
	ErrNotFound = errors.New("store: 记录不存在")
	// ErrEmailTaken is returned when a unique constraint rejects an insert.
	ErrEmailTaken = errors.New("store: 邮箱已被注册")
	// ErrConflict is returned for other unique/primary-key collisions.
	ErrConflict = errors.New("store: 记录冲突")
)

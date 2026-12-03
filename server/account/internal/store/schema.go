package store

// schemaV1 is applied statement by statement inside one transaction.
// Keep it append-only: never edit a statement that has shipped, add v2 instead.
var schemaV1 = []string{
	`CREATE TABLE users (
		id             TEXT PRIMARY KEY,
		email          TEXT NOT NULL UNIQUE,
		email_verified INTEGER NOT NULL DEFAULT 0,
		password_hash  TEXT NOT NULL,
		status         TEXT NOT NULL DEFAULT 'active',
		created_at     INTEGER NOT NULL,
		updated_at     INTEGER NOT NULL
	)`,

	`CREATE TABLE devices (
		id           TEXT PRIMARY KEY,
		user_id      TEXT NOT NULL REFERENCES users(id) ON DELETE CASCADE,
		name         TEXT NOT NULL,
		platform     TEXT NOT NULL DEFAULT '',
		fingerprint  TEXT NOT NULL DEFAULT '',
		state        TEXT NOT NULL DEFAULT 'pending',
		last_ip      TEXT NOT NULL DEFAULT '',
		last_port    INTEGER NOT NULL DEFAULT 0,
		last_seen    INTEGER NOT NULL DEFAULT 0,
		created_at   INTEGER NOT NULL
	)`,
	`CREATE INDEX idx_devices_user ON devices(user_id)`,

	`CREATE TABLE tokens (
		token_hash BLOB PRIMARY KEY,
		user_id    TEXT NOT NULL,
		device_id  TEXT NOT NULL,
		kind       TEXT NOT NULL,
		family_id  TEXT NOT NULL,
		issued_at  INTEGER NOT NULL,
		expires_at INTEGER NOT NULL,
		revoked_at INTEGER
	)`,
	`CREATE INDEX idx_tokens_user   ON tokens(user_id, device_id)`,
	`CREATE INDEX idx_tokens_family ON tokens(family_id)`,

	`CREATE TABLE audit_log (
		id        INTEGER PRIMARY KEY AUTOINCREMENT,
		ts        INTEGER NOT NULL,
		event     TEXT NOT NULL,
		user_id   TEXT NOT NULL DEFAULT '',
		device_id TEXT NOT NULL DEFAULT '',
		ip        TEXT NOT NULL DEFAULT '',
		detail    TEXT NOT NULL DEFAULT ''
	)`,
	`CREATE INDEX idx_audit_ts ON audit_log(ts)`,
}

// Package auth implements password hashing and opaque token primitives.
//
// Two rules govern everything in this package:
//   - A password is never stored, logged, or returned. Only its Argon2id PHC
//     string is persisted.
//   - A token is only ever persisted as SHA-256(raw). The raw value exists in
//     memory and in the HTTP response, nowhere else.
package auth

import (
	"crypto/rand"
	"crypto/sha256"
	"crypto/subtle"
	"encoding/base64"
	"errors"
	"fmt"
	"strconv"
	"strings"

	"golang.org/x/crypto/argon2"
)

// Params is the Argon2id cost configuration.
//
// DefaultParams is deliberately the *lowest* OWASP-recommended tier
// (m=19 MiB, t=2, p=1), not the strongest: the target host is a 2 GiB
// Windows Server where the OS alone consumes 1.3-1.5 GiB. Raising Memory
// without also lowering concurrency is the fastest way to page-thrash it.
type Params struct {
	Memory      uint32 // KiB
	Iterations  uint32
	Parallelism uint8
	SaltLen     uint32
	KeyLen      uint32
}

// DefaultParams matches the design doc (m=19456, t=2, p=1).
var DefaultParams = Params{
	Memory:      19456,
	Iterations:  2,
	Parallelism: 1,
	SaltLen:     16,
	KeyLen:      32,
}

// ErrInvalidHash means the stored PHC string is malformed or uses an
// algorithm/version this server does not understand.
var ErrInvalidHash = errors.New("auth: 无效的密码哈希格式")

// HashPassword returns a PHC-formatted Argon2id string:
//
//	$argon2id$v=19$m=19456,t=2,p=1$<raw-std-b64 salt>$<raw-std-b64 hash>
func HashPassword(password string) (string, error) {
	return hashWithParams(password, DefaultParams)
}

func hashWithParams(password string, p Params) (string, error) {
	if p.SaltLen == 0 || p.KeyLen == 0 {
		return "", fmt.Errorf("auth: 参数非法")
	}
	salt := make([]byte, p.SaltLen)
	if _, err := rand.Read(salt); err != nil {
		return "", fmt.Errorf("auth: 读取随机数失败: %w", err)
	}
	key := argon2.IDKey([]byte(password), salt, p.Iterations, p.Memory, p.Parallelism, p.KeyLen)

	return fmt.Sprintf("$argon2id$v=%d$m=%d,t=%d,p=%d$%s$%s",
		argon2.Version, p.Memory, p.Iterations, p.Parallelism,
		base64.RawStdEncoding.EncodeToString(salt),
		base64.RawStdEncoding.EncodeToString(key)), nil
}

// VerifyPassword reports whether password matches the stored PHC string.
//
// It returns (false, nil) for a plain mismatch and (false, ErrInvalidHash)
// only when the stored value cannot be parsed. Callers must not leak which
// of the two happened to the client.
func VerifyPassword(password, encoded string) (bool, error) {
	p, salt, want, err := decodeHash(encoded)
	if err != nil {
		return false, err
	}
	got := argon2.IDKey([]byte(password), salt, p.Iterations, p.Memory, p.Parallelism, uint32(len(want)))
	return subtle.ConstantTimeCompare(got, want) == 1, nil
}

func decodeHash(encoded string) (Params, []byte, []byte, error) {
	parts := strings.Split(encoded, "$")
	// "" | "argon2id" | "v=19" | "m=..,t=..,p=.." | salt | hash
	if len(parts) != 6 || parts[0] != "" {
		return Params{}, nil, nil, ErrInvalidHash
	}
	if parts[1] != "argon2id" {
		return Params{}, nil, nil, ErrInvalidHash
	}
	var version int
	if _, err := fmt.Sscanf(parts[2], "v=%d", &version); err != nil {
		return Params{}, nil, nil, ErrInvalidHash
	}
	if version != argon2.Version {
		return Params{}, nil, nil, ErrInvalidHash
	}

	var p Params
	var err error
	p.Memory, err = parseUintField(parts[3], "m")
	if err != nil {
		return Params{}, nil, nil, ErrInvalidHash
	}
	p.Iterations, err = parseUintField(parts[3], "t")
	if err != nil {
		return Params{}, nil, nil, ErrInvalidHash
	}
	par, err := parseUintField(parts[3], "p")
	if err != nil || par > 255 {
		return Params{}, nil, nil, ErrInvalidHash
	}
	p.Parallelism = uint8(par)

	salt, err := base64.RawStdEncoding.DecodeString(parts[4])
	if err != nil || len(salt) < 8 {
		return Params{}, nil, nil, ErrInvalidHash
	}
	key, err := base64.RawStdEncoding.DecodeString(parts[5])
	if err != nil || len(key) < 16 {
		return Params{}, nil, nil, ErrInvalidHash
	}

	// Sanity bounds: a corrupted row must not make us allocate gigabytes.
	if p.Memory > 1<<20 { // 1 GiB in KiB
		return Params{}, nil, nil, ErrInvalidHash
	}
	if p.Iterations == 0 || p.Iterations > 16 {
		return Params{}, nil, nil, ErrInvalidHash
	}

	p.SaltLen = uint32(len(salt))
	p.KeyLen = uint32(len(key))
	return p, salt, key, nil
}

func parseUintField(fields, name string) (uint32, error) {
	for _, f := range strings.Split(fields, ",") {
		k, v, ok := strings.Cut(f, "=")
		if !ok || k != name {
			continue
		}
		n, err := strconv.ParseUint(v, 10, 32)
		if err != nil {
			return 0, err
		}
		return uint32(n), nil
	}
	return 0, fmt.Errorf("缺少字段 %s", name)
}

// NewToken returns a fresh opaque token and its SHA-256 digest.
// The digest is what gets persisted; raw must be sent to the client once.
func NewToken() (raw string, digest []byte, err error) {
	buf := make([]byte, 32)
	if _, err := rand.Read(buf); err != nil {
		return "", nil, fmt.Errorf("auth: 读取随机数失败: %w", err)
	}
	raw = base64.RawURLEncoding.EncodeToString(buf)
	sum := sha256.Sum256([]byte(raw))
	return raw, sum[:], nil
}

// HashToken returns the digest of an already-issued raw token.
func HashToken(raw string) []byte {
	sum := sha256.Sum256([]byte(raw))
	return sum[:]
}

// RandomID returns n random bytes as lowercase hex.
func RandomID(n int) (string, error) {
	buf := make([]byte, n)
	if _, err := rand.Read(buf); err != nil {
		return "", fmt.Errorf("auth: 读取随机数失败: %w", err)
	}
	const hexdigits = "0123456789abcdef"
	out := make([]byte, n*2)
	for i, b := range buf {
		out[i*2] = hexdigits[b>>4]
		out[i*2+1] = hexdigits[b&0x0f]
	}
	return string(out), nil
}

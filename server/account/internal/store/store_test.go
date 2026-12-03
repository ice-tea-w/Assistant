package store

import (
	"context"
	"errors"
	"path/filepath"
	"testing"
)

func openTemp(t *testing.T) *Store {
	t.Helper()
	path := filepath.Join(t.TempDir(), "test.db")
	s, err := Open(path)
	if err != nil {
		t.Fatalf("Open: %v", err)
	}
	t.Cleanup(func() { _ = s.Close() })
	return s
}

func TestOpenIsIdempotent(t *testing.T) {
	dir := t.TempDir()
	path := filepath.Join(dir, "test.db")

	s1, err := Open(path)
	if err != nil {
		t.Fatalf("第一次 Open: %v", err)
	}
	_ = s1.Close()

	// Re-opening an up-to-date schema must be a no-op, not a re-run of
	// CREATE TABLE (which would fail).
	s2, err := Open(path)
	if err != nil {
		t.Fatalf("第二次 Open: %v", err)
	}
	_ = s2.Close()
}

func TestCreateUserAndDuplicate(t *testing.T) {
	ctx := context.Background()
	s := openTemp(t)

	u, err := s.CreateUser(ctx, "a@example.com", "$argon2id$fake")
	if err != nil {
		t.Fatalf("CreateUser: %v", err)
	}
	if len(u.ID) != 32 {
		t.Fatalf("用户 id 应为 32 位 hex，得到 %q", u.ID)
	}

	if _, err := s.CreateUser(ctx, "a@example.com", "$argon2id$fake"); !errors.Is(err, ErrEmailTaken) {
		t.Fatalf("重复邮箱应返回 ErrEmailTaken，得到 %v", err)
	}

	got, err := s.UserByEmail(ctx, "a@example.com")
	if err != nil {
		t.Fatalf("UserByEmail: %v", err)
	}
	if got.ID != u.ID {
		t.Fatal("查到的用户 id 不一致")
	}

	if _, err := s.UserByEmail(ctx, "missing@example.com"); !errors.Is(err, ErrNotFound) {
		t.Fatalf("不存在的邮箱应返回 ErrNotFound，得到 %v", err)
	}
}

func TestTokenLifecycle(t *testing.T) {
	ctx := context.Background()
	s := openTemp(t)

	digest := []byte{1, 2, 3}
	tok := &Token{
		Digest:    digest,
		UserID:    "u1",
		DeviceID:  "d1",
		Kind:      KindRefresh,
		FamilyID:  "f1",
		IssuedAt:  100,
		ExpiresAt: 200,
	}
	if err := s.InsertToken(ctx, tok); err != nil {
		t.Fatalf("InsertToken: %v", err)
	}

	got, err := s.TokenByDigest(ctx, digest)
	if err != nil {
		t.Fatalf("TokenByDigest: %v", err)
	}
	if got.Revoked() {
		t.Fatal("新 token 不应是已撤销状态")
	}

	if err := s.RevokeToken(ctx, digest, 150); err != nil {
		t.Fatalf("RevokeToken: %v", err)
	}
	got, _ = s.TokenByDigest(ctx, digest)
	if !got.Revoked() {
		t.Fatal("撤销后 Revoked() 应为 true")
	}

	if _, err := s.TokenByDigest(ctx, []byte{9, 9}); !errors.Is(err, ErrNotFound) {
		t.Fatalf("不存在的摘要应返回 ErrNotFound，得到 %v", err)
	}
}

func TestRevokeFamily(t *testing.T) {
	ctx := context.Background()
	s := openTemp(t)

	for i, d := range [][]byte{{1}, {2}, {3}} {
		kind := KindRefresh
		if i == 2 {
			kind = KindAccess
		}
		_ = s.InsertToken(ctx, &Token{
			Digest: d, UserID: "u", DeviceID: "d", Kind: kind,
			FamilyID: "fam", IssuedAt: 1, ExpiresAt: 999,
		})
	}

	if err := s.RevokeFamily(ctx, "fam", 50); err != nil {
		t.Fatalf("RevokeFamily: %v", err)
	}
	for _, d := range [][]byte{{1}, {2}, {3}} {
		tok, err := s.TokenByDigest(ctx, d)
		if err != nil {
			t.Fatal(err)
		}
		if !tok.Revoked() {
			t.Fatalf("家族内 token %v 未被撤销", d)
		}
	}
}

func TestUpsertDeviceOwnership(t *testing.T) {
	ctx := context.Background()
	s := openTemp(t)

	u1, err := s.CreateUser(ctx, "u1@example.com", "h")
	if err != nil {
		t.Fatal(err)
	}
	u2, err := s.CreateUser(ctx, "u2@example.com", "h")
	if err != nil {
		t.Fatal(err)
	}

	d := &Device{ID: "dev-aaaaaaaa", UserID: u1.ID, Name: "PC", State: DeviceActive}
	if err := s.UpsertDevice(ctx, d); err != nil {
		t.Fatalf("首次 Upsert: %v", err)
	}

	// Same id, different owner must be rejected rather than stolen.
	if err := s.UpsertDevice(ctx, &Device{ID: "dev-aaaaaaaa", UserID: u2.ID, Name: "PC"}); !errors.Is(err, ErrConflict) {
		t.Fatalf("跨账号抢占设备应返回 ErrConflict，得到 %v", err)
	}

	if owner, err := s.DeviceOwner(ctx, "dev-aaaaaaaa"); err != nil || owner != u1.ID {
		t.Fatalf("DeviceOwner = %q, %v", owner, err)
	}
	if _, err := s.DeviceOwner(ctx, "nope"); !errors.Is(err, ErrNotFound) {
		t.Fatalf("不存在的设备应返回 ErrNotFound，得到 %v", err)
	}
}

func TestBackup(t *testing.T) {
	ctx := context.Background()
	s := openTemp(t)
	if _, err := s.CreateUser(ctx, "b@example.com", "hash"); err != nil {
		t.Fatal(err)
	}
	dest := filepath.Join(t.TempDir(), "backup.db")
	if err := s.Backup(ctx, dest); err != nil {
		t.Fatalf("Backup: %v", err)
	}
}

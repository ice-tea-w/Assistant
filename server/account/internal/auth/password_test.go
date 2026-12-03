package auth

import (
	"strings"
	"testing"
)

func TestHashAndVerify(t *testing.T) {
	pw := "correct horse battery staple"
	phc, err := HashPassword(pw)
	if err != nil {
		t.Fatalf("HashPassword: %v", err)
	}
	if !strings.HasPrefix(phc, "$argon2id$v=19$m=19456,t=2,p=1$") {
		t.Fatalf("PHC 前缀不符: %s", phc)
	}
	if strings.Contains(phc, pw) {
		t.Fatal("哈希串里出现了明文密码")
	}

	ok, err := VerifyPassword(pw, phc)
	if err != nil {
		t.Fatalf("VerifyPassword: %v", err)
	}
	if !ok {
		t.Fatal("正确密码校验失败")
	}
}

func TestVerifyWrongPassword(t *testing.T) {
	phc, err := HashPassword("correct horse battery staple")
	if err != nil {
		t.Fatal(err)
	}
	ok, err := VerifyPassword("wrong password here", phc)
	if err != nil {
		t.Fatalf("不应返回解析错误: %v", err)
	}
	if ok {
		t.Fatal("错误密码竟然通过")
	}
}

func TestHashIsSalted(t *testing.T) {
	a, err := HashPassword("same password twice")
	if err != nil {
		t.Fatal(err)
	}
	b, err := HashPassword("same password twice")
	if err != nil {
		t.Fatal(err)
	}
	if a == b {
		t.Fatal("同一密码两次哈希结果相同，说明没有随机盐")
	}
}

func TestVerifyRejectsMalformedHash(t *testing.T) {
	cases := []string{
		"",
		"plaintext",
		"$argon2id$v=19$m=19456,t=2,p=1$onlyfourparts",
		"$argon2i$v=19$m=19456,t=2,p=1$c2FsdHNhbHRzYWx0$aGFzaGhhc2hoYXNoaGFzaA",
		"$argon2id$v=19$m=99999999,t=2,p=1$c2FsdHNhbHRzYWx0$aGFzaGhhc2hoYXNoaGFzaA",
	}
	for _, c := range cases {
		if _, err := VerifyPassword("x", c); err == nil {
			t.Fatalf("畸形哈希未被拒绝: %q", c)
		}
	}
}

func TestNewTokenUniqueAndHashed(t *testing.T) {
	a, da, err := NewToken()
	if err != nil {
		t.Fatal(err)
	}
	b, db, err := NewToken()
	if err != nil {
		t.Fatal(err)
	}
	if a == b {
		t.Fatal("两次生成的 token 相同")
	}
	if string(da) == string(db) {
		t.Fatal("摘要相同")
	}
	if len(da) != 32 {
		t.Fatalf("SHA-256 摘要应为 32 字节，得到 %d", len(da))
	}
	if string(HashToken(a)) != string(da) {
		t.Fatal("HashToken 与 NewToken 的摘要不一致")
	}
}

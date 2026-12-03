package httpapi

import (
	"context"
	"errors"
	"net/http"
	"net/mail"
	"strings"
	"time"
	"unicode/utf8"

	"assistant/account/internal/auth"
	"assistant/account/internal/store"
)

const (
	minPasswordLen = 10
	maxPasswordLen = 128
	maxEmailLen    = 254
)

// errArgonBusy means the hashing semaphore is full. Callers must answer 429,
// not queue.
var errArgonBusy = errors.New("httpapi: argon2 槽位已满")

type registerRequest struct {
	Email      string `json:"email"`
	Password   string `json:"password"`
	DeviceID   string `json:"deviceId"`
	DeviceName string `json:"deviceName"`
	Platform   string `json:"platform"`
}

type loginRequest struct {
	Email       string `json:"email"`
	Password    string `json:"password"`
	DeviceID    string `json:"deviceId"`
	DeviceName  string `json:"deviceName"`
	Platform    string `json:"platform"`
	Fingerprint string `json:"fingerprint"`
}

type refreshRequest struct {
	RefreshToken string `json:"refreshToken"`
}

type tokenResponse struct {
	AccessToken      string `json:"accessToken"`
	AccessExpiresAt  int64  `json:"accessExpiresAt"`
	RefreshToken     string `json:"refreshToken"`
	RefreshExpiresAt int64  `json:"refreshExpiresAt"`
	DeviceState      string `json:"deviceState"`
}

type meResponse struct {
	UserID        string `json:"userId"`
	Email         string `json:"email"`
	EmailVerified bool   `json:"emailVerified"`
}

func (a *API) handleRegister(w http.ResponseWriter, r *http.Request) {
	ctx := r.Context()
	ip := clientIP(r)

	if !a.limiter.Allow("register:"+ip, 5, 5.0/3600) {
		a.fail(w, http.StatusTooManyRequests, codeRateLimited, "注册过于频繁，请稍后再试")
		return
	}

	var req registerRequest
	if err := decodeJSON(w, r, &req); err != nil {
		a.fail(w, http.StatusBadRequest, codeInvalidRequest, "请求体不是合法 JSON")
		return
	}

	email := normalizeEmail(req.Email)
	if msg := validateEmail(email); msg != "" {
		a.fail(w, http.StatusBadRequest, codeInvalidRequest, msg)
		return
	}
	if msg := validatePassword(req.Password, email); msg != "" {
		a.fail(w, http.StatusBadRequest, codeInvalidRequest, msg)
		return
	}
	if !validDeviceID(req.DeviceID) {
		a.fail(w, http.StatusBadRequest, codeInvalidRequest, "deviceId 格式不正确")
		return
	}
	name := deviceName(req.DeviceName)

	// Fail before creating the account if this device id already belongs to
	// somebody else; otherwise we would leave an orphaned account behind.
	if owner, err := a.store.DeviceOwner(ctx, req.DeviceID); err == nil && owner != "" {
		a.fail(w, http.StatusConflict, codeConflict, "该设备标识已被其他账号占用")
		return
	} else if err != nil && !errors.Is(err, store.ErrNotFound) {
		a.log.Error("查询设备归属失败", "err", err)
		a.fail(w, http.StatusInternalServerError, codeInternal, "服务器内部错误")
		return
	}

	hash, err := a.hashPassword(req.Password)
	if errors.Is(err, errArgonBusy) {
		a.fail(w, http.StatusTooManyRequests, codeRateLimited, "服务器繁忙，请稍后重试")
		return
	}
	if err != nil {
		a.log.Error("计算密码哈希失败", "err", err)
		a.fail(w, http.StatusInternalServerError, codeInternal, "服务器内部错误")
		return
	}

	u, err := a.store.CreateUser(ctx, email, hash)
	if errors.Is(err, store.ErrEmailTaken) {
		a.fail(w, http.StatusConflict, codeEmailTaken, "该邮箱已被注册")
		return
	}
	if err != nil {
		a.log.Error("创建用户失败", "err", err)
		a.fail(w, http.StatusInternalServerError, codeInternal, "服务器内部错误")
		return
	}

	if err := a.store.UpsertDevice(ctx, &store.Device{
		ID:       req.DeviceID,
		UserID:   u.ID,
		Name:     name,
		Platform: req.Platform,
		State:    store.DeviceActive,
		LastIP:   ip,
	}); err != nil {
		a.log.Error("注册时登记设备失败", "err", err, "user", u.ID)
	}

	a.audit(ctx, "register", u.ID, req.DeviceID, ip, "")
	writeJSON(w, http.StatusCreated, map[string]string{"userId": u.ID})
}

func (a *API) handleLogin(w http.ResponseWriter, r *http.Request) {
	ctx := r.Context()
	ip := clientIP(r)

	if !a.limiter.Allow("login:"+ip, 10, 10.0/60) {
		a.fail(w, http.StatusTooManyRequests, codeRateLimited, "登录尝试过于频繁，请稍后再试")
		return
	}

	var req loginRequest
	if err := decodeJSON(w, r, &req); err != nil {
		a.fail(w, http.StatusBadRequest, codeInvalidRequest, "请求体不是合法 JSON")
		return
	}

	email := normalizeEmail(req.Email)
	if email == "" || req.Password == "" {
		a.fail(w, http.StatusBadRequest, codeInvalidRequest, "邮箱或密码不能为空")
		return
	}
	if !validDeviceID(req.DeviceID) {
		a.fail(w, http.StatusBadRequest, codeInvalidRequest, "deviceId 格式不正确")
		return
	}

	lockKey := "login:" + email
	if a.failures.Locked(lockKey) {
		a.fail(w, http.StatusTooManyRequests, codeRateLimited, "尝试次数过多，请 15 分钟后再试")
		return
	}

	u, err := a.store.UserByEmail(ctx, email)
	if err != nil {
		// Unknown account still burns one Argon2 run so that response time
		// does not reveal whether the email exists.
		_, _ = a.verifyPassword(req.Password, a.dummyHash)
		a.failures.Fail(lockKey, 5, 15*time.Minute)
		a.audit(ctx, "login_fail", "", req.DeviceID, ip, "unknown email")
		a.fail(w, http.StatusUnauthorized, codeInvalidCredentials, "邮箱或密码不正确")
		return
	}

	if u.Status != "active" {
		a.fail(w, http.StatusForbidden, codeAccountDisabled, "账号已被停用")
		return
	}

	ok, verr := a.verifyPassword(req.Password, u.PasswordHash)
	if errors.Is(verr, errArgonBusy) {
		a.fail(w, http.StatusTooManyRequests, codeRateLimited, "服务器繁忙，请稍后重试")
		return
	}
	if verr != nil {
		a.log.Error("校验密码失败", "err", verr, "user", u.ID)
		a.fail(w, http.StatusInternalServerError, codeInternal, "服务器内部错误")
		return
	}
	if !ok {
		a.failures.Fail(lockKey, 5, 15*time.Minute)
		a.audit(ctx, "login_fail", u.ID, req.DeviceID, ip, "bad password")
		a.fail(w, http.StatusUnauthorized, codeInvalidCredentials, "邮箱或密码不正确")
		return
	}
	a.failures.Reset(lockKey)

	if err := a.store.UpsertDevice(ctx, &store.Device{
		ID:          req.DeviceID,
		UserID:      u.ID,
		Name:        deviceName(req.DeviceName),
		Platform:    req.Platform,
		Fingerprint: req.Fingerprint,
		State:       store.DeviceActive,
		LastIP:      ip,
	}); err != nil {
		if errors.Is(err, store.ErrConflict) {
			a.fail(w, http.StatusConflict, codeConflict, "该设备标识已被其他账号占用")
			return
		}
		a.log.Error("登录时更新设备失败", "err", err, "user", u.ID)
		a.fail(w, http.StatusInternalServerError, codeInternal, "服务器内部错误")
		return
	}

	familyID, err := auth.RandomID(16)
	if err != nil {
		a.fail(w, http.StatusInternalServerError, codeInternal, "服务器内部错误")
		return
	}

	resp, err := a.issuePair(ctx, u.ID, req.DeviceID, familyID)
	if err != nil {
		a.log.Error("签发 token 失败", "err", err, "user", u.ID)
		a.fail(w, http.StatusInternalServerError, codeInternal, "服务器内部错误")
		return
	}

	// Surface the device state so the client can tell "active" from "pending".
	if d, derr := a.store.Device(ctx, u.ID, req.DeviceID); derr == nil {
		resp.DeviceState = d.State
	}

	a.audit(ctx, "login_ok", u.ID, req.DeviceID, ip, "")
	writeJSON(w, http.StatusOK, resp)
}

func (a *API) handleRefresh(w http.ResponseWriter, r *http.Request) {
	ctx := r.Context()
	ip := clientIP(r)

	var req refreshRequest
	if err := decodeJSON(w, r, &req); err != nil {
		a.fail(w, http.StatusBadRequest, codeInvalidRequest, "请求体不是合法 JSON")
		return
	}
	if req.RefreshToken == "" {
		a.fail(w, http.StatusBadRequest, codeInvalidRequest, "refreshToken 不能为空")
		return
	}

	tok, err := a.store.TokenByDigest(ctx, auth.HashToken(req.RefreshToken))
	if err != nil {
		a.fail(w, http.StatusUnauthorized, codeUnauthorized, "刷新令牌无效")
		return
	}
	if tok.Kind != store.KindRefresh {
		a.fail(w, http.StatusUnauthorized, codeUnauthorized, "刷新令牌无效")
		return
	}

	now := a.now()

	// A reused refresh token means either a replay or a stolen copy. Revoke
	// the whole rotation family: the legitimate client will have to log in
	// again, which is the correct, loud failure mode.
	if tok.Revoked() {
		_ = a.store.RevokeFamily(ctx, tok.FamilyID, now.Unix())
		a.audit(ctx, "replay_detected", tok.UserID, tok.DeviceID, ip, "family revoked")
		a.fail(w, http.StatusUnauthorized, codeUnauthorized, "刷新令牌已失效，请重新登录")
		return
	}
	if tok.ExpiresAt <= now.Unix() {
		_ = a.store.RevokeToken(ctx, tok.Digest, now.Unix())
		a.fail(w, http.StatusUnauthorized, codeUnauthorized, "刷新令牌已过期")
		return
	}

	u, err := a.store.UserByID(ctx, tok.UserID)
	if err != nil || u.Status != "active" {
		a.fail(w, http.StatusUnauthorized, codeUnauthorized, "账号不可用")
		return
	}

	// Rotate: the presented token dies immediately.
	if err := a.store.RevokeToken(ctx, tok.Digest, now.Unix()); err != nil {
		a.log.Error("撤销旧刷新令牌失败", "err", err)
	}

	resp, err := a.issuePair(ctx, u.ID, tok.DeviceID, tok.FamilyID)
	if err != nil {
		a.log.Error("轮换 token 失败", "err", err, "user", u.ID)
		a.fail(w, http.StatusInternalServerError, codeInternal, "服务器内部错误")
		return
	}
	if d, derr := a.store.Device(ctx, u.ID, tok.DeviceID); derr == nil {
		resp.DeviceState = d.State
	}

	a.audit(ctx, "token_refresh", u.ID, tok.DeviceID, ip, "")
	writeJSON(w, http.StatusOK, resp)
}

func (a *API) handleLogout(w http.ResponseWriter, r *http.Request) {
	au := userFrom(r)
	if au == nil {
		a.fail(w, http.StatusUnauthorized, codeUnauthorized, "未登录")
		return
	}
	if err := a.store.RevokeFamily(r.Context(), au.Token.FamilyID, a.now().Unix()); err != nil {
		a.log.Error("登出撤销 token 失败", "err", err)
	}
	a.audit(r.Context(), "logout", au.User.ID, au.Token.DeviceID, clientIP(r), "")
	w.WriteHeader(http.StatusNoContent)
}

func (a *API) handleMe(w http.ResponseWriter, r *http.Request) {
	au := userFrom(r)
	if au == nil {
		a.fail(w, http.StatusUnauthorized, codeUnauthorized, "未登录")
		return
	}
	writeJSON(w, http.StatusOK, meResponse{
		UserID:        au.User.ID,
		Email:         au.User.Email,
		EmailVerified: au.User.EmailVerified,
	})
}

// issuePair creates one access + one refresh token in the given family.
func (a *API) issuePair(ctx context.Context, userID, deviceID, familyID string) (*tokenResponse, error) {
	accessRaw, accessDigest, err := auth.NewToken()
	if err != nil {
		return nil, err
	}
	refreshRaw, refreshDigest, err := auth.NewToken()
	if err != nil {
		return nil, err
	}

	now := a.now()
	accessExp := now.Add(a.cfg.AccessTTL).Unix()
	refreshExp := now.Add(a.cfg.RefreshTTL).Unix()

	if err := a.store.InsertToken(ctx, &store.Token{
		Digest:    accessDigest,
		UserID:    userID,
		DeviceID:  deviceID,
		Kind:      store.KindAccess,
		FamilyID:  familyID,
		IssuedAt:  now.Unix(),
		ExpiresAt: accessExp,
	}); err != nil {
		return nil, err
	}
	if err := a.store.InsertToken(ctx, &store.Token{
		Digest:    refreshDigest,
		UserID:    userID,
		DeviceID:  deviceID,
		Kind:      store.KindRefresh,
		FamilyID:  familyID,
		IssuedAt:  now.Unix(),
		ExpiresAt: refreshExp,
	}); err != nil {
		return nil, err
	}

	return &tokenResponse{
		AccessToken:      accessRaw,
		AccessExpiresAt:  accessExp,
		RefreshToken:     refreshRaw,
		RefreshExpiresAt: refreshExp,
	}, nil
}

func (a *API) hashPassword(pw string) (string, error) {
	release, ok := a.acquireArgon()
	if !ok {
		return "", errArgonBusy
	}
	defer release()
	return auth.HashPassword(pw)
}

func (a *API) verifyPassword(pw, encoded string) (bool, error) {
	release, ok := a.acquireArgon()
	if !ok {
		return false, errArgonBusy
	}
	defer release()
	return auth.VerifyPassword(pw, encoded)
}

// ---- validation helpers -------------------------------------------------

func normalizeEmail(s string) string {
	return strings.ToLower(strings.TrimSpace(s))
}

func validateEmail(email string) string {
	if email == "" || len(email) > maxEmailLen {
		return "邮箱格式不正确"
	}
	addr, err := mail.ParseAddress(email)
	if err != nil || addr.Address != email {
		return "邮箱格式不正确"
	}
	at := strings.LastIndex(email, "@")
	if at <= 0 || at == len(email)-1 {
		return "邮箱格式不正确"
	}
	if !strings.Contains(email[at+1:], ".") {
		return "邮箱格式不正确"
	}
	return ""
}

func validatePassword(pw, email string) string {
	n := utf8.RuneCountInString(pw)
	if n < minPasswordLen {
		return "密码至少 10 个字符"
	}
	if n > maxPasswordLen {
		return "密码最多 128 个字符"
	}
	if _, bad := weakPasswords[strings.ToLower(pw)]; bad {
		return "密码过于常见，请换一个"
	}
	local := email
	if i := strings.Index(email, "@"); i > 0 {
		local = email[:i]
	}
	if len(local) >= 3 && strings.Contains(strings.ToLower(pw), local) {
		return "密码不能包含邮箱地址"
	}
	return ""
}

// validDeviceID accepts 8..64 chars of [A-Za-z0-9_-]. The shipped client uses
// 32 lowercase hex (its 128-bit deviceId), which fits comfortably.
func validDeviceID(s string) bool {
	if len(s) < 8 || len(s) > 64 {
		return false
	}
	for _, c := range s {
		switch {
		case c >= '0' && c <= '9':
		case c >= 'a' && c <= 'z':
		case c >= 'A' && c <= 'Z':
		case c == '-' || c == '_':
		default:
			return false
		}
	}
	return true
}

func deviceName(s string) string {
	s = strings.TrimSpace(s)
	if s == "" {
		return "未命名设备"
	}
	const maxRunes = 100
	if utf8.RuneCountInString(s) > maxRunes {
		r := []rune(s)
		return string(r[:maxRunes])
	}
	return s
}

// weakPasswords is deliberately tiny. The real defence is the 10-character
// minimum plus Argon2id; a 100k-entry list belongs in v1.1 (design doc §5.2).
var weakPasswords = map[string]struct{}{
	"1234567890": {}, "12345678901": {}, "qwertyuiop": {}, "password10": {},
	"password123": {}, "123456789a": {}, "abc1234567": {}, "admin12345": {},
	"qwerty1234": {}, "1qaz2wsx3e": {}, "iloveyou12": {}, "letmein123": {},
	"welcome123": {}, "password!1": {}, "passw0rd12": {}, "administrator": {},
}

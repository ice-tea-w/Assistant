package httpapi

import (
	"bytes"
	"encoding/json"
	"io"
	"log/slog"
	"net/http"
	"net/http/httptest"
	"path/filepath"
	"testing"
	"time"

	"assistant/account/internal/config"
	"assistant/account/internal/store"
)

const (
	testEmail    = "alice@example.com"
	testPassword = "correct horse battery"
	testDeviceA  = "0123456789abcdef0123456789abcdef"
	testDeviceB  = "fedcba9876543210fedcba9876543210"
)

type harness struct {
	api *API
	srv *httptest.Server
	st  *store.Store
}

func newHarness(t *testing.T) *harness {
	t.Helper()

	st, err := store.Open(filepath.Join(t.TempDir(), "test.db"))
	if err != nil {
		t.Fatalf("store.Open: %v", err)
	}

	cfg := &config.Config{
		Version:    "test",
		AccessTTL:  30 * time.Minute,
		RefreshTTL: 24 * time.Hour,
	}
	logger := slog.New(slog.NewTextHandler(io.Discard, nil))
	api, err := New(st, cfg, logger)
	if err != nil {
		t.Fatalf("httpapi.New: %v", err)
	}

	srv := httptest.NewServer(api.Handler())
	t.Cleanup(func() {
		srv.Close()
		_ = st.Close()
	})
	return &harness{api: api, srv: srv, st: st}
}

func (h *harness) do(t *testing.T, method, path string, body any, token string) (int, map[string]any) {
	t.Helper()

	var rdr io.Reader
	if body != nil {
		raw, err := json.Marshal(body)
		if err != nil {
			t.Fatalf("marshal body: %v", err)
		}
		rdr = bytes.NewReader(raw)
	}

	req, err := http.NewRequest(method, h.srv.URL+path, rdr)
	if err != nil {
		t.Fatalf("new request: %v", err)
	}
	req.Header.Set("Content-Type", "application/json")
	if token != "" {
		req.Header.Set("Authorization", "Bearer "+token)
	}

	resp, err := http.DefaultClient.Do(req)
	if err != nil {
		t.Fatalf("%s %s: %v", method, path, err)
	}
	defer resp.Body.Close()

	raw, _ := io.ReadAll(resp.Body)
	out := map[string]any{}
	if len(raw) > 0 {
		if err := json.Unmarshal(raw, &out); err != nil {
			t.Fatalf("%s %s 返回非 JSON: %q", method, path, string(raw))
		}
	}
	return resp.StatusCode, out
}

func (h *harness) register(t *testing.T, email, password, device string) int {
	t.Helper()
	code, _ := h.do(t, "POST", "/v1/auth/register", map[string]any{
		"email": email, "password": password,
		"deviceId": device, "deviceName": "PC",
	}, "")
	return code
}

func (h *harness) login(t *testing.T, email, password, device string) map[string]any {
	t.Helper()
	code, body := h.do(t, "POST", "/v1/auth/login", map[string]any{
		"email": email, "password": password, "deviceId": device, "deviceName": "PC",
	}, "")
	if code != http.StatusOK {
		t.Fatalf("登录失败: status=%d body=%v", code, body)
	}
	return body
}

func asInt(t *testing.T, v any) int {
	t.Helper()
	f, ok := v.(float64)
	if !ok {
		t.Fatalf("不是数字: %#v", v)
	}
	return int(f)
}

func TestHealth(t *testing.T) {
	h := newHarness(t)
	code, body := h.do(t, "GET", "/healthz", nil, "")
	if code != http.StatusOK {
		t.Fatalf("healthz status=%d", code)
	}
	if body["ok"] != true || body["dbOk"] != true {
		t.Fatalf("healthz 报告不健康: %v", body)
	}
}

func TestRegisterThenLoginThenRefresh(t *testing.T) {
	h := newHarness(t)

	if code := h.register(t, testEmail, testPassword, testDeviceA); code != http.StatusCreated {
		t.Fatalf("注册应返回 201，得到 %d", code)
	}

	tokens := h.login(t, testEmail, testPassword, testDeviceA)
	access, _ := tokens["accessToken"].(string)
	refresh, _ := tokens["refreshToken"].(string)
	if access == "" || refresh == "" {
		t.Fatalf("登录响应缺少 token: %v", tokens)
	}
	if tokens["deviceState"] != store.DeviceActive {
		t.Fatalf("deviceState 应为 active，得到 %v", tokens["deviceState"])
	}

	code, me := h.do(t, "GET", "/v1/me", nil, access)
	if code != http.StatusOK || me["email"] != testEmail {
		t.Fatalf("/v1/me status=%d body=%v", code, me)
	}

	code, second := h.do(t, "POST", "/v1/auth/refresh", map[string]any{"refreshToken": refresh}, "")
	if code != http.StatusOK {
		t.Fatalf("refresh status=%d body=%v", code, second)
	}
	if second["refreshToken"] == refresh {
		t.Fatal("refresh 之后旧 token 仍被返回，说明没有轮换")
	}
	if second["accessToken"] == access {
		t.Fatal("access token 未更换")
	}
}

func TestRefreshReplayRevokesWholeFamily(t *testing.T) {
	h := newHarness(t)
	if code := h.register(t, testEmail, testPassword, testDeviceA); code != http.StatusCreated {
		t.Fatalf("注册失败: %d", code)
	}
	r1, _ := h.login(t, testEmail, testPassword, testDeviceA)["refreshToken"].(string)

	code, once := h.do(t, "POST", "/v1/auth/refresh", map[string]any{"refreshToken": r1}, "")
	if code != http.StatusOK {
		t.Fatalf("第一次 refresh 应成功: %d %v", code, once)
	}
	r2, _ := once["refreshToken"].(string)

	// Replaying r1 is the signature of a stolen token.
	code, replay := h.do(t, "POST", "/v1/auth/refresh", map[string]any{"refreshToken": r1}, "")
	if code != http.StatusUnauthorized {
		t.Fatalf("重放应返回 401，得到 %d %v", code, replay)
	}

	// ... and it must burn the whole family, including the legitimately
	// rotated r2.
	code, _ = h.do(t, "POST", "/v1/auth/refresh", map[string]any{"refreshToken": r2}, "")
	if code != http.StatusUnauthorized {
		t.Fatalf("重放检测后同家族 r2 也应失效，得到 %d", code)
	}
}

func TestLoginWrongPassword(t *testing.T) {
	h := newHarness(t)
	if code := h.register(t, testEmail, testPassword, testDeviceA); code != http.StatusCreated {
		t.Fatalf("注册失败: %d", code)
	}

	code, body := h.do(t, "POST", "/v1/auth/login", map[string]any{
		"email": testEmail, "password": "definitely-not-it", "deviceId": testDeviceA,
	}, "")
	if code != http.StatusUnauthorized {
		t.Fatalf("错误密码应返回 401，得到 %d", code)
	}
	errObj, _ := body["error"].(map[string]any)
	if errObj["code"] != codeInvalidCredentials {
		t.Fatalf("错误码应为 %s，得到 %v", codeInvalidCredentials, errObj["code"])
	}
}

func TestLoginUnknownEmailIsNotDistinguishable(t *testing.T) {
	h := newHarness(t)

	code, body := h.do(t, "POST", "/v1/auth/login", map[string]any{
		"email": "nobody@example.com", "password": "whatever-long-enough", "deviceId": testDeviceA,
	}, "")
	if code != http.StatusUnauthorized {
		t.Fatalf("不存在邮箱应返回 401，得到 %d", code)
	}
	errObj, _ := body["error"].(map[string]any)
	if errObj["code"] != codeInvalidCredentials {
		t.Fatalf("错误码应与密码错误一致，得到 %v", errObj["code"])
	}
}

func TestRegisterDuplicateEmail(t *testing.T) {
	h := newHarness(t)
	if code := h.register(t, testEmail, testPassword, testDeviceA); code != http.StatusCreated {
		t.Fatalf("首次注册失败: %d", code)
	}
	// Different device id, so the device-ownership precheck does not fire.
	if code := h.register(t, testEmail, testPassword, testDeviceB); code != http.StatusConflict {
		t.Fatalf("重复邮箱应返回 409，得到 %d", code)
	}
}

func TestRegisterRejectsWeakPassword(t *testing.T) {
	h := newHarness(t)
	code, _ := h.do(t, "POST", "/v1/auth/register", map[string]any{
		"email": testEmail, "password": "1234567890", "deviceId": testDeviceA,
	}, "")
	if code != http.StatusBadRequest {
		t.Fatalf("弱密码应被拒绝，得到 %d", code)
	}
}

func TestUnauthorizedWithoutToken(t *testing.T) {
	h := newHarness(t)
	if code, _ := h.do(t, "GET", "/v1/me", nil, ""); code != http.StatusUnauthorized {
		t.Fatalf("无 token 应 401，得到 %d", code)
	}
	if code, _ := h.do(t, "GET", "/v1/me", nil, "not-a-real-token"); code != http.StatusUnauthorized {
		t.Fatalf("伪造 token 应 401，得到 %d", code)
	}
}

func TestDeviceListAndAddressReport(t *testing.T) {
	h := newHarness(t)
	if code := h.register(t, testEmail, testPassword, testDeviceA); code != http.StatusCreated {
		t.Fatalf("注册失败: %d", code)
	}

	tokenA, _ := h.login(t, testEmail, testPassword, testDeviceA)["accessToken"].(string)
	// Second device on the same account.
	h.login(t, testEmail, testPassword, testDeviceB)

	code, list := h.do(t, "GET", "/v1/devices", nil, tokenA)
	if code != http.StatusOK {
		t.Fatalf("设备列表 status=%d", code)
	}
	devices, _ := list["devices"].([]any)
	if len(devices) != 2 {
		t.Fatalf("应有 2 台设备，得到 %d", len(devices))
	}

	code, _ = h.do(t, "POST", "/v1/devices/self/addr", map[string]any{
		"host": "203.0.113.9", "port": 45871,
	}, tokenA)
	if code != http.StatusNoContent {
		t.Fatalf("上报地址应返回 204，得到 %d", code)
	}

	_, list = h.do(t, "GET", "/v1/devices", nil, tokenA)
	devices, _ = list["devices"].([]any)
	for _, raw := range devices {
		d := raw.(map[string]any)
		if d["id"] == testDeviceA {
			if asInt(t, d["lastPort"]) != 45871 {
				t.Fatalf("lastPort 应为 45871，得到 %v", d["lastPort"])
			}
			if d["isSelf"] != true {
				t.Fatal("当前设备 isSelf 应为 true")
			}
			return
		}
	}
	t.Fatal("列表里找不到设备 A")
}

func TestDeleteDeviceRevokesItsTokens(t *testing.T) {
	h := newHarness(t)
	if code := h.register(t, testEmail, testPassword, testDeviceA); code != http.StatusCreated {
		t.Fatalf("注册失败: %d", code)
	}

	tokenB, _ := h.login(t, testEmail, testPassword, testDeviceB)["accessToken"].(string)

	code, _ := h.do(t, "DELETE", "/v1/devices/"+testDeviceB, nil, tokenB)
	if code != http.StatusNoContent {
		t.Fatalf("删除设备应返回 204，得到 %d", code)
	}

	// The access token belonging to the deleted device must be dead.
	if code, _ := h.do(t, "GET", "/v1/me", nil, tokenB); code != http.StatusUnauthorized {
		t.Fatalf("删除设备后其 token 应失效，得到 %d", code)
	}
}

func TestSetAddrRejectsBadPort(t *testing.T) {
	h := newHarness(t)
	if code := h.register(t, testEmail, testPassword, testDeviceA); code != http.StatusCreated {
		t.Fatalf("注册失败: %d", code)
	}
	token, _ := h.login(t, testEmail, testPassword, testDeviceA)["accessToken"].(string)

	code, _ := h.do(t, "POST", "/v1/devices/self/addr", map[string]any{"port": 0}, token)
	if code != http.StatusBadRequest {
		t.Fatalf("端口 0 应被拒绝，得到 %d", code)
	}
}

func TestUnknownRouteReturnsJSON404(t *testing.T) {
	h := newHarness(t)
	code, body := h.do(t, "GET", "/v1/nope", nil, "")
	if code != http.StatusNotFound {
		t.Fatalf("未知路径应 404，得到 %d", code)
	}
	if _, ok := body["error"]; !ok {
		t.Fatalf("404 应返回 JSON error 信封，得到 %v", body)
	}
}

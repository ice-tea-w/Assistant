package httpapi

import (
	"errors"
	"net/http"

	"assistant/account/internal/store"
)

type deviceDTO struct {
	ID        string `json:"id"`
	Name      string `json:"name"`
	Platform  string `json:"platform"`
	State     string `json:"state"`
	LastIP    string `json:"lastIp"`
	LastPort  int    `json:"lastPort"`
	LastSeen  int64  `json:"lastSeen"`
	CreatedAt int64  `json:"createdAt"`
	IsSelf    bool   `json:"isSelf"`
}

type addrRequest struct {
	Host string `json:"host"`
	Port int    `json:"port"`
}

func (a *API) handleListDevices(w http.ResponseWriter, r *http.Request) {
	au := userFrom(r)
	if au == nil {
		a.fail(w, http.StatusUnauthorized, codeUnauthorized, "未登录")
		return
	}

	devs, err := a.store.ListDevices(r.Context(), au.User.ID)
	if err != nil {
		a.log.Error("列出设备失败", "err", err, "user", au.User.ID)
		a.fail(w, http.StatusInternalServerError, codeInternal, "服务器内部错误")
		return
	}

	out := make([]deviceDTO, 0, len(devs))
	for _, d := range devs {
		out = append(out, deviceDTO{
			ID:        d.ID,
			Name:      d.Name,
			Platform:  d.Platform,
			State:     d.State,
			LastIP:    d.LastIP,
			LastPort:  d.LastPort,
			LastSeen:  d.LastSeen,
			CreatedAt: d.CreatedAt,
			IsSelf:    d.ID == au.Token.DeviceID,
		})
	}
	writeJSON(w, http.StatusOK, map[string]any{"devices": out})
}

// handleSetAddr records the port this device listens on.
//
// The IP always comes from the TCP peer, never from the client: a self-reported
// address is unverifiable and would let a device point its peers at a victim.
// The reported port is the only field we cannot observe, so it is accepted
// as-is (bounded to 1..65535) and labelled "self-reported" in the API docs.
func (a *API) handleSetAddr(w http.ResponseWriter, r *http.Request) {
	au := userFrom(r)
	if au == nil {
		a.fail(w, http.StatusUnauthorized, codeUnauthorized, "未登录")
		return
	}

	var req addrRequest
	if err := decodeJSON(w, r, &req); err != nil {
		a.fail(w, http.StatusBadRequest, codeInvalidRequest, "请求体不是合法 JSON")
		return
	}
	if req.Port < 1 || req.Port > 65535 {
		a.fail(w, http.StatusBadRequest, codeInvalidRequest, "端口必须在 1..65535")
		return
	}
	if len(req.Host) > 255 {
		a.fail(w, http.StatusBadRequest, codeInvalidRequest, "host 过长")
		return
	}

	ip := clientIP(r)
	if err := a.store.SetDeviceAddr(r.Context(), au.User.ID, au.Token.DeviceID, ip, req.Port); err != nil {
		if errors.Is(err, store.ErrNotFound) {
			a.fail(w, http.StatusNotFound, codeNotFound, "设备不存在")
			return
		}
		a.log.Error("更新设备地址失败", "err", err, "user", au.User.ID)
		a.fail(w, http.StatusInternalServerError, codeInternal, "服务器内部错误")
		return
	}

	a.audit(r.Context(), "device_addr", au.User.ID, au.Token.DeviceID, ip, req.Host)
	w.WriteHeader(http.StatusNoContent)
}

func (a *API) handleApproveDevice(w http.ResponseWriter, r *http.Request) {
	au := userFrom(r)
	if au == nil {
		a.fail(w, http.StatusUnauthorized, codeUnauthorized, "未登录")
		return
	}
	id := r.PathValue("id")

	d, err := a.store.Device(r.Context(), au.User.ID, id)
	if err != nil {
		a.fail(w, http.StatusNotFound, codeNotFound, "设备不存在")
		return
	}
	if d.State == store.DeviceRevoked {
		a.fail(w, http.StatusConflict, codeConflict, "设备已被吊销，无法重新批准")
		return
	}
	if err := a.store.SetDeviceState(r.Context(), au.User.ID, id, store.DeviceActive); err != nil {
		a.log.Error("批准设备失败", "err", err)
		a.fail(w, http.StatusInternalServerError, codeInternal, "服务器内部错误")
		return
	}

	a.audit(r.Context(), "device_approve", au.User.ID, id, clientIP(r), "")
	w.WriteHeader(http.StatusNoContent)
}

func (a *API) handleDeleteDevice(w http.ResponseWriter, r *http.Request) {
	au := userFrom(r)
	if au == nil {
		a.fail(w, http.StatusUnauthorized, codeUnauthorized, "未登录")
		return
	}
	id := r.PathValue("id")

	// Kill its sessions before removing the row; otherwise a revoked device
	// could keep using an access token that is still inside its TTL.
	if err := a.store.RevokeDeviceTokens(r.Context(), au.User.ID, id, a.now().Unix()); err != nil {
		a.log.Error("撤销设备 token 失败", "err", err)
	}
	if err := a.store.DeleteDevice(r.Context(), au.User.ID, id); err != nil {
		if errors.Is(err, store.ErrNotFound) {
			a.fail(w, http.StatusNotFound, codeNotFound, "设备不存在")
			return
		}
		a.log.Error("删除设备失败", "err", err)
		a.fail(w, http.StatusInternalServerError, codeInternal, "服务器内部错误")
		return
	}

	a.audit(r.Context(), "device_delete", au.User.ID, id, clientIP(r), "")
	w.WriteHeader(http.StatusNoContent)
}

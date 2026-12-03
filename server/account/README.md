# assistant-account

账号与设备授权服务。设计文档：`docs/architecture/账号与设备授权服务-设计.md`。

**边界**：只存账号、密码哈希、设备名册和客户端上报的端口。同步的文件一个字节都不经过这里。

---

## 目录

```
cmd/account/          main + Windows 服务宿主
internal/config/      flag / 环境变量
internal/store/       SQLite：schema、迁移、全部 SQL
internal/auth/        Argon2id PHC、不透明 token
internal/ratelimit/   令牌桶 + 登录失败锁
internal/httpapi/     路由、中间件、handler
```

依赖方向：`httpapi → store/auth/ratelimit → config`。`store` 不认识 HTTP，`auth` 不认识数据库。

---

## 本地开发

```powershell
# 1) 让 go 可用（本机把工具链放在仓库 tools\ 下，默认 GOPATH 不可写）
Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass -Force
. .\scripts\server\go-env.ps1

# 2) 编译与测试
Set-Location .\server\account
go build ./...
go vet ./...
go test ./...
```

测试不需要网络，也不需要启动服务器：HTTP 层用 `httptest`，数据库用 `t.TempDir()`。

---

## 前台跑一遍

```powershell
go run .\cmd\account -addr 127.0.0.1:18443 -db .\_dev\dev.db -console -debug
```

```powershell
$h = Invoke-RestMethod http://127.0.0.1:18443/healthz
$reg = Invoke-RestMethod -Method Post -Uri http://127.0.0.1:18443/v1/auth/register `
  -ContentType application/json -Body (@{
    email='me@example.com'; password='correct horse battery'
    deviceId='0123456789abcdef0123456789abcdef'; deviceName='dev-pc'
  } | ConvertTo-Json)
```

`-console` 关掉服务检测；不加它、且由 SCM 启动时，进程会走 Windows 服务分支。

---

## 配置

| flag | 环境变量 | 默认 | 说明 |
|---|---|---|---|
| `-addr` | `ACCOUNT_ADDR` | `:8443` | 监听地址 |
| `-db` | `ACCOUNT_DB` | `account.db` | SQLite 路径；相对路径以 exe 所在目录为基准 |
| `-tls-cert` | `ACCOUNT_TLS_CERT` | — | 证书链 PEM；与 `-tls-key` 同时给出才启用 TLS |
| `-tls-key` | `ACCOUNT_TLS_KEY` | — | 私钥 PEM |
| `-console` | — | false | 强制前台 |
| `-debug` | — | false | debug 日志 |
| `-access-ttl` | — | 30m | access token 有效期 |
| `-refresh-ttl` | — | 720h | refresh token 有效期 |
| `-backup` | — | — | 执行 `VACUUM INTO` 后退出 |

没有 `-tls-cert` 时服务以**明文 HTTP** 启动，并打一条 WARN。只允许两种情况：回环调试、或前面有反向代理替你终止 TLS。

---

## 接口

| 方法 | 路径 | 鉴权 |
|---|---|---|
| GET | `/healthz` | — |
| POST | `/v1/auth/register` | — |
| POST | `/v1/auth/login` | — |
| POST | `/v1/auth/refresh` | — |
| POST | `/v1/auth/logout` | Bearer |
| GET | `/v1/me` | Bearer |
| GET | `/v1/devices` | Bearer |
| POST | `/v1/devices/self/addr` | Bearer |
| POST | `/v1/devices/{id}/approve` | Bearer |
| DELETE | `/v1/devices/{id}` | Bearer |

错误统一为 `{"error":{"code":"...","message":"..."}}`，`code` 稳定、`message` 仅供人看。

---

## 安全上刻意做的几件事

- **密码**：只存 Argon2id PHC（`m=19456,t=2,p=1`）。并发闸门 3，满了直接 429，不排队。
- **用户枚举**：账号不存在时也跑一次 Argon2，响应时间与密码错误一致；两种情况返回同一个 `INVALID_CREDENTIALS`。
- **Token**：32 字节随机，库存 SHA-256。refresh 一次性轮换；同一 token 用第二次 → 撤销整个 family（含合法客户端的当前 token），记 `replay_detected`。
- **限流**：注册 5/小时/IP，登录 10/分钟/IP，同账号连错 5 次锁 15 分钟。
- **设备归属**：`deviceId` 全局唯一，跨账号抢占返回 409，不静默改归属。
- **地址上报**：IP 取 TCP 对端，永远不信客户端自报；只有端口采纳客户端值（服务端观测不到监听端口）。
- **审计**：只追加，不含密码/原始 token/请求体；写失败只告警，不影响请求。

---

## 数据与备份

数据库是 WAL 模式，`-wal` / `-shm` 必须跟主库一起备份——用 `VACUUM INTO` 拿一致性快照：

```powershell
.\assistant-account.exe -db C:\AssistantServer\account.db -backup C:\AssistantServer\backups\account-20261202.db
```

目标文件必须不存在（SQLite 拒绝覆盖）。

---

## 与设计稿的偏离（如实记录）

1. **token 表统一**：设计稿只写了 `refresh_tokens`，实现里 access 与 refresh 共用 `tokens` 表（`kind` 区分）。这样 access 也能被即时撤销（删设备、登出、重放检测），代价是每次请求多一次本地 SQLite 查询（微秒级）。
2. **注册即激活设备**：`state` 直接 `active`，邮箱验证不阻塞使用。设计文档 §8 已把它列为 v1.1 项。
3. **弱密码表只有 16 条**，不是 10 万条。真正的防线是 10 字符下限 + Argon2id。
4. **没有邮箱验证 / 找回密码**，`/v1/auth/verify-email` 也未实现（设计稿里是 v1.1）。
5. **服务端不校验地址可达性**，也不做 NAT 探测——它拿不到这些信息。

---

## Windows 服务

```powershell
sc.exe create AssistantAccount binPath= "C:\AssistantServer\assistant-account.exe" start= auto obj= LocalSystem
sc.exe description AssistantAccount "Assistant 账号与设备授权服务"
sc.exe failure AssistantAccount reset= 86400 actions= restart/5000/restart/15000/restart/60000
sc.exe start AssistantAccount
```

服务模式下日志写 `<db 所在目录>\logs\account-YYYYMMDD.log`（跨天不自动切，重启才换文件）。

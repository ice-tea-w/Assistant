# 账号服务 · 服务器落地手册

> 对应设计：`docs/architecture/账号与设备授权服务-设计.md`
> 适用：阿里云 ECS `ecs.e-c1m1.large`（2 vCPU / 2 GiB / 40 GiB / Windows Server 2022）
> 目标：**三小时内**从"刚开通"到"服务能被 `sc start` 拉起、8443 能通"。

---

## 0. 先记住三条

1. **RDP（3389）对全网开放 = 每天几千次爆破尝试。** 阿里云新实例的默认安全组常常是"放通全部端口"，这是最需要立刻改的东西。
2. **Windows Update 下载走公网流量，按流量计费是要花钱的。** 装完系统先把传递优化限流、把预算告警开起来。
3. **这台机器只是开发/灰度环境。** 2 GiB 跑 Windows + 真实用户量不现实，别拿它做容量规划。

---

## 1. 第一小时：阿里云控制台（不登服务器）

实例状态显示「实例初始化中」时，先做这些。

### 1.1 重置密码

按量付费的 Windows 实例**首次必须重置密码才能 RDP**：

`实例详情 → 更多 → 密码/密钥 → 重置实例密码` → 设一个 20 位以上、不在任何字典里的密码 → **重启实例**生效。

> 顺手把默认用户名 `Administrator` 改掉（`计算机管理 → 本地用户和组`）。改了之后 RDP 要用 `新用户名`，且**先确认能用再注销**。

### 1.2 安全组（最关键的一步）

`实例详情 → 安全组 → 配置规则 → 入方向`

| 优先级 | 类型 | 端口 | 授权对象 | 说明 |
|---|---|---|---|---|
| 1 | 自定义 TCP | 3389 | **你宽带的固定公网 IP/32** | 只让自己连 |
| 2 | 自定义 TCP | 8443 | 0.0.0.0/0 | 账号 API |
| 3 | 全部 | -1/-1 | 0.0.0.0/0 | **删除或改为拒绝** |

- 家里是动态 IP 的话，选项：① 查运营商要固定 IP；② 只在需要时临时加规则；③ 走 Tailscale/ZeroTier 之类组网后 3389 只对内网。**不要因为图省事把 3389 放开给全网。**
- 8443 对全网开放是预期内的（客户端要连），靠限流 + fail2ban 扛扫描。

### 1.3 自动快照

`存储与快照 → 自动快照策略` → 新建：每周 1 次、保留 4 份。40 GiB 每份快照约几毛钱，比数据丢了强。

### 1.4 预算告警

`费用与成本 → 预算管理` → 设 50 元/月告警。按流量计费的机器**没有流量上限**，一个跑飞的进程就能烧掉一个月饭钱。

---

## 2. 第二小时：RDP 进去，跑加固脚本

```powershell
# 1) 用管理员身份打开 PowerShell
# 2) 把 scripts\server\harden-windows.ps1 拷到服务器（RDP 剪贴板或 scp）
# 3) 先预演，确认改动范围
.\harden-windows.ps1 -WhatIf

# 4) 真正执行（先不加 -AllowRdpFromIp，避免把自己锁在外面）
.\harden-windows.ps1

# 5) 确认自己的固定出口 IP 后，再单独收紧 RDP
.\harden-windows.ps1 -AllowRdpFromIp 203.0.113.7
```

脚本做了什么、为什么，见文件头注释。**它不会改 RDP 端口**——改端口是"一次做错就失联"的操作，收益远小于限源 IP。

> 万一把自己锁在外面：阿里云控制台有 **VNC 远程连接**（`实例 → 远程连接 → VNC`），不需要 3389。这是救命的最后一条路，记得它能用。

### 2.1 顺手关掉流量黑洞

```powershell
# 传递优化限流：Windows Update 的 P2P 分发会吃上行流量
Set-ItemProperty -Path 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\DeliveryOptimization\Config' `
  -Name DODownloadMode -Value 0 -Type DWord   # 0 = 只用 HTTP，不做 P2P
```

---

## 3. 第三小时：部署 Go 服务

### 3.1 本地交叉编译

```powershell
# 在仓库根执行
Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass -Force
. .\scripts\server\go-env.ps1

Set-Location .\server\account
go test ./...        # 先确认全绿
go build -trimpath -ldflags "-s -w" -o assistant-account.exe .\cmd\account
```

产物约 11 MB，**无运行时依赖**（SQLite 是纯 Go 实现，不需要 `sqlite3.dll`、不需要 gcc），拷过去就能跑。

源码与接口说明见 [`server/account/README.md`](../../server/account/README.md)。

### 3.2 生成证书（自建 CA）

用脚本，不要手敲命令。**建议在本地生成**，这样 CA 私钥永远不接触公网服务器：

```powershell
# 本地（需要 openssl：Git for Windows 自带，脚本会自动找到）
.\scripts\server\make-certs.ps1 -Ip 223.4.210.31 -OutDir .\tls-out
```

产出四个文件，脚本自动校验证书链、SAN、私钥配对，并打印 SHA-256 指纹：

| 文件 | 去哪 |
|---|---|
| `ca.crt` | **内置进客户端**（换叶子证书不用发版） |
| `ca.key` | 留在本地离线保存，**永远不要拷到服务器** |
| `server.crt` / `server.key` | 拷到服务器，喂给 `-tls-cert` / `-tls-key` |

行为：

- **CA 已存在时复用**，不会让已发布的客户端失效；
- 现有 `server.crt` 的 SAN 不含本次 IP 时**自动重签叶子**——换公网 IP 只需重跑；
- `-Force` 才重建 CA，那会让所有已内置旧 `ca.crt` 的客户端连不上，脚本会先警告；
- `-RemoveCaKey` 在确认已离线保存后删除私钥。

> 脚本内部就是 `openssl req -x509` + `openssl x509 -req -extfile`，已处理 Git 版 openssl
> 把 `/CN=xxx` 误当 Unix 路径改写的坑（临时设 `MSYS2_ARG_CONV_EXCL=*`）。
> 实测：OpenSSL 3.5.7，TLS 1.3 握手 + `Verification: OK` + SAN 主机名匹配。

### 3.3 注册为 Windows 服务

```powershell
$root = 'C:\AssistantServer'

sc.exe create AssistantAccount `
      binPath= "$root\assistant-account.exe" `
      start=   auto `
      obj=     LocalSystem
sc.exe description AssistantAccount "Assistant 账号与设备授权服务"
sc.exe failure AssistantAccount reset= 86400 actions= restart/5000/restart/15000/restart/60000

sc.exe start AssistantAccount
sc.exe query AssistantAccount
```

> `obj= LocalSystem` 最简单，但权限过大。更稳的是建一个专用低权账号（`net user svc_assistant <随机密码> /add`），
> 然后把 `C:\AssistantServer` 的 ACL 授权给它、用 `obj= ".\svc_assistant" password= "..."`。
> 第一版图快可以先用 LocalSystem，**上线前必须换掉**。

### 3.4 验证

```powershell
# 本机回环
curl.exe -k https://127.0.0.1:8443/healthz

# 从开发机验证（证书是自签的，先 -k 或指定 --cacert ca.crt）
curl.exe --cacert ca.crt https://223.4.210.31:8443/healthz
```

期望：`{"ok":true,"version":"...","dbOk":true}`。

不通的话按顺序查：服务是否 Running → `Get-NetTCPConnection -LocalPort 8443` → Windows 防火墙规则 → 安全组 → 证书 SAN 是否含该 IP。

---

## 4. 日志与备份

```powershell
# 每日备份（计划任务，凌晨 3 点）
$action = New-ScheduledTaskAction -Execute 'C:\AssistantServer\assistant-account.exe' -Argument '-backup'
$trigger = New-ScheduledTaskTrigger -Daily -At '03:00'
Register-ScheduledTask -TaskName 'AssistantAccount-Backup' -Action $action -Trigger $trigger -RunLevel Highest
```

备份实现用 SQLite 的 `VACUUM INTO 'backups\account-YYYYMMDD.db'`（在线一致快照，不用停服务）。
保留 14 天，超过的删。备份目录**不要**放 C 盘以外的地方（40 GiB 单盘，没有第二块盘）。

查看日志：
```powershell
Get-Content C:\AssistantServer\logs\account-$(Get-Date -Format 'yyyyMMdd').log -Tail 50
```

---

## 5. 完成判据

- [ ] 安全组入站只剩 3389（限源）和 8443
- [ ] `harden-windows.ps1` 全部步骤 OK，无 FAIL
- [ ] 自动快照策略已生效
- [ ] `sc.exe query AssistantAccount` → `RUNNING`
- [ ] 公网 `https://223.4.210.31:8443/healthz` 返回 `ok:true`
- [ ] `ca.key` 已离线保存且已从服务器删除
- [ ] 预算告警已设置

---

## 6. 常见坑

| 现象 | 原因 | 处理 |
|---|---|---|
| RDP 连不上但 VNC 能连 | 安全组或防火墙挡了 3389 | 控制台 VNC 进去改规则 |
| `sc start` 报 1053 | exe 没有实现服务控制入口 | 用 `x/sys/windows/svc` 包 `Run()`，别只写 `main()` |
| 客户端报证书错误 | SAN 里没有该 IP，或客户端装的是叶子证书而不是 CA | 重新签，SAN 加 `IP:x.x.x.x`；客户端内置 `ca.crt` |
| 服务跑一阵后 OOM | Argon2 并发没闸门 | `semaphore.NewWeighted(3)`，超出直接 429 |
| 流量费异常 | Windows Update / 传递优化 P2P | 见 §2.1，并把 `DODownloadMode` 设为 0 |
| `curl -k` 能通但客户端不通 | 客户端用的是 Schannel 后端，没带 `qschannelbackend.dll` | 打包必须包含 `Qt6/plugins/tls/` 两个 dll（见直连设计 §13.4） |

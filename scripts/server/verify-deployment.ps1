#requires -Version 5.1
<#
.SYNOPSIS
    从任意一台机器验证已部署的助理账号服务（TLS、证书链、healthz、可选注册/登录）。

.DESCRIPTION
    证书验证交给 openssl（OpenSSL 自己的 TLS 栈，不受 Windows Schannel 与系统证书库影响），
    应用层用 curl -k 访问——证书已经单独验过了，这里不再重复校验。
    这样即使本机 Schannel 有奇葩问题，也能分清"证书错"和"服务错"。

.PARAMETER Target
    服务器 IP 或域名

.PARAMETER Port
    端口，默认 8443

.PARAMETER ExpectedName
    证书 SAN 里应当出现的名字。默认等于 Target；连 127.0.0.1 测生产证书时用它指定真实 IP。

.PARAMETER CaFile
    自建 CA 证书。默认依次查找 tls\ca.crt、..\..\dist\account-server\tls\ca.crt

.PARAMETER Full
    额外做一次注册 + 登录 + /v1/me（会消耗该 IP 每小时 5 次的注册配额）

.EXAMPLE
    .\verify-deployment.ps1 223.4.210.31

.EXAMPLE
    .\verify-deployment.ps1 127.0.0.1 -Port 18443 -ExpectedName 223.4.210.31
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true, Position = 0)]
    [string] $Target,

    [int] $Port = 8443,

    [string] $ExpectedName = '',

    [string] $CaFile = '',

    [string] $OpenSSL = '',

    [switch] $Full
)

$ErrorActionPreference = 'Stop'

if (-not $ExpectedName) { $ExpectedName = $Target }

$script:PassCount = 0
$script:FailCount = 0

function Check([string] $Name, [bool] $Condition, [string] $Detail = '') {
    if ($Condition) {
        $script:PassCount = [int]$script:PassCount + 1
        Write-Host "  [PASS] $Name" -ForegroundColor Green
    } else {
        $script:FailCount = [int]$script:FailCount + 1
        Write-Host "  [FAIL] $Name" -ForegroundColor Red
        if ($Detail) { Write-Host "         $Detail" -ForegroundColor DarkYellow }
    }
}

# ---------------------------------------------------------------- 前置
Write-Host ''
Write-Host "验证 $Target`:$Port （证书名 $ExpectedName）" -ForegroundColor Cyan

if (-not $CaFile) {
    $candidates = @(
        (Join-Path $PSScriptRoot 'tls\ca.crt'),
        (Join-Path $PSScriptRoot '..\..\dist\account-server\tls\ca.crt')
    )
    foreach ($c in $candidates) {
        if (Test-Path $c) { $CaFile = (Resolve-Path $c).Path; break }
    }
}
if (-not $CaFile -or -not (Test-Path $CaFile)) {
    Write-Host '  找不到 CA 证书，请用 -CaFile 指定 ca.crt' -ForegroundColor Red
    exit 2
}
Write-Host "  CA: $CaFile"

function Find-OpenSSL {
    param([string] $Hint)
    if ($Hint) { if (Test-Path $Hint) { return (Resolve-Path $Hint).Path } else { return '' } }
    $cmd = Get-Command openssl -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    foreach ($c in @(
        'C:\Program Files\Git\usr\bin\openssl.exe',
        'C:\Program Files\Git\mingw64\bin\openssl.exe',
        'C:\Program Files\OpenSSL-Win64\bin\openssl.exe'
    )) { if (Test-Path $c) { return $c } }
    return ''
}

$opensslExe = Find-OpenSSL -Hint $OpenSSL

# ---------------------------------------------------------------- 1. TCP
Write-Host ''
Write-Host '1. TCP 连通' -ForegroundColor Cyan

$tcpOk = $false
try {
    $client = [System.Net.Sockets.TcpClient]::new()
    try {
        $task = $client.ConnectAsync($Target, $Port)
        $tcpOk = $task.Wait(5000) -and $client.Connected
    } finally { $client.Dispose() }
} catch { $tcpOk = $false }

Check "TCP $Target`:$Port" $tcpOk '安全组是否放通？服务是否 Running？'
if (-not $tcpOk) { exit 1 }

# ---------------------------------------------------------------- 2. TLS
Write-Host ''
Write-Host '2. TLS 与证书链' -ForegroundColor Cyan

if (-not $opensslExe) {
    Write-Host '  [SKIP] 本机没有 openssl，跳过链验证（装 Git for Windows 即可获得）' -ForegroundColor Yellow
} else {
    $savedEap = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $out = '' | & $opensslExe s_client -connect "${Target}:${Port}" `
        -CAfile $CaFile -verify_hostname $ExpectedName -verify_return_error -brief 2>&1
    $ErrorActionPreference = $savedEap
    $joined = $out -join "`n"

    Check '证书链校验 Verification: OK' ($joined -match 'Verification: OK') $joined

    if ($joined -match 'Protocol version: (\S+)') {
        $proto = $Matches[1]
        Check "TLS 版本 $proto" ($proto -in @('TLSv1.2','TLSv1.3')) $joined
    }
    if ($joined -match 'Verified peername: (\S+)') {
        Check "SAN 匹配 $($Matches[1])" ($Matches[1] -eq $ExpectedName) $joined
    }
}

# ---------------------------------------------------------------- 3. healthz
Write-Host ''
Write-Host '3. /healthz' -ForegroundColor Cyan

$health = $null
$curl = Get-Command curl.exe -ErrorAction SilentlyContinue
if ($curl) {
    $savedEap = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $raw = (& curl.exe -sS -k --max-time 8 "https://${Target}:${Port}/healthz" 2>&1) -join ''
    $ErrorActionPreference = $savedEap
    try { $health = $raw | ConvertFrom-Json } catch { $health = $null; $rawOut = $raw }
} else {
    [System.Net.ServicePointManager]::ServerCertificateValidationCallback = { $true }
    try {
        $wc = [System.Net.WebClient]::new()
        $health = $wc.DownloadString("https://${Target}:${Port}/healthz") | ConvertFrom-Json
    } catch { $health = $null } finally {
        [System.Net.ServicePointManager]::ServerCertificateValidationCallback = $null
    }
}

Check 'healthz 返回 JSON' ($null -ne $health) ($raw)
if ($health) {
    Check 'ok = true'  ($health.ok -eq $true)
    Check 'dbOk = true' ($health.dbOk -eq $true)
    Write-Host "         版本: $($health.version)"
}

# ---------------------------------------------------------------- 4. 应用层
if ($Full) {
    Write-Host ''
    Write-Host '4. 注册 / 登录 / me' -ForegroundColor Cyan

    [System.Net.ServicePointManager]::ServerCertificateValidationCallback = { $true }
    try {
        $stamp  = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds()
        $email  = "verify-$stamp-$((Get-Random -Minimum 1000 -Maximum 9999))@example.com"
        $testPassword   = 'deploy-check-password-2026'
        $device = -join ((1..32) | ForEach-Object { '{0:x}' -f (Get-Random -Minimum 0 -Maximum 16) })
        $base   = "https://${Target}:${Port}"

        $reg = Invoke-RestMethod -Method Post -Uri "$base/v1/auth/register" -ContentType 'application/json' -Body (@{
            email = $email; password = $testPassword; deviceId = $device; deviceName = 'deploy-check'
        } | ConvertTo-Json)
        Check '注册返回 userId' ($reg.userId.Length -eq 32)

        $login = Invoke-RestMethod -Method Post -Uri "$base/v1/auth/login" -ContentType 'application/json' -Body (@{
            email = $email; password = $testPassword; deviceId = $device; deviceName = 'deploy-check'
        } | ConvertTo-Json)
        Check '登录拿到 token' (-not [string]::IsNullOrEmpty($login.accessToken))

        $me = Invoke-RestMethod -Uri "$base/v1/me" -Headers @{ Authorization = "Bearer $($login.accessToken)" }
        Check 'me 邮箱一致' ($me.email -eq $email)

        $devs = Invoke-RestMethod -Uri "$base/v1/devices" -Headers @{ Authorization = "Bearer $($login.accessToken)" }
        Check '设备列表含本机' ($devs.devices.Count -ge 1)

        Write-Host "         测试账号: $email （部署验证用，可留可删）"
    } catch {
        Check '应用层请求' $false $_.Exception.Message
    } finally {
        [System.Net.ServicePointManager]::ServerCertificateValidationCallback = $null
    }
}

# ---------------------------------------------------------------- 汇总
Write-Host ''
Write-Host '================================================================' -ForegroundColor Cyan
Write-Host (" {0} 通过 / {1} 失败" -f $script:PassCount, $script:FailCount) -ForegroundColor $(if ($script:FailCount -eq 0) { 'Green' } else { 'Red' })
Write-Host '================================================================'

if ($script:FailCount -gt 0) { exit 1 }

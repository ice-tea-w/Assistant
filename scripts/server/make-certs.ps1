#requires -Version 5.1
<#
.SYNOPSIS
    为 assistant-account 生成自建 CA 与服务器证书（幂等、带校验）。

.DESCRIPTION
    产出四个文件到 -OutDir：
        ca.crt      自建 CA 证书   -> 内置进客户端
        ca.key      CA 私钥        -> 离线保存后从服务器删除
        server.crt  服务器证书     -> 部署到服务器
        server.key  服务器私钥     -> 部署到服务器

    CA 已存在时默认复用（换叶子证书不影响已发布的客户端）。
    若现有 server.crt 的 SAN 不包含本次的 -Ip，会自动重签叶子证书。

    为什么自建 CA 而不是买证书：客户端是我们自己的桌面程序，只信任这一张 CA；
    大陆节点未备案域名指到 80/443 会被阻断，买域名纯属给自己加活。

.PARAMETER Ip
    服务器公网 IP，写进证书 SAN。必填。

.PARAMETER Dns
    可选的额外 DNS 名（有域名且已备案时用）。

.PARAMETER OutDir
    输出目录，默认 .\tls

.PARAMETER LeafDays
    叶子证书有效期，默认 397（Apple 生态的硬上限）

.PARAMETER CaDays
    CA 有效期，默认 3650

.PARAMETER Force
    重建 CA（会让所有已内置旧 ca.crt 的客户端失效，慎用）

.PARAMETER RemoveCaKey
    签完后删除 ca.key（确认已离线保存时使用）

.EXAMPLE
    .\make-certs.ps1 -Ip 223.4.210.31

.EXAMPLE
    .\make-certs.ps1 -Ip 223.4.210.31 -OutDir C:\AssistantServer\tls
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true, Position = 0)]
    [string] $Ip,

    [string[]] $Dns = @(),

    [string] $OutDir = '.\tls',

    [ValidateRange(1, 397)]
    [int] $LeafDays = 397,

    [ValidateRange(1, 7300)]
    [int] $CaDays = 3650,

    [string] $OpenSSL = '',

    [switch] $Force,

    [switch] $RemoveCaKey
)

$ErrorActionPreference = 'Stop'

function Write-Step([string] $Text) {
    Write-Host ''
    Write-Host "==> $Text" -ForegroundColor Cyan
}

function Fail([string] $Text) {
    Write-Host "    [FAIL] $Text" -ForegroundColor Red
    exit 1
}

# ---------------------------------------------------------------- 前置检查
Write-Step '前置检查'

$parsed = $null
if (-not [System.Net.IPAddress]::TryParse($Ip, [ref]$parsed)) {
    Fail "-Ip '$Ip' 不是合法的 IP 字面量"
}
Write-Host "    IP: $Ip  (family=$($parsed.AddressFamily))"

function Find-OpenSSL {
    param([string] $Hint)

    if ($Hint) {
        if (Test-Path $Hint) { return (Resolve-Path $Hint).Path }
        throw "-OpenSSL 指定的路径不存在: $Hint"
    }

    $cmd = Get-Command openssl -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }

    $candidates = @(
        'C:\Program Files\Git\usr\bin\openssl.exe',
        'C:\Program Files\Git\mingw64\bin\openssl.exe',
        'C:\Program Files\OpenSSL-Win64\bin\openssl.exe',
        'C:\Program Files (x86)\OpenSSL-Win64\bin\openssl.exe',
        'C:\Program Files (x86)\OpenSSL-Win32\bin\openssl.exe'
    )
    foreach ($c in $candidates) {
        if (Test-Path $c) { return $c }
    }
    return ''
}

$script:OpenSSLExe = Find-OpenSSL -Hint $OpenSSL
if (-not $script:OpenSSLExe) {
    Fail @'
找不到 openssl。任选一种：
  - 安装 Git for Windows（自带 openssl，路径 C:\Program Files\Git\usr\bin\openssl.exe）
  - winget install ShiningLight.OpenSSL.Light
  - 用 -OpenSSL 参数指定 exe 路径
'@
}

# Git for Windows 的 openssl 会把 /CN=xxx 这类参数误当成 Unix 路径改写。
# 关掉 MSYS 的参数转换，Windows 路径与 -subj 才能原样送达。
$env:MSYS2_ARG_CONV_EXCL = '*'

$version = (& $script:OpenSSLExe version 2>&1) -join ' '
Write-Host "    openssl: $script:OpenSSLExe"
Write-Host "    $version"

# ---------------------------------------------------------------- 目录
Write-Step "输出目录 $OutDir"
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null
$OutDir = (Resolve-Path $OutDir).Path
Write-Host "    $OutDir"

$caCrt  = Join-Path $OutDir 'ca.crt'
$caKey  = Join-Path $OutDir 'ca.key'
$srvCrt = Join-Path $OutDir 'server.crt'
$srvKey = Join-Path $OutDir 'server.key'

# ---------------------------------------------------------------- 调用封装
function Invoke-OpenSSL {
    param(
        [Parameter(Mandatory)][string[]] $Arguments,
        [switch] $AllowFailure
    )
    # openssl writes progress dots and diagnostics to stderr. Under
    # $ErrorActionPreference = 'Stop' those surface as terminating errors, so
    # relax it for the duration of the call and judge only the exit code.
    $savedEap = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $output = & $script:OpenSSLExe @Arguments 2>&1
        $code = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $savedEap
    }
    if ($code -ne 0 -and -not $AllowFailure) {
        throw "openssl $($Arguments[0]) 失败 (exit $code):`n$($output -join "`n")"
    }
    return [pscustomobject]@{
        Code   = $code
        Output = ($output -join "`n")
    }
}

function Get-CertSan([string] $CertPath) {
    $r = Invoke-OpenSSL -Arguments @('x509', '-in', $CertPath, '-noout', '-ext', 'subjectAltName') -AllowFailure
    if ($r.Code -ne 0) { return '' }
    return $r.Output
}

function Get-Fingerprint([string] $CertPath) {
    $r = Invoke-OpenSSL -Arguments @('x509', '-in', $CertPath, '-noout', '-fingerprint', '-sha256')
    $line = ($r.Output -split "`n" | Where-Object { $_ -match 'Fingerprint' } | Select-Object -First 1)
    if (-not $line) { return '' }
    return ($line -replace '^.*?=', '').Trim()
}

# ---------------------------------------------------------------- CA
Write-Step 'CA 证书'

$caExists = (Test-Path $caCrt) -and (Test-Path $caKey)
$caCrtOnly = (Test-Path $caCrt) -and -not (Test-Path $caKey)

if ($Force -and (Test-Path $caCrt)) {
    Write-Host '    -Force：重建 CA。所有已内置旧 ca.crt 的客户端将无法连接。' -ForegroundColor Yellow
    Remove-Item $caCrt, $caKey -Force -ErrorAction SilentlyContinue
    $caExists = $false
    $caCrtOnly = $false
}

if ($caCrtOnly) {
    Fail @"
$caCrt 存在，但 $caKey 不在了。
签新叶子证书必须用 CA 私钥。请把离线保存的 ca.key 拷回来，或者用 -Force 重建 CA
（重建会让所有已发布客户端失效）。
"@
}

if ($caExists) {
    Write-Host '    复用现有 CA（换叶子证书不需要动它）' -ForegroundColor Green
} else {
    Write-Host '    生成新 CA ...'
    Invoke-OpenSSL -Arguments @(
        'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-sha256',
        '-days', "$CaDays",
        '-keyout', $caKey,
        '-out', $caCrt,
        '-subj', '/CN=Assistant Account CA/O=Assistant',
        '-addext', 'basicConstraints=critical,CA:TRUE',
        '-addext', 'keyUsage=critical,keyCertSign,cRLSign',
        '-addext', 'subjectKeyIdentifier=hash'
    ) | Out-Null
    Write-Host '    [OK] CA 已生成' -ForegroundColor Green
}

# ---------------------------------------------------------------- 叶子证书
Write-Step '服务器证书'

$needLeaf = $true
if ((Test-Path $srvCrt) -and (Test-Path $srvKey) -and -not $Force) {
    $san = Get-CertSan $srvCrt
    $wanted = "IP Address:$Ip"
    if ($san -match [regex]::Escape($wanted)) {
        Write-Host "    现有证书已包含 $wanted，跳过重签" -ForegroundColor Green
        $needLeaf = $false
    } else {
        Write-Host "    现有证书的 SAN 不含 $wanted，重签叶子证书" -ForegroundColor Yellow
    }
}

if ($needLeaf) {
    $extCnf = Join-Path $OutDir '_san.cnf'
    $lines = @(
        'basicConstraints = critical,CA:FALSE',
        'keyUsage = critical,digitalSignature,keyEncipherment',
        'extendedKeyUsage = serverAuth',
        'subjectAltName = @alt_names',
        '',
        '[alt_names]'
    )
    $i = 1
    foreach ($d in $Dns) {
        if ($d -notmatch '^[A-Za-z0-9.*-]+$') { Fail "-Dns '$d' 含非法字符" }
        $lines += "DNS.$i = $d"
        $i++
    }
    $lines += "IP.1 = $Ip"

    [System.IO.File]::WriteAllText($extCnf, ($lines -join "`r`n") + "`r`n", [System.Text.Encoding]::ASCII)

    try {
        Write-Host '    生成服务器私钥与 CSR ...'
        Invoke-OpenSSL -Arguments @(
            'req', '-new', '-newkey', 'rsa:2048', '-nodes', '-sha256',
            '-keyout', $srvKey,
            '-out', (Join-Path $OutDir '_server.csr'),
            '-subj', "/CN=$Ip"
        ) | Out-Null

        Write-Host '    用 CA 签发 ...'
        Invoke-OpenSSL -Arguments @(
            'x509', '-req',
            '-in', (Join-Path $OutDir '_server.csr'),
            '-CA', $caCrt,
            '-CAkey', $caKey,
            '-CAcreateserial',
            '-out', $srvCrt,
            '-days', "$LeafDays",
            '-sha256',
            '-extfile', $extCnf
        ) | Out-Null
        Write-Host '    [OK] 已签发' -ForegroundColor Green
    } finally {
        Remove-Item (Join-Path $OutDir '_server.csr') -Force -ErrorAction SilentlyContinue
        Remove-Item $extCnf -Force -ErrorAction SilentlyContinue
        Remove-Item (Join-Path $OutDir 'ca.srl') -Force -ErrorAction SilentlyContinue
    }
}

# ---------------------------------------------------------------- 校验
Write-Step '校验'

$verify = Invoke-OpenSSL -Arguments @('verify', '-CAfile', $caCrt, $srvCrt) -AllowFailure
if ($verify.Code -ne 0 -or $verify.Output -notmatch 'OK') {
    Fail "证书链校验失败：`n$($verify.Output)"
}
Write-Host "    [OK] 链校验：$($verify.Output.Trim())" -ForegroundColor Green

$sanOut = Get-CertSan $srvCrt
if ($sanOut -notmatch [regex]::Escape("IP Address:$Ip")) {
    Fail "SAN 里没有 IP Address:$Ip`n$sanOut"
}
Write-Host "    [OK] SAN 包含 IP Address:$Ip" -ForegroundColor Green

# 私钥与证书必须配对，否则部署后握手直接失败。
$certMod = ((Invoke-OpenSSL -Arguments @('x509', '-in', $srvCrt, '-noout', '-modulus')).Output -replace '^.*=', '').Trim()
$keyMod  = ((Invoke-OpenSSL -Arguments @('rsa', '-in', $srvKey, '-noout', '-modulus')).Output -replace '^.*=', '').Trim()
if ($certMod -ne $keyMod) {
    Fail 'server.crt 与 server.key 不匹配'
}
Write-Host '    [OK] 私钥与证书匹配' -ForegroundColor Green

$endDate = ((Invoke-OpenSSL -Arguments @('x509', '-in', $srvCrt, '-noout', '-enddate')).Output -replace '^.*=', '').Trim()
Write-Host "    有效期至: $endDate"

# ---------------------------------------------------------------- 摘要
Write-Step '结果'

$srvFp = Get-Fingerprint $srvCrt
$caFp  = Get-Fingerprint $caCrt

Write-Host ''
Write-Host ('{0,-14} {1}' -f 'ca.crt',     $caCrt)
Write-Host ('{0,-14} {1}' -f 'ca.key',     $caKey)
Write-Host ('{0,-14} {1}' -f 'server.crt', $srvCrt)
Write-Host ('{0,-14} {1}' -f 'server.key', $srvKey)
Write-Host ''
Write-Host "CA 指纹 (SHA-256):     $caFp"
Write-Host "服务器指纹 (SHA-256):  $srvFp"
Write-Host ''

Write-Host '接下来：' -ForegroundColor Cyan
Write-Host '  1. ca.crt 内置进客户端（换叶子证书不需要重新发版）'
Write-Host '  2. 服务器上启动服务：'
Write-Host "       assistant-account.exe -tls-cert $srvCrt -tls-key $srvKey -db account.db" -ForegroundColor DarkGray
Write-Host '  3. 从客户端验证：'
Write-Host "       curl.exe --cacert ca.crt https://$Ip`:8443/healthz" -ForegroundColor DarkGray

Write-Host ''
if ($RemoveCaKey) {
    if (Test-Path $caKey) {
        Remove-Item $caKey -Force
        Write-Host '已删除 ca.key。确认你已离线保存——没有它就签不了新证书。' -ForegroundColor Yellow
    }
} else {
    Write-Host '⚠  ca.key 是 CA 私钥：拷回本地离线保存后，从服务器上删除它。' -ForegroundColor Yellow
    Write-Host '   它泄露 = 任何人都能签发被你的客户端信任的证书。' -ForegroundColor Yellow
    Write-Host '   确认保存好后重跑本脚本并加 -RemoveCaKey，或手动删除。' -ForegroundColor Yellow
}

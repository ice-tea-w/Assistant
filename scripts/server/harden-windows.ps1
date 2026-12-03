#requires -RunAsAdministrator
<#
.SYNOPSIS
    Assistant 账号服务 · Windows Server 2022 初始化与加固（幂等、可 -WhatIf 预演）

.DESCRIPTION
    在刚开通的 ECS 上做的"第一件事"。默认只做**不会把自己锁在门外**的操作：
      1. 建数据目录与 ACL
      2. 开放 API 端口（默认 8443）
      3. 关闭 SMBv1 / NetBIOS over TCP/IP
      4. 开启 Defender 实时保护并更新特征库
      5. 配置 4 GiB 页面文件（2 GiB 内存跑 Windows + 服务必需）
      6. 打开登录审计

    RDP 源 IP 收紧**默认不做**——做错了会立刻断线且只能去控制台 VNC 救。
    确认自己宽带的固定出口 IP 后，再单独执行：
        .\harden-windows.ps1 -AllowRdpFromIp 1.2.3.4

.PARAMETER DataRoot
    服务数据根目录，默认 C:\AssistantServer

.PARAMETER ApiPort
    账号 API 监听端口，默认 8443（避开 443 的扫描噪音与备案敏感）

.PARAMETER AllowRdpFromIp
    只允许这些源 IP 连 3389，逗号分隔。不传 = 不动 RDP 规则。

.PARAMETER SkipPageFile
    跳过页面文件配置（已有足够大的页面文件时）

.EXAMPLE
    .\harden-windows.ps1 -WhatIf
    # 先预演，看清楚要改什么

.EXAMPLE
    .\harden-windows.ps1 -AllowRdpFromIp 203.0.113.7,198.51.100.0/24
#>
[CmdletBinding(SupportsShouldProcess = $true, ConfirmImpact = 'Medium')]
param(
    [string] $DataRoot       = 'C:\AssistantServer',
    [int]    $ApiPort        = 8443,
    [string] $AllowRdpFromIp = '',
    [switch] $SkipPageFile
)

$ErrorActionPreference = 'Stop'
$script:Failures = @()

function Write-Step([string] $Text) {
    Write-Host ''
    Write-Host "==> $Text" -ForegroundColor Cyan
}

function Invoke-Op {
    param(
        [Parameter(Mandatory)][string] $Target,
        [Parameter(Mandatory)][string] $Action,
        [Parameter(Mandatory)][scriptblock] $Body
    )
    if (-not $script:PSCmdlet.ShouldProcess($Target, $Action)) { return }
    try {
        & $Body
        Write-Host "    [OK] $Action" -ForegroundColor Green
    } catch {
        Write-Host "    [FAIL] $Action : $($_.Exception.Message)" -ForegroundColor Red
        $script:Failures += "$Action -> $($_.Exception.Message)"
    }
}

# ---------------------------------------------------------------- 前置检查
Write-Step '前置检查'

$principal = [Security.Principal.WindowsPrincipal]::new(
    [Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw '必须以管理员身份运行（右键 PowerShell -> 以管理员身份运行）'
}

$os = Get-CimInstance Win32_OperatingSystem
Write-Host "    $($os.Caption)  build $($os.BuildNumber)"
Write-Host "    物理内存 $([math]::Round($os.TotalVisibleMemorySize / 1MB, 1)) GiB"

$freeGb = [math]::Round((Get-PSDrive C).Free / 1GB, 1)
Write-Host "    C: 剩余 $freeGb GiB"
if ($freeGb -lt 8) {
    Write-Warning 'C: 剩余空间不足 8 GiB，备份与日志会很快占满。'
}

if (Get-NetFirewallProfile -Profile Domain,Public,Private |
        Where-Object { $_.Enabled -eq 'False' }) {
    Write-Warning '存在已关闭的防火墙配置文件，脚本会重新启用。'
}

# ---------------------------------------------------------------- 1. 数据目录
Write-Step "1. 数据目录 $DataRoot"

foreach ($sub in @('', 'tls', 'logs', 'backups')) {
    $path = if ($sub) { Join-Path $DataRoot $sub } else { $DataRoot }
    Invoke-Op -Target $path -Action '创建目录' -Body {
        New-Item -ItemType Directory -Path $path -Force | Out-Null
    }
}

Invoke-Op -Target $DataRoot -Action '收紧 ACL（去掉 Users 组写权限）' -Body {
    # 默认继承会给 BUILTIN\Users 写权限；服务目录只需要 Administrators + SYSTEM
    icacls.exe "$DataRoot" /inheritance:r /grant:r 'BUILTIN\Administrators:(OI)(CI)F' /grant:r 'NT AUTHORITY\SYSTEM:(OI)(CI)F' | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "icacls 退出码 $LASTEXITCODE" }
}

# ---------------------------------------------------------------- 2. 防火墙
Write-Step "2. 防火墙（API 端口 $ApiPort）"

Invoke-Op -Target 'Domain/Private/Public' -Action '启用全部防火墙配置文件' -Body {
    Set-NetFirewallProfile -Profile Domain,Private,Public -Enabled $true
}

Invoke-Op -Target "TCP $ApiPort 入站" -Action '新建 API 放行规则' -Body {
    $existing = Get-NetFirewallRule -DisplayName 'AssistantAccount-API' -ErrorAction SilentlyContinue
    if (-not $existing) {
        New-NetFirewallRule -DisplayName 'AssistantAccount-API' `
            -Direction Inbound -Protocol TCP -LocalPort $ApiPort `
            -Action Allow -Profile Any -Description 'Assistant 账号服务 HTTPS API' | Out-Null
    } else {
        Set-NetFirewallRule -DisplayName 'AssistantAccount-API' -Enabled $true -Action Allow | Out-Null
    }
}

if ($AllowRdpFromIp) {
    Write-Step '2b. 收紧 RDP 源地址'
    $ips = $AllowRdpFromIp.Split(',') | ForEach-Object { $_.Trim() } | Where-Object { $_ }

    Invoke-Op -Target 'RDP 入站' -Action "只允许 $($ips -join ', ') 访问 3389" -Body {
        $existing = Get-NetFirewallRule -DisplayName 'AssistantAccount-RDP-Restricted' -ErrorAction SilentlyContinue
        if ($existing) { Remove-NetFirewallRule -DisplayName 'AssistantAccount-RDP-Restricted' }
        New-NetFirewallRule -DisplayName 'AssistantAccount-RDP-Restricted' `
            -Direction Inbound -Protocol TCP -LocalPort 3389 `
            -RemoteAddress $ips -Action Allow -Profile Any | Out-Null

        # 关掉内置的"任意来源都能连 3389"规则，否则上面那条形同虚设
        Get-NetFirewallRule -Direction Inbound -Enabled $true -ErrorAction SilentlyContinue |
            Where-Object { $_.DisplayName -like '*Remote Desktop*' } |
            ForEach-Object { Disable-NetFirewallRule -Name $_.Name }
    }
} else {
    Write-Host '    [跳过] RDP 规则未改动。' -ForegroundColor Yellow
    Write-Host '           3389 对全网开放 = 每天几千次爆破尝试，建议尽快收紧。' -ForegroundColor Yellow
    Write-Host '           先在控制台确认自己的固定出口 IP，再重跑本脚本并加 -AllowRdpFromIp。' -ForegroundColor Yellow
}

# ---------------------------------------------------------------- 3. 关掉没用的服务
Write-Step '3. 关闭 SMBv1 / NetBIOS over TCP/IP'

Invoke-Op -Target 'SMBv1' -Action '禁用 SMB 服务端 v1' -Body {
    Set-SmbServerConfiguration -EnableSMB1Protocol $false -Force
}

Invoke-Op -Target 'NetBIOS' -Action '所有接口关闭 NetBIOS over TCP/IP' -Body {
    $nics = Get-CimInstance Win32_NetworkAdapterConfiguration -Filter 'IPEnabled = True'
    foreach ($nic in $nics) {
        Set-CimInstance -InputObject $nic -Property @{ TcpipNetbiosOptions = 2 } | Out-Null
    }
}

# ---------------------------------------------------------------- 4. Defender
Write-Step '4. Windows Defender'

Invoke-Op -Target 'Defender' -Action '开启实时保护' -Body {
    Set-MpPreference -DisableRealtimeMonitoring $false
    Set-MpPreference -DisableBehaviorMonitoring $false
    Set-MpPreference -DisableIOAVProtection $false
}

Invoke-Op -Target 'Defender 特征库' -Action '更新特征库' -Body {
    Update-MpSignature -UpdateSource MicrosoftUpdateServer -ErrorAction Stop
}

# ---------------------------------------------------------------- 5. 页面文件
if (-not $SkipPageFile) {
    Write-Step '5. 页面文件（4 GiB 初始 / 8 GiB 最大）'

    Invoke-Op -Target 'C:\pagefile.sys' -Action '配置固定大小页面文件' -Body {
        $cs = Get-CimInstance Win32_ComputerSystem
        if ($cs.AutomaticManagedPagefile) {
            Set-CimInstance -InputObject $cs -Property @{ AutomaticManagedPagefile = $false } | Out-Null
        }
        $pf = Get-CimInstance Win32_PageFileSetting -ErrorAction SilentlyContinue |
              Where-Object { $_.Name -eq 'C:\pagefile.sys' }
        if ($pf) {
            Set-CimInstance -InputObject $pf -Property @{ InitialSize = 4096; MaximumSize = 8192 } | Out-Null
        } else {
            New-CimInstance -ClassName Win32_PageFileSetting `
                -Property @{ Name = 'C:\pagefile.sys'; InitialSize = 4096; MaximumSize = 8192 } | Out-Null
        }
    }
}

# ---------------------------------------------------------------- 6. 审计
Write-Step '6. 登录审计'

Invoke-Op -Target 'auditpol Logon' -Action '记录登录成功/失败' -Body {
    # 用 GUID 而不是 "Logon"：子类别名称随系统语言变化，GUID 不变
    $logonGuid = '{0CCE9215-69AE-11D9-BED3-505054503030}'
    auditpol.exe /set /subcategory:$logonGuid /success:enable /failure:enable | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "auditpol 退出码 $LASTEXITCODE" }
}

# ---------------------------------------------------------------- 汇总
Write-Host ''
Write-Host '================================================================' -ForegroundColor Cyan
if ($script:Failures.Count -eq 0) {
    Write-Host ' 全部步骤完成。' -ForegroundColor Green
} else {
    Write-Host " 有 $($script:Failures.Count) 项失败，需要人工处理：" -ForegroundColor Yellow
    $script:Failures | ForEach-Object { Write-Host "   - $_" -ForegroundColor Yellow }
}

Write-Host ''
Write-Host ' 下一步（这些脚本不替你做）：' -ForegroundColor Cyan
Write-Host '   1. 阿里云控制台「安全组」：入站只放 3389(限源) + ' -NoNewline
Write-Host "$ApiPort" -NoNewline -ForegroundColor White
Write-Host '，其余全部拒绝'
Write-Host '   2. 设置自动快照策略（每周）'
Write-Host '   3. 复制 assistant-account.exe 到 ' -NoNewline
Write-Host $DataRoot -NoNewline -ForegroundColor White
Write-Host '，然后按 scripts\server\README.md 注册服务'
Write-Host '================================================================'

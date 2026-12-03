# Source this before running any `go` command for the account service:
#
#   Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass -Force
#   . .\scripts\server\go-env.ps1
#
# Why this exists: the Go toolchain and its caches live under <repo>\tools\
# (git-ignored) because this machine's default GOPATH (%USERPROFILE%\go) is
# not writable from the dev sandbox. If you have Go installed system-wide,
# you don't need this file at all.

$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$env:PATH       = "$repo\tools\go\bin;" + $env:PATH
$env:GOROOT     = "$repo\tools\go"
$env:GOPATH     = "$repo\tools\gopath"
$env:GOMODCACHE = "$repo\tools\gomodcache"
$env:GOCACHE    = "$repo\tools\gocache"
$env:GOTMPDIR   = "$repo\tools\gotmp"

$env:GOFLAGS     = '-mod=mod'
$env:GOPROXY     = 'https://goproxy.cn,direct'
$env:GOSUMDB     = 'sum.golang.google.cn'
$env:CGO_ENABLED = '0'   # modernc.org/sqlite is pure Go; no gcc needed

foreach ($d in @($env:GOPATH, $env:GOMODCACHE, $env:GOCACHE, $env:GOTMPDIR)) {
    if (-not (Test-Path $d)) { New-Item -ItemType Directory -Path $d -Force | Out-Null }
}

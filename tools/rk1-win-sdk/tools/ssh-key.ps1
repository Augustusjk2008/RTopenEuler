# One-time set-up of password-free log-in to the RK1 board (needed by deploy.cmd).
#   ssh-key.cmd [-Board 192.168.137.100] [-User root] [-Port 22] [-ResetHostKey]
# -ResetHostKey: after the board has been re-flashed it has a new host key and ssh refuses to
# connect ("REMOTE HOST IDENTIFICATION HAS CHANGED"); this forgets the old key first.
# Creates an SSH key for this Windows user if there is none, then adds its public half to the
# board's ~/.ssh/authorized_keys. You type the board's password once. The board's debug port
# (192.168.137.100) accepts passwords; its other network ports accept keys only.
param(
    [string]$Board = '',
    [string]$User = 'root',
    [int]$Port = 0,
    [switch]$ResetHostKey
)
$ErrorActionPreference = 'Stop'
. ([IO.Path]::Combine($PSScriptRoot, 'common.ps1'))

$Board = Get-Rk1Board $Board
$target = "$User@$Board"
$opts = Get-Rk1SshOptions -Port $Port
if ($ResetHostKey) {
    $known = $Board
    if ($Port -gt 0 -and $Port -ne 22) { $known = "[$Board]:$Port" }
    Write-Host "忘记 $known 原来的主机指纹 ..."
    [void](Invoke-Rk1Native 'ssh-keygen' @('-R', $known))
}
$saved = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
try {
    & ssh @opts -o BatchMode=yes $target true 2>$null
    $already = ($LASTEXITCODE -eq 0)
} finally { $ErrorActionPreference = $saved }
if ($already) {
    Write-Host "已经可以免密登录 $target，无需再设置。" -ForegroundColor Green
    exit 0
}

$sshDir = Join-Path $HOME '.ssh'
$key = Join-Path $sshDir 'id_ed25519'
if (-not (Test-Path -LiteralPath "$key.pub")) {
    New-Item -ItemType Directory -Force -Path $sshDir | Out-Null
    Write-Host '为本机当前用户生成 SSH 密钥。提示输入口令（passphrase）时直接按两次回车即可。'
    & ssh-keygen -t ed25519 -f $key
    if ($LASTEXITCODE -ne 0) { Write-Host '[失败] 没有生成密钥。' -ForegroundColor Red; exit 1 }
}

Write-Host "把公钥加到板子 $target 上。下面提示输入密码时，输入板子的 root 密码（只需这一次）："
$publicKey = [IO.File]::ReadAllText("$key.pub").Trim()
$saved = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
try {
    # PowerShell sends the key with a Windows line ending; tr removes the carriage return.
    # (No double quotes in this argument: Windows PowerShell 5.1 would pass them through unescaped.)
    $publicKey | & ssh @opts $target 'umask 077; mkdir -p ~/.ssh; tr -d ''\r'' >> ~/.ssh/authorized_keys'
    $code = $LASTEXITCODE
    if ($code -eq 0) {
        & ssh @opts -o BatchMode=yes $target true
        $code = $LASTEXITCODE
    }
} finally { $ErrorActionPreference = $saved }
if ($code -ne 0) {
    Write-Host '[失败] 设置没有成功。请确认板子地址、网络和密码；板子重新烧写过时先运行 ssh-keygen -R 加板子地址。' -ForegroundColor Red
    exit 1
}
Write-Host "设置完成：以后可以免密登录 $target，deploy.cmd 可以直接使用。" -ForegroundColor Green
exit 0

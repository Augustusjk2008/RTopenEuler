# Shows the health report of the RK1 board: runs rk1-healthctl there over ssh.
#   rk1-healthctl.cmd [-RemoteHost 192.168.137.100] [-RemoteUser root] [-Json]
# Exit code: 0 healthy, 1 warnings only, 2 errors, 3 the service does not answer, 127 no health service on the board,
# 255 no connection. RK1_SSH_OPTIONS adds options for ssh, separated by spaces, as in the project template.
[CmdletBinding(PositionalBinding = $false)]
param(
    [string]$RemoteHost = '192.168.137.100',
    [string]$RemoteUser = 'root',
    [switch]$Json
)
if (-not (Get-Command 'ssh' -ErrorAction SilentlyContinue)) {
    Write-Host '[错误] 找不到 ssh。请在 Windows 的“可选功能”中安装 OpenSSH 客户端。' -ForegroundColor Red
    exit 255
}
$options = @('-o', 'StrictHostKeyChecking=accept-new', '-o', 'ConnectTimeout=10')
foreach ($option in ("$env:RK1_SSH_OPTIONS" -split '\s+')) { if ($option) { $options += $option } }
$command = 'rk1-healthctl status'
if ($Json) { $command += ' --json' }

# The board sends UTF-8; names of applications may be Chinese. Fails without a console, where it does not matter.
$before = $null
try { $before = [Console]::OutputEncoding; [Console]::OutputEncoding = [Text.Encoding]::UTF8 } catch { }
$code = 255
try {
    & ssh @options "$RemoteUser@$RemoteHost" $command
    $code = $LASTEXITCODE
} finally {
    if ($before) { try { [Console]::OutputEncoding = $before } catch { } }
}
if ($code -eq 127) { Write-Host '[错误] 板子上没有健康服务（找不到 rk1-healthctl）。' -ForegroundColor Red }
exit $code

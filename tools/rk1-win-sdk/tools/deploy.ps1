# Copy files to the RK1 board and make them executable; optionally run the first one.
#   deploy.cmd [-Board 192.168.137.100] [-User root] [-Dest /data/app] [-Port 22] [-SyncTime] [-Run] <file> [<file> ...]
# Uses the OpenSSH client built into Windows 10/11 (sftp, ssh). The board image has no scp or tar,
# so files go over SFTP. Each file is uploaded under a temporary name and then renamed, so a program
# that is still running on the board can be replaced. Log-in uses an SSH key: run ssh-key.cmd once.
# -SyncTime sets the board clock to this PC's time first (useful for time stamps in logs).
# PositionalBinding off: only the file list takes unnamed arguments (otherwise a file name given
# after the named options would be taken as -User).
[CmdletBinding(PositionalBinding = $false)]
param(
    [string]$Board = '',
    [string]$User = 'root',
    [string]$Dest = '/data/app',
    [int]$Port = 0,
    [switch]$SyncTime,
    [switch]$Run,
    [Parameter(Mandatory = $true, Position = 0, ValueFromRemainingArguments = $true)]
    [string[]]$Files
)
$ErrorActionPreference = 'Stop'
. ([IO.Path]::Combine($PSScriptRoot, 'common.ps1'))

$Board = Get-Rk1Board $Board
$target = "$User@$Board"
$opts = Get-Rk1SshOptions -Port $Port
if ($Dest -notmatch '^/[A-Za-z0-9._/-]+$') {
    Write-Host "[错误] 板上目录 $Dest 只能包含英文字母、数字和 . _ - /，并以 / 开头。" -ForegroundColor Red
    exit 2
}
$Dest = $Dest.TrimEnd('/')
$names = New-Object System.Collections.Generic.List[string]
foreach ($f in $Files) {
    if (-not (Test-Path -LiteralPath $f -PathType Leaf)) {
        Write-Host "[错误] 找不到文件：$f" -ForegroundColor Red
        exit 2
    }
    $name = Split-Path -Leaf $f
    if (-not (Test-Rk1RemoteName $name)) {
        Write-Host "[错误] 文件名 $name 只能包含英文字母、数字和 . _ + -。" -ForegroundColor Red
        exit 2
    }
    $names.Add($name)
}

if ($SyncTime -and (Set-Rk1BoardTime $target $opts) -ne 0) { Write-Rk1ConnectionHelp $Board; exit 1 }
Write-Host "上传到 ${target}:$Dest ..."
if ((Send-Rk1Files $target $opts $Files $Dest) -ne 0) { Write-Rk1ConnectionHelp $Board; exit 1 }
Write-Host "已上传：$($names -join ', ')" -ForegroundColor Green

if ($Run) {
    $first = $names[0]
    Write-Host "在板子上运行 $Dest/$first ..."
    $code = Invoke-Rk1Remote $target $opts "cd $Dest && ./$first"
    Write-Host "（程序退出码 $code）"
    exit $code
}
exit 0

# Prepare remote debugging on the RK1 board: upload the program, make sure gdbserver is on the
# board, and start "gdbserver --once :<GdbPort> <program>". Then connect a debugger: F5 in VS Code
# (see .vscode/launch.json in the examples), or aarch64-none-linux-gnu-gdb with "target remote".
#   debug.cmd [-Board 192.168.137.100] [-User root] [-Dest /data/app] [-Port 22] [-GdbPort 2345]
#             [-SyncTime] [-Foreground] <program> [<argument> ...]
# Without -Foreground, gdbserver keeps running on the board after this script ends and the
# program's output goes to /tmp/rk1-gdbserver.log there. With -Foreground the script stays
# attached and shows the program's output until the debug session ends (VS Code uses this).
# board\gdbserver in this package is GNU gdbserver 12.1 built against the board's own libraries.
# Do not use the one shipped with the Arm GNU Toolchain (needs GLIBCXX_3.4.29, the board has 3.4.28)
# or openEuler SP3's gdbserver 11.1 (aborts on this kernel when a debugger connects: "Unknown
# register tag_ctl requested").
[CmdletBinding(PositionalBinding = $false)]
param(
    [string]$Board = '',
    [string]$User = 'root',
    [string]$Dest = '/data/app',
    [int]$Port = 0,
    [int]$GdbPort = 2345,
    [switch]$SyncTime,
    [switch]$Foreground,
    [Parameter(Mandatory = $true, Position = 0)]
    [string]$Program,
    [Parameter(Position = 1, ValueFromRemainingArguments = $true)]
    [string[]]$ProgramArgs = @()
)
$ErrorActionPreference = 'Stop'
. ([IO.Path]::Combine($PSScriptRoot, 'common.ps1'))

Write-Host '[rk1-debug] starting'
$Board = Get-Rk1Board $Board
$target = "$User@$Board"
$opts = Get-Rk1SshOptions -Port $Port
if ($Dest -notmatch '^/[A-Za-z0-9._/-]+$') {
    Write-Host "[错误] 板上目录 $Dest 只能包含英文字母、数字和 . _ - /，并以 / 开头。" -ForegroundColor Red
    exit 2
}
$Dest = $Dest.TrimEnd('/')
if ($GdbPort -lt 1 -or $GdbPort -gt 65535) { Write-Host "[错误] 调试端口 $GdbPort 不对。" -ForegroundColor Red; exit 2 }
if (-not (Test-Path -LiteralPath $Program -PathType Leaf)) {
    Write-Host "[错误] 找不到程序：$Program（先编译 Debug 版本）" -ForegroundColor Red
    exit 2
}
$name = Split-Path -Leaf $Program
if (-not (Test-Rk1RemoteName $name)) {
    Write-Host "[错误] 程序名 $name 只能包含英文字母、数字和 . _ + -。" -ForegroundColor Red
    exit 2
}
foreach ($a in $ProgramArgs) {
    if ($a -notmatch '^[A-Za-z0-9._,:=/+-]*$') {
        Write-Host "[错误] 程序参数 $a 只能包含英文字母、数字和 . _ , : = / + -。" -ForegroundColor Red
        exit 2
    }
}

$localServer = [IO.Path]::Combine($Rk1Sdk, 'board', 'gdbserver')
$remoteTools = '/data/rk1-tools'
$remoteServer = "$remoteTools/gdbserver"
$pidFile = '/tmp/rk1-gdbserver.pid'
$log = '/tmp/rk1-gdbserver.log'

if ($SyncTime -and (Set-Rk1BoardTime $target $opts) -ne 0) { Write-Rk1ConnectionHelp $Board; exit 1 }

# gdbserver: upload only when the board does not have this exact file yet.
$sha = (Get-FileHash -Algorithm SHA256 -LiteralPath $localServer).Hash.ToLower()
$remote = Get-Rk1RemoteOutput $target $opts "sha256sum $remoteServer 2>/dev/null | cut -c1-64"
if ($remote.Code -eq 255) { Write-Rk1ConnectionHelp $Board; exit 1 }
if ($remote.Output -ne $sha) {
    Write-Host "把 gdbserver 传到板子的 $remoteTools ..."
    if ((Send-Rk1Files $target $opts @($localServer) $remoteTools) -ne 0) { Write-Rk1ConnectionHelp $Board; exit 1 }
}

Write-Host "上传 $name 到 ${target}:$Dest ..."
if ((Send-Rk1Files $target $opts @($Program) $Dest) -ne 0) { Write-Rk1ConnectionHelp $Board; exit 1 }

# Stop the gdbserver this script started last time (it frees the debug port): by the process
# number saved then, never by name, and only while that number still belongs to a gdbserver
# (the system may have given it to another program since).
$stop = "if [ -f $pidFile ]; then p=`$(cat $pidFile); " +
        "case `$(cat /proc/`$p/comm 2>/dev/null) in gdbserver) kill `$p; " +
        "for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15; do [ -d /proc/`$p ] || break; sleep 0.2; done;; esac; " +
        "rm -f $pidFile; fi"
[void](Invoke-Rk1Remote $target $opts $stop)

$argText = ($ProgramArgs -join ' ')
$serve = "cd $Dest && exec $remoteServer --once :$GdbPort ./$name $argText"
Write-Host "在板子上启动 gdbserver，调试端口 $GdbPort ..."
if ($Foreground) {
    # The program's output appears here; the session ends when the debugger disconnects.
    $code = Invoke-Rk1Native 'ssh' ($opts + @('-tt', '-o', 'BatchMode=yes', $target, "echo `$`$ > $pidFile; $serve"))
    exit $code
}
$start = "nohup sh -c 'echo `$`$ > $pidFile; $serve' > $log 2>&1 < /dev/null & " +
         "for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do " +
         "grep -q 'Listening on port' $log 2>/dev/null && break; sleep 0.2; done; cat $log"
$result = Get-Rk1RemoteOutput $target $opts $start
Write-Host $result.Output
if ($result.Output -notmatch 'Listening on port') {
    Write-Host '[失败] gdbserver 没有启动，见上面板子上的输出。' -ForegroundColor Red
    exit 1
}
Write-Host ''
Write-Host "已就绪：调试器连接 ${Board}:$GdbPort（VS Code 中按 F5，或 gdb 中 target remote ${Board}:$GdbPort）。" -ForegroundColor Green
Write-Host "程序的输出在板子的 $log。"
exit 0

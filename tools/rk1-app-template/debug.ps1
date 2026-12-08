# Build, deploy to the RK1 board and start remote debugging (or run the program).
#   debug.ps1                       build Debug, upload, start gdbserver on the board; then F5 in VS Code
#                                   (configuration "<LaunchConfigurationName>（调试服务已启动）")
#   debug.ps1 -ForegroundGdbserver  the same, but stays attached and shows the program's output until
#                                   the debug session ends (used by F5 / debug.bat)
#   debug.ps1 -Run                  build Release, upload and run it, showing its output and exit code
# Other options: -NoBuild -DryRun -ResetHostKey -ProgramArgs "a b" (arguments for the program,
#   separated by spaces) and the build/board settings
#   -RemoteHost -RemoteUser -RemoteDir -RemoteGdbPort -ProjectName -Sysroot -ToolchainBin -MakePath
#   -Jobs -LaunchConfigurationName -ConfigPath -LocalConfigPath (they override config\*.psd1).
# The first time it sets up password-free log-in (you type the board's password once).
[CmdletBinding(PositionalBinding = $false)]
param(
    [string]$RemoteHost = '',
    [string]$RemoteUser = '',
    [string]$RemoteDir = '',
    [int]$RemoteGdbPort = 0,
    [string]$ProjectName = '',
    [string]$Sysroot = '',
    [string]$ToolchainBin = '',
    [string]$MakePath = '',
    [int]$Jobs = 0,
    [string]$LaunchConfigurationName = '',
    [string]$ConfigPath = '',
    [string]$LocalConfigPath = '',
    [string]$ProgramArgs = '',
    [switch]$ForegroundGdbserver,
    [switch]$Run,
    [switch]$NoBuild,
    [switch]$DryRun,
    [switch]$ResetHostKey
)
$ErrorActionPreference = 'Stop'
# VS Code waits for this line (and for "Listening on port") before it starts the debugger.
Write-Host '[rk1-debug] starting'
. ([IO.Path]::Combine($PSScriptRoot, 'tools', 'Rk1Project.ps1'))
$root = (Resolve-Path -LiteralPath $PSScriptRoot).ProviderPath
# A plain copy of the bound parameters (the dictionary PowerShell gives is awkward to query in 5.1).
$bound = @{}
foreach ($k in $PSBoundParameters.Keys) { $bound[$k] = $PSBoundParameters[$k] }

try {
    $s = Get-Rk1Settings -ProjectRoot $root -Bound $bound
    # One string, arguments separated by spaces: works the same from cmd, PowerShell and VS Code.
    $programArguments = @($ProgramArgs.Split([char[]]@(' ', "`t"), [StringSplitOptions]::RemoveEmptyEntries))
    foreach ($a in $programArguments) {
        if ($a -notmatch '^[A-Za-z0-9._,:=/+-]+$') { throw "程序参数 $a 只能包含英文字母、数字和 . _ , : = / + -" }
    }
    $config = 'Debug'
    if ($Run) { $config = 'Release' }
    $target = "$($s.RemoteUser)@$($s.RemoteHost)"
    $remoteProgram = "$($s.RemoteDir)/$($s.Name)"
    $package = Resolve-Rk1SysrootPackage $s.Sysroot $root

    if ($DryRun) {
        Write-Host '==== DryRun：只显示将要做的事 ===='
        Write-Host "编译：     build\aarch64\app\$config\$($s.Name)（sysroot 包 $package）"
        Write-Host "板子：     $target，程序 $remoteProgram，调试端口 $($s.RemoteGdbPort)"
        Write-Host "对时：     $($s.SyncTime)"
        Write-Host "工程库：   $(@(Get-Rk1ProjectSharedLibraries $root $s.ToolchainBin).Count) 个 .so 传到 $($s.RemoteDir)/lib"
        if ($Run) { Write-Host "然后：     运行 $remoteProgram $($programArguments -join ' ')（$($programArguments.Count) 个参数）" }
        else { Write-Host "然后：     gdbserver --once :$($s.RemoteGdbPort) $remoteProgram" }
        exit 0
    }

    if ($NoBuild) {
        $exe = [IO.Path]::Combine($root, 'build', 'aarch64', 'app', $config, $s.Name)
        if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) { throw "没有找到 $exe，先编译（去掉 -NoBuild）。" }
        Write-Rk1LaunchJson $s $package
    } else {
        $exe = Invoke-Rk1Build -S $s -Config $config
    }

    $opts = Get-Rk1SshOptions
    if ($ResetHostKey) {
        Write-Host "忘记 $($s.RemoteHost) 原来的主机指纹 ..."
        [void](Invoke-Rk1Native 'ssh-keygen' @('-R', $s.RemoteHost))
    }
    if (-not (Initialize-Rk1SshLogin $target $opts $s.RemoteHost)) { exit 1 }
    if ($s.SyncTime -and (Set-Rk1BoardTime $target $opts) -ne 0) { Write-Rk1ConnectionHelp $s.RemoteHost; exit 1 }
    if ((Stop-Rk1Previous $target $opts $remoteProgram) -ne 0) { Write-Rk1ConnectionHelp $s.RemoteHost; exit 1 }

    if (-not $Run) {
        # gdbserver: upload only when the board does not have this exact file yet.
        $localServer = [IO.Path]::Combine($package, 'board', 'gdbserver')
        $sha = (Get-FileHash -Algorithm SHA256 -LiteralPath $localServer).Hash.ToLower()
        $remote = Get-Rk1RemoteOutput $target $opts "sha256sum $Rk1RemoteTools/gdbserver 2>/dev/null | cut -c1-64"
        if ($remote.Output -ne $sha) {
            Write-Host "把 gdbserver 传到板子的 $Rk1RemoteTools ..."
            if ((Send-Rk1Files $target $opts @(@{ Local = $localServer; Name = 'gdbserver' }) $Rk1RemoteTools) -ne 0) {
                Write-Rk1ConnectionHelp $s.RemoteHost; exit 1
            }
        }
    }
    $libraries = @(Get-Rk1ProjectSharedLibraries $root $s.ToolchainBin)
    if ($libraries.Count -gt 0) {
        Write-Host "上传 libs\lib 中的 $($libraries.Count) 个库到 $($s.RemoteDir)/lib ..."
        if ((Send-Rk1Files $target $opts $libraries "$($s.RemoteDir)/lib") -ne 0) { Write-Rk1ConnectionHelp $s.RemoteHost; exit 1 }
    }
    Write-Host "上传 $($s.Name) 到 ${target}:$($s.RemoteDir) ..."
    if ((Send-Rk1Files $target $opts @(@{ Local = $exe; Name = $s.Name }) $s.RemoteDir) -ne 0) { Write-Rk1ConnectionHelp $s.RemoteHost; exit 1 }

    $argText = ($programArguments -join ' ')
    if ($Run) {
        Write-Host "在板子上运行 $remoteProgram ..."
        $code = Invoke-Rk1Native 'ssh' ($opts + @('-tt', '-o', 'BatchMode=yes', $target, "cd $($s.RemoteDir) && ./$($s.Name) $argText"))
        Write-Host "（程序退出码 $code）"
        exit $code
    }

    $serve = "cd $($s.RemoteDir) && exec $Rk1RemoteTools/gdbserver --once :$($s.RemoteGdbPort) ./$($s.Name) $argText"
    Write-Host "在板子上启动 gdbserver，调试端口 $($s.RemoteGdbPort) ..."
    if ($ForegroundGdbserver) {
        # The program's output appears here; the session ends when the debugger disconnects.
        $code = Invoke-Rk1Native 'ssh' ($opts + @('-tt', '-o', 'BatchMode=yes', $target, "echo `$`$ > $Rk1PidFile; $serve"))
        exit $code
    }
    $start = "nohup sh -c 'echo `$`$ > $Rk1PidFile; $serve' > $Rk1GdbLog 2>&1 < /dev/null & " +
             "for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do " +
             "grep -q 'Listening on port' $Rk1GdbLog 2>/dev/null && break; sleep 0.2; done; cat $Rk1GdbLog"
    $result = Get-Rk1RemoteOutput $target $opts $start
    Write-Host $result.Output
    if ($result.Output -notmatch 'Listening on port') { throw 'gdbserver 没有启动，见上面板子上的输出。' }
    Write-Host ''
    Write-Host "已就绪：在 VS Code 中选调试配置“$($s.LaunchName)（调试服务已启动）”按 F5，或用 gdb 执行 target remote $($s.RemoteHost):$($s.RemoteGdbPort)。" -ForegroundColor Green
    Write-Host "程序的输出在板子的 $Rk1GdbLog。"
    exit 0
} catch {
    Write-Host "[错误] $($_.Exception.Message)" -ForegroundColor Red
    exit 1
}

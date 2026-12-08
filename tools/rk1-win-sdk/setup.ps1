# Set up the rk1-irtos-1.0 toolchain package on this PC. Run setup.cmd (or this script) once after
# unpacking, and again after moving the package. It checks the package folder and the Arm GNU
# Toolchain on PATH, writes the response files for command-line builds, and stores the package
# location in the user variable RK1_IRTOS_SDK, which the CMake presets and VS Code tasks use.
$ErrorActionPreference = 'Stop'
. ([IO.Path]::Combine($PSScriptRoot, 'tools', 'common.ps1'))

Write-Host "rk1-irtos-1.0 工具链包：$Rk1Sdk"
$problems = 0

if ($Rk1Sdk -match '\s') {
    Write-Host '[错误] 工具链包所在路径含有空格。请把整个文件夹移到不含空格的位置，例如 D:\tc\rk1-irtos-1.0，再运行 setup.cmd。' -ForegroundColor Red
    $problems++
}
if ($Rk1Sdk -match '[^\u0020-\u007E]') {
    Write-Host '[错误] 工具链包所在路径含有中文或其他非英文字符，编译器可能无法读取。请移到例如 D:\tc\rk1-irtos-1.0。' -ForegroundColor Red
    $problems++
}

$gcc = Find-Rk1Tool 'gcc'
if (-not $gcc) {
    Write-Host '[错误] 在 PATH 中找不到 aarch64-none-linux-gnu-gcc。' -ForegroundColor Red
    Write-Host '       请把 Arm GNU Toolchain 11.3.rel1 的安装目录（或其中的 bin 目录）加入 PATH，'
    Write-Host '       例如 D:\Program Files (x86)\Arm GNU Toolchain aarch64-none-linux-gnu\11.3 rel1，'
    Write-Host '       然后重新打开命令窗口再运行 setup.cmd。'
    $problems++
} else {
    $saved = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try { $version = (& $gcc -dumpfullversion 2>$null | Out-String).Trim(); $code = $LASTEXITCODE } finally { $ErrorActionPreference = $saved }
    if ($code -ne 0 -or -not $version) {
        Write-Host "[错误] 编译器无法运行：$gcc" -ForegroundColor Red
        Write-Host '       常见原因：安装不完整，或被杀毒软件拦截。请重新安装 Arm GNU Toolchain 11.3.rel1。'
        $problems++
    } else {
        Write-Host "编译器：$gcc（GCC $version）"
        if ($version -ne '11.3.1') {
            Write-Host "[注意] 本工具链包是按 Arm GNU Toolchain 11.3.rel1（GCC 11.3.1）测试的，当前是 GCC $version。" -ForegroundColor Yellow
        }
    }
}
$gdb = Find-Rk1Tool 'gdb'
if ($gdb) {
    Write-Host "调试器：$gdb"
} else {
    Write-Host '[注意] 没有找到 aarch64-none-linux-gnu-gdb，可以编译和部署，但不能在 VS Code 中远程调试。' -ForegroundColor Yellow
}

if ($problems -gt 0) {
    Write-Host ''
    Write-Host "设置没有完成：发现 $problems 个问题，见上面的说明。" -ForegroundColor Red
    exit 1
}

Write-Rk1Rsp
Write-Host '已写入命令行编译用的选项文件 rk1-c.rsp、rk1-cxx.rsp。'

# The sysroot for the debugger, with forward slashes: gdb commands from VS Code (setupCommands)
# would otherwise depend on how backslashes are escaped on the way to gdb.
$sysrootForGdb = ($Rk1Sdk -replace '\\', '/').TrimEnd('/') + '/sysroot'
if ($Rk1OnWindows) {
    [Environment]::SetEnvironmentVariable('RK1_IRTOS_SDK', $Rk1Sdk, 'User')
    Write-Host "已设置用户环境变量 RK1_IRTOS_SDK = $Rk1Sdk"
    [Environment]::SetEnvironmentVariable('RK1_IRTOS_SYSROOT', $sysrootForGdb, 'User')
    Write-Host "已设置用户环境变量 RK1_IRTOS_SYSROOT = $sysrootForGdb（调试器使用）"
    if ($gdb) {
        [Environment]::SetEnvironmentVariable('RK1_ARM_GDB', $gdb, 'User')
        Write-Host "已设置用户环境变量 RK1_ARM_GDB = $gdb（VS Code 远程调试使用）"
    }
    Write-Host '（已经打开的 VS Code 和命令窗口需要关闭后重新打开，才能看到这些变量。）'
}
$env:RK1_IRTOS_SDK = $Rk1Sdk
$env:RK1_IRTOS_SYSROOT = $sysrootForGdb
if ($gdb) { $env:RK1_ARM_GDB = $gdb }

Write-Host ''
Write-Host '设置完成。下一步：运行 selftest.cmd，确认能编译出可以在板子上运行的程序。' -ForegroundColor Green
exit 0

# Build the program of this RK1 project (Windows PowerShell 5.1 or PowerShell 7).
#   build.ps1 debug | release | clean | help   [-ProjectName n] [-Sysroot dir] [-ToolchainBin dir]
#             [-MakePath exe] [-Jobs n] [-ConfigPath file] [-LocalConfigPath file] [-NoCheck]
# Settings: config\project.config.psd1, overridden by config\project.local.psd1.
# Precedence: command line > environment variables > project.local.psd1 > project.config.psd1 > automatic.
# Output: build\aarch64\app\Debug|Release\<Project.Name>; also compile_commands.json (VS Code) and
# .vscode\launch.json (F5). Every build is checked with the sysroot package's check-binary.
[CmdletBinding(PositionalBinding = $false)]
param(
    [Parameter(Position = 0)]
    [ValidateSet('help', 'clean', 'debug', 'release')]
    [string]$Action = 'help',
    [string]$ProjectName = '',
    [string]$Sysroot = '',
    [string]$ToolchainBin = '',
    [string]$MakePath = '',
    [int]$Jobs = 0,
    [string]$ConfigPath = '',
    [string]$LocalConfigPath = '',
    [switch]$NoCheck
)
$ErrorActionPreference = 'Stop'
. ([IO.Path]::Combine($PSScriptRoot, 'tools', 'Rk1Project.ps1'))
$root = (Resolve-Path -LiteralPath $PSScriptRoot).ProviderPath
# A plain copy of the bound parameters (the dictionary PowerShell gives is awkward to query in 5.1).
$bound = @{}
foreach ($k in $PSBoundParameters.Keys) { $bound[$k] = $PSBoundParameters[$k] }

if ($Action -eq 'help') {
    Write-Host 'Usage:'
    Write-Host '  build.bat debug        编译 Debug 版（带调试信息，F5 调试用）'
    Write-Host '  build.bat release      编译 Release 版（优化、去掉符号，部署运行用）'
    Write-Host '  build.bat clean        删除 build\ 和 compile_commands.json'
    Write-Host ''
    Write-Host 'Options: -ProjectName -Sysroot -ToolchainBin -MakePath -Jobs -ConfigPath -LocalConfigPath -NoCheck'
    Write-Host '设置在 config\project.config.psd1；本机的不同之处写在 config\project.local.psd1。'
    Write-Host '优先级：命令行 > 环境变量 > project.local.psd1 > project.config.psd1 > 自动查找。'
    exit 0
}
if ($Action -eq 'clean') {
    foreach ($p in @((Join-Path $root 'build'), (Join-Path $root 'compile_commands.json'))) {
        if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p -Recurse -Force }
    }
    Write-Host '已删除编译输出。'
    exit 0
}
try {
    $settings = Get-Rk1Settings -ProjectRoot $root -Bound $bound
    $config = 'Debug'
    if ($Action -eq 'release') { $config = 'Release' }
    [void](Invoke-Rk1Build -S $settings -Config $config -NoCheck:$NoCheck)
} catch {
    Write-Host "[错误] $($_.Exception.Message)" -ForegroundColor Red
    exit 1
}
exit 0

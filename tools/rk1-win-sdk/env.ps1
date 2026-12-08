# Prepare the current PowerShell window for command-line builds. Dot-source it:
#   . D:\tc\rk1-irtos-1.0\env.ps1
# Sets RK1_IRTOS_SDK and puts the package's tools folder (ninja, deploy, check-binary) on PATH.
. ([IO.Path]::Combine($PSScriptRoot, 'tools', 'common.ps1'))
$env:RK1_IRTOS_SDK = $Rk1Sdk
$tools = Join-Path $Rk1Sdk 'tools'
if (-not (($env:PATH -split [regex]::Escape([string][IO.Path]::PathSeparator)) -contains $tools)) {
    $env:PATH = $tools + [IO.Path]::PathSeparator + $env:PATH
}
$gcc = Find-Rk1Tool 'gcc'
if (-not $gcc) {
    Write-Host '[注意] PATH 中没有 aarch64-none-linux-gnu-gcc，请检查 Arm GNU Toolchain 11.3.rel1 是否已加入 PATH。' -ForegroundColor Yellow
}
Write-Host "RK1_IRTOS_SDK = $Rk1Sdk"
Write-Host '命令行编译示例：'
Write-Host '  aarch64-none-linux-gnu-gcc "@$env:RK1_IRTOS_SDK\rk1-c.rsp" -O2 hello.c -o hello'
Write-Host '  aarch64-none-linux-gnu-g++ "@$env:RK1_IRTOS_SDK\rk1-cxx.rsp" -std=c++17 -O2 -pthread hello.cpp -o hello'
Write-Host '  cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE="$env:RK1_IRTOS_SDK\rk1-toolchain.cmake"'

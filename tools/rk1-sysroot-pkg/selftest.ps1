# Self-test of the RK1 sysroot package on this PC (run selftest.cmd after setup.cmd).
# Builds the programs in tests\ with the compiler directly and, when CMake is on PATH, with CMake and Ninja,
# then checks every result with tools\check-binary.ps1. Nothing is sent to the board.
param([switch]$KeepOutput)
$ErrorActionPreference = 'Stop'
. ([IO.Path]::Combine($PSScriptRoot, 'tools', 'common.ps1'))

$gcc = Find-Rk1Tool 'gcc'
$gxx = Find-Rk1Tool 'g++'
if (-not $gcc -or -not $gxx) {
    Write-Host '[错误] 在 PATH 中找不到 Arm GNU Toolchain 的 aarch64-none-linux-gnu-gcc/g++，请先运行 setup.cmd。' -ForegroundColor Red
    exit 1
}
Write-Rk1Rsp
$rspC = Join-Path $Rk1Sdk 'rk1-c.rsp'
$rspCxx = Join-Path $Rk1Sdk 'rk1-cxx.rsp'
$out = Join-Path ([IO.Path]::GetTempPath()) ('rk1-selftest-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Force -Path $out | Out-Null
$checker = [IO.Path]::Combine($Rk1Sdk, 'tools', 'check-binary.ps1')
$failures = New-Object System.Collections.Generic.List[string]

function Invoke-Step {
    # Run a native command; record a failure when it exits with a non-zero code.
    param([string]$Title, [string]$Program, [string[]]$Arguments)
    Write-Host "== $Title"
    $saved = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    # Out-Host: the program's output goes to the screen, not into this function's return value.
    try { & $Program @Arguments | Out-Host; $code = $LASTEXITCODE } finally { $ErrorActionPreference = $saved }
    if ($code -ne 0) { $failures.Add("$Title（退出码 $code）") }
    return ($code -eq 0)
}

function Test-Binaries {
    param([string]$Title, [string[]]$Paths)
    Write-Host "== $Title"
    & $checker @Paths | Out-Host
    if ($LASTEXITCODE -ne 0) { $failures.Add($Title) }
}

# 1. Compiler and response files only.
$tests = Join-Path $Rk1Sdk 'tests'
$built = @()
if (Invoke-Step '编译 C 测试' $gcc @("@$rspC", '-O2', (Join-Path $tests 'hello.c'), '-o', (Join-Path $out 'hello-c'))) {
    $built += (Join-Path $out 'hello-c')
}
if (Invoke-Step '编译 C++17 测试' $gxx @("@$rspCxx", '-std=c++17', '-O2', '-pthread', (Join-Path $tests 'hello.cpp'), '-o', (Join-Path $out 'hello-cxx'))) {
    $built += (Join-Path $out 'hello-cxx')
}
if (Invoke-Step '编译 MB_DDF 测试' $gxx @("@$rspCxx", '-std=c++17', '-O2', '-pthread', (Join-Path $tests 'mbddf_demo.cpp'), '-lMB_DDF', '-o', (Join-Path $out 'mbddf-demo'))) {
    $built += (Join-Path $out 'mbddf-demo')
}
if (Invoke-Step '编译内核头文件（5.10）测试' $gcc @("@$rspC", '-O2', (Join-Path $tests 'kheaders.c'), '-o', (Join-Path $out 'kheaders'))) {
    $built += (Join-Path $out 'kheaders')
}
if ($built.Count -gt 0) { Test-Binaries '检查命令行编译的程序' $built }

# 2. CMake with Ninja and the toolchain file, as the project template's build.ps1 does.
$cmake = Get-Command cmake -ErrorAction SilentlyContinue
if (-not $cmake) {
    Write-Host '== 跳过 CMake 测试：PATH 中没有 cmake。' -ForegroundColor Yellow
} else {
    $ninja = Join-Path (Join-Path $Rk1Sdk 'tools') "ninja$Rk1Exe"
    if (-not (Test-Path -LiteralPath $ninja)) {
        $found = Get-Command ninja -ErrorAction SilentlyContinue
        if ($found) { $ninja = $found.Path }
    }
    $toolchain = Join-Path $Rk1Sdk 'rk1-toolchain.cmake'
    $build = Join-Path $out 'cmake'
    $ok = Invoke-Step 'CMake 配置 tests' $cmake.Path @('-S', $tests, '-B', $build, '-G', 'Ninja',
        "-DCMAKE_MAKE_PROGRAM=$ninja", "-DCMAKE_TOOLCHAIN_FILE=$toolchain", '-DCMAKE_BUILD_TYPE=Release')
    if ($ok -and (Invoke-Step 'CMake 编译 tests' $cmake.Path @('--build', $build))) {
        Test-Binaries '检查 CMake 编译的程序' (@('hello-c', 'hello-cxx', 'cxx20', 'mbddf-demo', 'kheaders') | ForEach-Object { Join-Path $build $_ })
    }
}

Write-Host ''
if ($failures.Count -eq 0) {
    Write-Host '自检通过：编出的程序都能在 RK1（openEuler 22.03 LTS SP3 用户空间）上运行。' -ForegroundColor Green
    Write-Host "编出的程序在 $out。"
    exit 0
}
Write-Host '自检没有通过：' -ForegroundColor Red
foreach ($f in $failures) { Write-Host "  - $f" }
Write-Host "输出目录：$out"
exit 1

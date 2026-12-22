# RK1 sysroot 包与工程模板的检查记录

**文档目的**　记录交付前对 `rk1-sysroot-oe2203sp3-k5.10.zip` 和 `rk1-app-template.zip`（2026-12-22，MB_DDF 1.2.0）做过哪些检查、结果如何，以及哪些还要在 Windows 电脑上确认。

**适用读者**　维护工具链包的人员、验收人员。

**主要内容**　与 `rk1-oe2203-k510-windows` 的差别、检查方法、结果、未覆盖的部分、文件。

## 1. 与 `rk1-oe2203-k510-windows` 的差别

逐个文件比较两版压缩包（`changes.txt`），只有这些不同：

| 压缩包 | 不同的文件 |
|---|---|
| sysroot 包（2,565 个文件） | MB_DDF 1.2.0 的头文件、库、CMake 与 pkg-config 描述；`rk1-toolchain.cmake`；`manifest.json`；`README.md` |
| 工程模板（18 个文件） | `README.md`；`config/user-libraries.cmake` 中的版本说明 |

脚本（`*.ps1`、`*.cmd`、`*.bat`）、板子的头文件和库、`ninja.exe`、`gdbserver` 逐字节相同，对它们做过的检查见 `rk1-oe2203-k510-windows/validation`，不再重复：配置文件处理、内核头文件的来源、gdbserver 的构建、Windows 自带 OpenSSH、VS Code F5 用法、结束旧进程、没有工程库和有多个工程库时的部署。

`rk1-toolchain.cmake` 的改动：编译命令中加入由 `manifest.json` 得出的定义 `RK1_SYSROOT_PACKAGE`。编译工具只比较文件时间，而新包中的头文件可能比工程已有的 `.o` 旧；原来更换 sysroot 包之后，已有的工程不会重新编译，程序中仍是旧头文件里的代码。

## 2. 检查方法

- **PowerShell 7（Linux 版）** 运行全部脚本，配合 Linux 版 Arm GNU Toolchain 11.3.rel1、Ninja，CMake 为 4.5.1 和 3.13.5（`src/sp/pkgtest.sh`）。
- **Windows 版工具在 Wine 中运行**：cmake.exe 4.5.1、包内的 ninja.exe、Windows 版 GNU make（改名为 `mingw32-make.exe`）、Arm GNU Toolchain 11.3.rel1 的 `gcc.exe`、`g++.exe`。目录布局与使用者的电脑一致（`src/tpl/wine-prep.sh`、`src/tpl/wine-pkg.sh`）。
- **QEMU 中的 20261222-0355 镜像**：真实的 `5.10.0-rk1-rt62` 内核和发布的根文件系统，运行编出的程序（`src/tpl/pkgboard.py`）。
- 测试工程由模板生成，并打开 MB_DDF，在 `libs\lib` 中放一个共享库 `libtwice.so`（SONAME 为 `libtwice.so.1`），在 `config\user-includes.cmake` 中加一个头文件目录。

## 3. 结果

| 检查 | 结果 | 记录 |
|---|---|---|
| 重新生成 | 同样的输入生成两次，两个压缩包都逐字节相同 | `changes.txt` |
| `setup`、`selftest` | 5 个 `.ps1` 没有语法错误；`setup` 找到编译器并生成选项文件；`selftest` 用命令行和 CMake 编出的 9 个程序全部通过 `check-binary` | `sysroot-selftest.log` |
| 模板工程，CMake 4.5.1 和 3.13.5 | Debug、Release 共 4 次编译成功，没有告警，程序和工程库通过 `check-binary` | `template-*.log` |
| 用 `rk1-oe2203-k510-windows` 和 `rk1-oe2203-k510-windows-fulltpl1` 中的模板建立的工程，不作修改，换用本包 | Release 编译成功，没有告警 | `published-*.log` |
| 更换 sysroot 包 | 已有的工程下一次编译时全部重新编译一次，再编译时不重复。Ninja 和 Makefile、CMake 4.5.1 和 3.13.5 都是如此 | `package-replaced.txt` |
| Windows 版工具（Wine） | 模板工程：ninja.exe 的 Debug、Release，mingw32-make 的 Debug；`gcc.exe` 加选项文件编译内核头文件测试；sysroot 包的自检工程。全部成功，没有告警 | `wine-windows-tools.log` |
| Windows 工具编出的程序在板子镜像上运行 | C、C++17、C++20、MB_DDF（3/3 条）、内核头文件测试和模板工程（MB_DDF 3/3 条，工程库 `twice(5) = 10`）都正确 | `qemu-board-test.json` |
| `debug.ps1 -Run -ProgramArgs "one two"` | 上传程序和工程库、运行、带回输出，退出码 0 | `qemu-board-test.json` |

MB_DDF 1.2.0 本身的检查见 `deliverables/rk1-oe2203sp3-rt62/20261222-0355-mbddf1`；F5 调试和各种运行情形见综合工程模板 `rk1-oe2203-k510-windows-fulltpl2` 的检查记录。

## 4. 未覆盖，需要在 Windows 电脑上确认

- 在真实的 Windows 电脑上更换 sysroot 包，运行 `setup.cmd`、`selftest.cmd`，编译一个已有的工程。
- 杀毒软件、文件权限、控制台编码只在真实的 Windows 上才有影响。
- 实际的 RK1 板：QEMU 的 CPU 型号不同，也没有板上外设。

## 5. 文件

| 文件 | 内容 |
|---|---|
| `changes.txt` | 与 `rk1-oe2203-k510-windows` 逐个文件比较的结果、两次生成的 SHA-256 |
| `sysroot-selftest.log` | 脚本语法检查，`setup`、`selftest` 的输出 |
| `template-*.log`、`published-*.log` | 各个工程的 `build.ps1` 输出 |
| `package-replaced.txt` | 更换 sysroot 包前后重新编译的文件数；最后一段是没有这项改动时的情形 |
| `wine-windows-tools.log` | Windows 版工具的编译记录 |
| `qemu-board-test.json` | 板子镜像上的运行结果 |
| `src/` | 检查用的脚本，在仓库的 `tmp/mbddf-1.2.0/` 中运行，用到本地的工具链和镜像；路径中的仓库位置写成 `$REPO` |

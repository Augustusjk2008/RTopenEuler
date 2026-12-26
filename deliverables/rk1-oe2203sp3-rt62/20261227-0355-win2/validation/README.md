# 20261227-0355-win2 检查记录

**文档目的**　记录本 Windows 包做过的检查，以及尚需在 Windows 电脑上确认的部分。

**适用读者**　验收人员、维护发布包的人员。

**主要内容**　已完成的检查、尚需确认的部分。

## 1. 已完成的检查

检查在 Linux 电脑上进行：Windows 脚本用 PowerShell 7 运行，编译器是 Arm GNU Toolchain 11.3.rel1 的 Linux 版。

| 检查 | 结果 |
|---|---|
| 与 `20261225-2000-win2` 比较 | sysroot 包新增 3 个文件，`README.md` 和 `manifest.json` 有改动，其余 2,563 个文件逐字节相同；两个工程模板相同 |
| 重复构建 | 两次构建的三个压缩包逐字节相同 |
| `setup.ps1`、`selftest.ps1` | 通过：编出的 9 个程序都通过 `check-binary`；全部脚本没有语法错误（[记录](sysroot-selftest.txt)） |
| 用两个工程模板编译 | 用 CMake 4.5.1 和 3.13.5 各编译 Debug 和 Release，没有警告；已发布的旧版模板换用本包后同样编译通过（[记录](template-builds.txt)） |
| `tools\rk1-healthctl.ps1` | 用一个显示参数的 `ssh` 代替真正的 `ssh`：地址、选项、退出代码，以及找不到 `ssh` 和板上没有服务时的提示，8 项都正确（[记录](healthctl-wrapper.txt)） |
| 脚本格式 | `rk1-healthctl.ps1` 恰有一个 BOM，换行为 CRLF；`rk1-healthctl.cmd` 是 ASCII |
| 协议头文件 | 用包内工具链（GCC 11.3.1）分别按 C 和 C++ 编译一个直接读取报告的程序，在 `20261227-0355` 镜像的虚拟机中读到的内容与 `rk1-healthctl` 相同（[记录](protocol-header.txt)） |

## 2. 尚需在 Windows 电脑上确认

| 项目 | 方法 |
|---|---|
| Windows PowerShell 5.1 和 `cmd` | 在 `rk1-sysroot` 目录运行 `tools\rk1-healthctl.cmd`，看到板子的报告；`echo %ERRORLEVEL%` 与报告一致 |
| 设置和自检 | 双击 `setup.cmd`，再双击 `selftest.cmd`，看到“自检通过” |

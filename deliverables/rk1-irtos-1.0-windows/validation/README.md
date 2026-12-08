# rk1-irtos-1.0 Windows 工具链包的检查记录

**文档目的**　记录交付前对本工具链包（`rk1-irtos-1.0-windows.zip`，2026-12-08 版，含远程调试）做过哪些检查、结果如何，以及哪些还要在 Windows 电脑上确认。

**适用读者**　工具链组、系统集成与验收组。

**所属部门（项目分工）**　工具链组完成以下检查；首次在 Windows 电脑上使用的人员运行 `selftest.cmd` 并按第 4 节试用部署和 F5 调试后反馈结果。

**主要内容**　检查方法、结果、检查中发现并已处理的问题、对旧工程模板中文件的检查、未覆盖的部分。

## 1. 检查方法

构建机上没有 Windows，用以下方法尽量接近实际使用：

- **Windows 版工具在 Wine 中运行**：Arm 官方 Windows 版 `gcc.exe`、`g++.exe`、`gdb.exe`（Arm GNU Toolchain 11.3.rel1，mingw-w64-i686 版），CMake 4.5.1 Windows 版 `cmake.exe`，包内的 `ninja.exe`，以及微软 Win32-OpenSSH 的 `ssh.exe`、`sftp.exe`、`ssh-keygen.exe`（8.1 版与 Windows 10 自带的相同，9.5 版与 Windows 11 自带的相同），都在 Wine 9.0 中运行。目录布局与使用者的电脑一致：编译器在 `D:\Program Files (x86)\Arm GNU Toolchain aarch64-none-linux-gnu\11.3 rel1`，PATH 中只有这个安装目录（不是 `bin`）；工具链包在 `D:\tc\rk1-irtos-1.0`；工程在 `D:\work\...`。
- **同一个编译器的 Linux 版本**：Arm 官方 Linux 版 11.3.rel1 与 Windows 版的目标配置完全相同（`toolchain-equivalence.txt`），用于在 PowerShell 中运行 `setup`、`selftest`。
- **PowerShell 7.7（Linux 版）**：运行包内全部脚本；8 个 `.ps1` 都通过语法解析，只使用 Windows PowerShell 5.1 也支持的写法，带 UTF-8 BOM。
- **QEMU 中的 1.0 镜像**：内核 `5.10.0-rk1-rt62`、根文件系统与板子相同（QEMU 的 CPU 为 Cortex-A72，没有板上外设）。编出的程序在其中运行；`deploy.ps1`、`debug.ps1` 通过 SSH 操作它；Windows 版 `gdb.exe` 通过 SSH 隧道连接其中的 `gdbserver` 调试。

## 2. 结果

| 检查 | 结果 |
|---|---|
| `setup.ps1`：PATH 中只有编译器安装目录时找到编译器和调试器，生成选项文件 | 通过（`linux-selftest.log`） |
| `selftest.ps1`：命令行编译 3 个示例、CMake + Ninja 编译 3 个示例工程，共 7 个程序全部通过 `check-binary` | 通过（`linux-selftest.log`） |
| Windows 版 `gcc.exe`/`g++.exe` 用 `@rk1-c.rsp`、`@rk1-cxx.rsp` 编译 C、C++17、MB_DDF、C++20 工程骨架 | 通过（`wine-windows-tools.log`） |
| Windows 版 `cmake.exe` + `ninja.exe` + `rk1-toolchain.cmake`：命令行方式（Debug、Release），以及 VS Code 使用的预设 `rk1-debug`、`rk1`（`RK1_IRTOS_SDK=D:\tc\rk1-irtos-1.0`）；工具链文件经 PATH 找到 `gcc.exe`（安装目录含空格）；`compile_commands.json` 带有板子的头文件设置 | 通过（`wine-windows-tools.log`） |
| Windows 上编出的 8 个程序全部通过 `check-binary` | 通过（`wine-check-binary.log`） |
| 这 8 个程序在 1.0 镜像上运行：C 程序报告 glibc 2.34；C++17 线程和文件系统；C++20 骨架；MB_DDF 示例 | 通过（`qemu-board-test.json`） |
| `deploy.ps1 -SyncTime -Run`：板子时间设为本机时间，上传、运行并带回输出和退出码 | 通过：设置后板子时钟与本机相差不到 2 秒（含读取时间的通信耗时）（`qemu-board-test.json`） |
| 覆盖板子上正在运行的程序：旧进程不受影响继续运行，文件换成新内容，不留临时文件 | 通过（`qemu-board-test.json`） |
| `debug.ps1` + Windows 版 `gdb.exe`（与 `launch.json` 相同的设置）：停在 `main`，板子的程序加载器、C 库、C++ 库都带符号，查看局部变量，程序正常结束 | 通过（`qemu-gdb-session.txt`） |
| 再次按 F5 的情形：前一个 `gdbserver` 还在等待时再运行 `debug.ps1`，旧的 `gdbserver` 和它启动的程序被结束，新的在同一端口等待 | 通过（`qemu-board-test.json`） |
| `debug.ps1 -Foreground`（VS Code 任务的用法）：程序输出显示在本机，调试器断开后会话结束 | 通过（`qemu-debug-foreground.txt`） |
| 保护措施：记录的进程号已被别的程序使用时，`debug.ps1` 不结束那个程序 | 通过：进程号指向一个 `sleep` 程序时，它没有被结束（`qemu-board-test.json`） |
| Windows 版 `ssh.exe`/`sftp.exe` 8.1 和 9.5（与脚本相同的选项和命令）：建目录；按 `D:/...` 路径上传（含带空格的目录）、设为可执行、换名；`ssh -tt` 运行程序；`ssh-keygen -R` 删除旧主机指纹 | 通过：两个版本的全部步骤都成功，文件内容一致、权限为 755、没有残留的临时文件（`windows-openssh-test.json`）。`ssh -tt` 在 Wine 中多显示一行 “GetConsoleMode … failed”，原因是容器里没有真正的控制台，与本包无关 |
| 反例：不用本包、直接用编译器默认设置编译调用 `std::string::reserve()` 的程序，`check-binary` 判为失败，在 1.0 镜像上也确实无法运行；用本包编译的通过并能运行 | 符合预期（`negative-test.txt`） |
| `board\gdbserver`：GNU GDB 12.1 官方源码（已核对 GNU 签名）用 1.0 Linux SDK 编译；只需要板子上已有的库版本；在不同目录编译两次，结果完全相同 | 通过（`gdbserver-build.txt`） |
| 运行期间 1.0 镜像的内核日志 | 无内核错误 |

## 3. 检查中发现并已处理的问题

- **openEuler SP3 的 gdbserver 不能用**：最初准备采用 openEuler 22.03 LTS SP3 官方的 `gdb-gdbserver-11.1`，它在 1.0 内核上一连接调试器就退出（“Unknown register tag_ctl requested”，GDB 11.1 的缺陷，11.2 修复）。改为用 GNU GDB 12.1 源码自行编译，详见 `gdbserver-build.txt`。板子上是同一个内核，同样会出现这个问题。
- **调试器找不到程序加载器的符号**：`gdb` 按 `/lib/ld-linux-aarch64.so.1` 查找，原包中只在 `usr\lib`、`usr\lib64` 下有。现在 `sysroot\lib\` 下也放了一份，调试时不再有警告。
- **VS Code 传给 gdb 的路径**：`launch.json` 中给 gdb 的命令若含反斜杠路径，是否被正确转义取决于 C/C++ 扩展。现在由 `setup.cmd` 另设一个用正斜杠的变量 `RK1_IRTOS_SYSROOT` 专门给 gdb 用，与转义方式无关。
- **结束旧 gdbserver 更稳妥**：只按记录的进程号结束，并且先确认这个进程号现在仍属于 gdbserver，不会误伤别的程序。

## 4. 对旧工程模板（MB_DDF_v2 2.0.4）中文件的检查

- 模板的 `tools\gdbserver` 与 Arm GNU Toolchain 11.3.rel1 Windows 版自带的完全相同（SHA-256 `c5945751…`），需要 `GLIBCXX_3.4.29`，在 1.0 系统上启动不了。
- `libMB_DDF_v2.so`（2.0.4）需要 `GLIBCXX_3.4.29`，在 1.0 系统上无法加载；`libMB_DDF_v2.a` 与板子的 C++ 库链接时报 `undefined reference to std::__throw_bad_array_new_length()`。都需要用本包重新编译源码。
- 模板用 `scp` 传文件。1.0 镜像中没有 `scp` 程序（只有 SFTP 服务）。实测：Windows 10 自带的 OpenSSH 8.1 的 `scp` 使用旧协议，要在板子上运行 `scp`，结果失败（`bash: line 1: scp: command not found`、`lost connection`）；Windows 11 自带的 9.5 版改用 SFTP 协议，可以成功（`windows-scp-test.json`）。本包改用 `sftp`，两个版本都能用。

## 5. 未覆盖，需要在 Windows 电脑上确认

- **Windows PowerShell 5.1 实际运行脚本**：脚本在 PowerShell 7.7 中运行通过，并按 5.1 的限制编写，但没有在 5.1 中实际运行。
- **VS Code 界面**：CMake Tools 选预设和 F7 编译、任务、按 F5 调试。组成部分已分别验证（`cmake.exe --preset`、`debug.ps1 -Foreground`、与 `launch.json` 相同设置的 `gdb.exe`），VS Code 本身没有测试。
- **Wine 与真实 Windows 的差别**：Windows 版程序在 Wine 中运行，不是在真实 Windows 上；杀毒软件、权限、控制台编码等只在真实 Windows 上出现。
- 首次设置免密登录时输入密码的过程（`ssh-key.cmd`）只能交互进行，没有自动测试。
- 实际 RK1 板：QEMU 使用与板子相同的 1.0 镜像，但 CPU 型号不同，也没有板上外设。

请在 Windows 电脑上依次运行 `setup.cmd`、`selftest.cmd`，再在 `examples\app` 中试一次“部署并运行”和 F5 调试；有问题把窗口中的输出发给工具链组。

## 6. 文件

| 文件 | 内容 |
|---|---|
| `linux-selftest.log` | 脚本语法解析、`setup.ps1`、`selftest.ps1` 的输出（PowerShell 7.7，Linux 版编译器） |
| `wine-windows-tools.log` | Windows 版编译器、CMake、Ninja 在 Wine 中的编译记录 |
| `wine-check-binary.log` | Windows 上编出的 8 个程序的 `check-binary` 结果 |
| `qemu-board-test.json` | 1.0 镜像中的运行、部署、调试结果 |
| `qemu-gdb-session.txt`、`qemu-debug-foreground.txt` | Windows 版 `gdb.exe` 调试会话的输出 |
| `windows-openssh-test.json` | Windows 版 OpenSSH 8.1、9.5 对 1.0 镜像的测试结果（本包的用法） |
| `windows-scp-test.json` | 旧模板的 `scp` 传文件方式在 OpenSSH 8.1、9.5 下的结果 |
| `gdbserver-build.txt` | `board\gdbserver` 的来源、编译和检查，以及不用现成 gdbserver 的原因 |
| `negative-test.txt` | 反例 |
| `toolchain-equivalence.txt` | Arm 工具链 Windows 版与 Linux 版的目标配置对比 |

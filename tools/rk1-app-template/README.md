# RK1 工程模板

**文档目的**　说明怎样用这个模板新建 RK1 应用工程，在 Windows 上编译、传到板子运行和远程调试。

**适用读者**　在 Windows 上开发 RK1 应用程序的人员。

**所属部门（项目分工）**　工具链组维护模板；应用开发人员复制它建立自己的工程。

**主要内容**　准备、新建工程、配置、编译、运行与调试、VS Code、预编译库、与原 MB_DDF_v2 模板的区别、常见问题。

## 1. 准备（每台电脑一次）

- Arm GNU Toolchain 11.3.rel1（aarch64-none-linux-gnu）已安装，安装目录或其中的 `bin` 已加入 PATH；
- CMake 3.21 或更新版本，已加入 PATH；
- **RK1 sysroot 包**已解压（例如 `D:\tc\rk1-sysroot`）并运行过其中的 `setup.cmd`、`selftest.cmd`；
- Windows 自带的 OpenSSH 客户端（Windows 10/11 默认已有；命令窗口中能运行 `ssh -V` 即可）；
- 推荐 VS Code 和它的 C/C++ 扩展。

## 2. 新建工程

把整个 `rk1-app-template` 文件夹复制一份并改名（例如 `D:\work\myapp`），然后：

1. 编辑 `config\project.config.psd1`：程序名 `Project.Name`、板子地址 `Debug.RemoteHost`、板上目录 `Debug.RemoteDir` 等；
2. 本机与他人不同的设置（如 sysroot 包或编译器不在默认位置）：把 `config\project.local.example.psd1` 复制为 `config\project.local.psd1` 再改，它覆盖共用配置中的同名项，不提交；
3. 源码放在 `src\`，新增的 `.c`、`.cpp` 文件自动参与编译；
4. 运行 `build.bat debug` 确认能编译。

## 3. 配置

### 3.1 `config\project.config.psd1` 与 `config\project.local.psd1`

| 项 | 含义 | 留空或 0 时 |
|---|---|---|
| `Project.Name` | 程序名（字母、数字、`. _ -`） | — |
| `Build.Sysroot` | RK1 sysroot 包所在目录（含 `rk1-toolchain.cmake` 的那一层） | 用 sysroot 包 `setup.cmd` 设置的用户环境变量 `RK1_SYSROOT` |
| `Build.ToolchainBin` | Arm GNU Toolchain 的 `bin` 目录（或安装目录） | 从 PATH 查找 |
| `Build.MakePath` | 编译工具：`ninja.exe` 或某个 `make.exe`（如 Qt 的 `mingw32-make.exe`） | 用 sysroot 包自带的 `ninja.exe` |
| `Build.Jobs` | 并行编译数 | 本机处理器数 |
| `Debug.RemoteHost` | 板子地址 | — |
| `Debug.RemoteUser` | 登录用户 | — |
| `Debug.RemoteDir` | 程序放在板上的目录（绝对路径，不能是 `/`） | — |
| `Debug.RemoteGdbPort` | 板上 gdbserver 的端口 | — |
| `Debug.LaunchConfigurationName` | VS Code 调试配置的名字 | — |
| `Debug.SyncTime` | 部署前把板子时间设为本机时间（`$true`/`$false`，可不写，默认 `$true`） | — |

优先级：命令行参数 > 环境变量 > `project.local.psd1` > `project.config.psd1` > 自动查找。可用的环境变量：`CROSS_SYSROOT`、`TOOLCHAIN_BIN`、`MAKE_PATH`、`BUILD_JOBS`、`RK1_BOARD`、`RK1_PROJECT_NAME`；`RK1_PROJECT_CONFIG`、`RK1_PROJECT_LOCAL_CONFIG` 指定其他配置文件。

脚本会检查配置：写错的项名（例如 `RemoteHots`）、不合规的路径或端口都会直接报错并指出是哪一项。配置文件可以用 UTF-8（带不带 BOM 都可以）或系统默认编码保存。配置文件只能写数据，不能写命令。

### 3.2 `config\user-includes.cmake` 与 `config\user-libraries.cmake`

- `user-includes.cmake`：`set(RK1_USER_INCLUDE_DIRS "D:/sdk/include;D:/project/include")`，用分号一次添加任意多个头文件目录；
- `user-libraries.cmake`：`set(RK1_USE_MB_DDF ON)` 使用 sysroot 包中的 MB_DDF 1.1.0（CMake 加入它的头文件和库，并为代码定义 `RK1_MB_DDF_ENABLED`；不要在代码中 `#define RK1_USE_MB_DDF`，那样找不到头文件）；`RK1_USER_LINK_LIBRARIES` 写额外链接的库。

保存后重新编译即可，不需要其他操作。

## 4. 编译

```bat
build.bat debug      rem Debug 版：带调试信息，F5 调试用
build.bat release    rem Release 版：-O3 优化，去掉符号
build.bat clean      rem 删除编译输出
```

程序在 `build\aarch64\app\Debug\` 或 `build\aarch64\app\Release\` 下（板子上的程序没有 `.exe` 后缀）。每次编译后自动：

- 用 sysroot 包的 `check-binary` 检查程序和 `libs\lib` 中的库能否在板子上运行，不能则报错；
- 把 `compile_commands.json` 复制到工程目录（VS Code 代码提示用）；
- 按配置生成 `.vscode\launch.json`（F5 用）。

## 5. 运行与调试

```bat
debug.bat            rem 编译 Debug 版，传到板子，启动 gdbserver；窗口中显示程序输出
debug.bat run        rem 编译 Release 版，传到板子并运行，显示输出和退出码
```

第一次连接某块板子时，脚本会生成本机的 SSH 密钥（如还没有），并提示输入一次板子的密码，之后不再需要密码。板子重新烧写后主机指纹会变，运行 `debug.bat -ResetHostKey` 一次。

每次部署时：

- 把板子时间设为本机时间（`Debug.SyncTime`）；
- 结束上次启动的 gdbserver，以及正在运行的同一程序文件（按进程号和程序路径确认，不按名字）；
- 程序先传成临时文件再换名，板上程序正在运行也能覆盖；
- `libs\lib` 中的 `.so` 传到板上程序目录下的 `lib\`；
- gdbserver（来自 sysroot 包）只在板上没有或不同时上传，放在 `/data/rk1-tools`。

更多选项见 `debug.ps1` 开头的说明，例如 `-RemoteHost` 临时换板子，`-ProgramArgs "a b"` 给程序传参数（用空格分隔），`-DryRun` 只显示将要做的事，`-NoBuild` 不重新编译。

## 6. VS Code

用 VS Code 打开工程文件夹：

- **Ctrl+Shift+B**：编译 Debug 版；其他任务（Release、清理、部署并运行）在“终端 → 运行任务”中；
- **F5**，调试配置“RK1 远程调试”：自动编译、部署、启动 gdbserver，然后连接调试，停在 `main` 的第一行；程序的输出显示在终端面板中；
- 已经在命令窗口运行了 `debug.bat` 时，选调试配置“RK1 远程调试（调试服务已启动）”按 F5。

`.vscode\launch.json` 由脚本按配置生成，第一行是说明。要自己改它，删掉第一行，以后脚本就不再改动它。

## 7. 预编译库（`libs\`）

头文件放 `libs\include\`，库放 `libs\lib\`（`.a` 或 `.so`），CMake 自动使用，同名时优先 `.a`。这些库必须是为 RK1 编译的（用 RK1 sysroot 包编译，并通过 `check-binary`）。详见 `libs\README.md`。

## 8. 与原 MB_DDF_v2 工程模板的区别

| 原模板 | 本模板 | 原因 |
|---|---|---|
| `config\*.psd1`、`user-includes.cmake`、`libs\` 自动链接、`build.ps1`/`debug.ps1` 的用法 | 保留，配置项名称不变；原 `project.config.psd1` 可以直接使用 | — |
| sysroot 来自其他厂商的 SDK | RK1 sysroot 包（与板子系统一致） | 板子的库版本必须与编译时一致 |
| `debug.ps1 -Password`（明文密码） | 第一次手动输入一次密码，之后用密钥 | 不在命令行或文件中保存密码 |
| `StrictHostKeyChecking=no` | 第一次记下主机指纹，以后核对；变了提示 `-ResetHostKey` | 防止连到冒充的设备 |
| `pkill -f` 按名字结束进程 | 按进程号和程序路径结束 | 不误杀名字相近的其他程序 |
| `scp` 传文件 | `sftp`，先传临时文件再换名 | 板子镜像中没有 `scp` 程序，Windows 10 自带的 `scp` 用不了；换名方式可覆盖正在运行的程序 |
| `tools\gdbserver`（Arm 工具链自带） | sysroot 包中的 gdbserver 12.1 | 原来的需要 `GLIBCXX_3.4.29`，在板子上启动不了 |
| 必须配置 `mingw32-make` | 默认用 sysroot 包的 Ninja，也可配置 `MakePath` | 少装一个工具 |
| 支持 Windows 7 / PowerShell 2.0 | Windows 10/11 自带的 PowerShell 5.1 | — |
| MB_DDF_v2 2.0.4 预编译库和示例 | 不含；可用 sysroot 包中的 MB_DDF 1.1.0 | 那些库需要 `GLIBCXX_3.4.29`，要用 RK1 sysroot 包重新编译源码后才能放进 `libs\` |

## 9. 常见问题

- **“找不到 RK1 sysroot 包”**：运行 sysroot 包的 `setup.cmd`，或在 `config\project.local.psd1` 中写 `Build.Sysroot`。
- **“找不到 aarch64-none-linux-gnu-gcc”**：把 Arm 工具链加入 PATH，或写 `Build.ToolchainBin`。
- **check-binary 报“需要 GLIBCXX_3.4.29”**：某个库不是为 RK1 编译的，见第 7 节。
- **连不上板子**：确认能 `ping` 通板子地址（调试网口出厂地址 192.168.137.100）；板子重新烧写过时运行 `debug.bat -ResetHostKey`。
- **找不到 `MB_DDF/DDS/DDSCore.h`**：MB_DDF 要在 `config\user-libraries.cmake` 中用 `set(RK1_USE_MB_DDF ON)` 打开，在代码中 `#define` 不起作用。
- **Release 编译报警告即失败**：Release 版把编译器默认给出的警告当作错误（与原模板相同），按提示修改代码。

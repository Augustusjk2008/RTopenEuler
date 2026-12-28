# RK1 Windows 开发包 20261228-2214-win2

**文档目的**　说明本目录三个压缩包的内容、怎样开始使用，以及怎样在 Windows 上查看板子的健康报告。

**适用读者**　在 Windows 上开发 RK1 应用的人员、维护发布包的人员。

**主要内容**　包内容、组合与版本、快速开始、换用本包、查看健康报告、校验、来源和检查记录。

## 1. 包内容

| 文件 | 内容 |
|---|---|
| `rk1-sysroot-oe2203sp3-k5.10.zip` | sysroot 包：板子的头文件和库（含 MB_DDF 1.2.2）、CMake 工具链文件、自检、程序检查工具、Ninja、板上调试服务程序，以及健康服务 0.2.2 的协议头文件和板上健康报告的查询脚本。每台电脑安装一次 |
| `rk1-app-template.zip` | 基础工程模板。每个新工程复制一份 |
| `rk1-app-template-full.zip` | 综合工程模板：在基础模板上加入 1 kHz 电机位置闭环的示例和说明 `docs/guide.md` |
| `SHA256SUMS` | 三个压缩包的校验值 |

## 2. 组合与版本

| 部分 | 版本 |
|---|---|
| 板子用户空间 | openEuler 22.03 LTS SP3（glibc 2.34，libstdc++ 10.3.1） |
| 内核 | Linux 5.10（sysroot 中的内核头文件与之一致） |
| 编译器 | Arm GNU Toolchain 11.3.rel1，aarch64-none-linux-gnu（Windows 上另行安装，本目录不含） |
| CMake | 3.13 或更新版本 |
| MB_DDF | 1.2.2（共享内存布局 `0x5004`） |
| 健康服务的协议 | 2（健康服务 0.2.2） |

## 3. 快速开始

1. 解压 `rk1-sysroot-oe2203sp3-k5.10.zip` 到 `D:\tc\`，双击 `D:\tc\rk1-sysroot\setup.cmd`，再双击 `selftest.cmd`，看到“自检通过”；
2. 解压 `rk1-app-template.zip` 或 `rk1-app-template-full.zip`，把其中的文件夹复制为自己的工程，按需编辑 `config\project.config.psd1`；
3. 在工程目录运行 `build.bat debug` 编译，`debug.bat run` 传到板子运行，或用 VS Code 打开工程按 F5 调试。

详细说明见各个包内的 `README.md`。

## 4. 换用本包

1. 关掉 VS Code，删掉原来的 `rk1-sysroot` 文件夹，把这一版解压到同一位置，再运行 `setup.cmd` 和 `selftest.cmd`。已有的工程不用改，下一次编译时会自动全部重新编译一次。
2. 用到 MB_DDF 的程序：先在板子上停掉它们，用 [mb_ddf-1.2.2-rk1-aarch64](../20261228-2214-mbddf1/) 包中的 `install.sh` 安装 1.2.2（程序自带 `lib/libMB_DDF.so.1` 的不用装），再重启板子。写锁的种类保存在共享内存里，重新创建之后优先级继承才生效。
   - 1.2.0 和 1.2.2 的程序可以混用，逐个更换；
   - 1.1.0 与 1.2.2 不能共用同一段共享内存，同一块板子上互相通信的程序要一起换。

## 5. 查看板子的健康报告

电脑能用 `ssh` 登录板子时，在解压后的 `rk1-sysroot` 目录运行：

```bat
tools\rk1-healthctl.cmd
tools\rk1-healthctl.cmd -Json
tools\rk1-healthctl.cmd -RemoteHost 192.168.1.20 -RemoteUser root
```

默认连接调试网口 `root@192.168.137.100`。退出代码：0 正常，1 只有警告，2 有错误，3 服务没有应答，255 连不上板子。`ssh` 的其他选项（端口、密钥）写在环境变量 `RK1_SSH_OPTIONS` 里。

报告的二进制格式见 `sysroot\usr\local\include\rk1\uav_health_protocol.h`，板上的程序可以据此直接读取报告。应用要登记到健康服务，需要客户端库。它在 [Linux SDK](../20261228-2214-sdk1/) 和[安装包](../20261228-2214-uavhealth1/)里，本包不含。

## 6. 校验

```powershell
Get-FileHash rk1-sysroot-oe2203sp3-k5.10.zip
```

| 文件 | 字节 | SHA-256 |
|---|---|---|
| `rk1-sysroot-oe2203sp3-k5.10.zip` | 18,537,724 | `6f49e884cf5ceeb2cbc562b0073e670698a75deaa72c3efbd580180574a3037c` |
| `rk1-app-template.zip` | 29,723 | `70b670a99a3c74b12e0a156e712a0420b12379ded8bb082d3c72f0fba8b52596` |
| `rk1-app-template-full.zip` | 88,358 | `b494790cc0deb210600ffadf5f5ddc92e8f8a6d93454f0b9afbec40af617ae3f` |

## 7. 来源和检查记录

三个压缩包由仓库中的脚本依次生成，同样的输入得到逐字节相同的文件。四个输出目录都必须是新目录：

```bash
python3 tools/build_rk1_sysroot_pkg.py PKG
python3 tools/build_rk1_full_template.py FULL
python3 tools/build_rk1_beta_win2.py BASE --sysroot PKG/rk1-sysroot-oe2203sp3-k5.10.zip \
  --app PKG/rk1-app-template.zip --full FULL/rk1-app-template-full.zip      # 更正包内沿用的版本标识
python3 tools/build_rk1_health_win2.py \
  deliverables/rk1-oe2203sp3-rt62/20261228-2214-uavhealth1/rk1-uav-health-0.2.2-rk1-aarch64.tar.gz OUT --base BASE
```

做过的检查和尚需在 Windows 电脑上确认的部分，见 [validation/README.md](validation/README.md)。

# RK1 Windows 开发包 20261227-0355-win2

**文档目的**　说明本目录三个压缩包的内容，以及怎样在 Windows 上查看板子的健康报告。

**适用读者**　在 Windows 上开发 RK1 应用的人员、维护发布包的人员。

**主要内容**　包内容、查看健康报告、换用本包、校验、来源和检查记录。

## 1. 包内容

| 文件 | 内容 |
|---|---|
| `rk1-sysroot-oe2203sp3-k5.10.zip` | sysroot 包：板子的头文件和库（含 MB_DDF 1.2.0）、CMake 工具链文件、自检、程序检查工具、Ninja、板上调试服务程序，以及健康服务 0.2.0 的协议头文件和板上健康报告的查询脚本 |
| `rk1-app-template.zip` | 基础工程模板 |
| `rk1-app-template-full.zip` | 综合工程模板 |
| `SHA256SUMS` | 三个压缩包的校验值 |

编译器仍是 Arm GNU Toolchain 11.3.rel1（aarch64-none-linux-gnu），另行安装。

## 2. 查看板子的健康报告

电脑能用 `ssh` 登录板子时，在解压后的 `rk1-sysroot` 目录运行：

```bat
tools\rk1-healthctl.cmd
tools\rk1-healthctl.cmd -Json
tools\rk1-healthctl.cmd -RemoteHost 192.168.1.20 -RemoteUser root
```

默认连接调试网口 `root@192.168.137.100`。退出代码：0 正常，1 只有警告，2 有错误，3 服务没有应答，255 连不上板子。`ssh` 的其他选项（端口、密钥）写在环境变量 `RK1_SSH_OPTIONS` 里。

报告的二进制格式见 `sysroot\usr\local\include\rk1\uav_health_protocol.h`，板上的程序可以据此直接读取报告。应用要登记到健康服务，需要客户端库。它在 [Linux SDK](../20261227-0355-sdk1/) 和[安装包](../20261227-0355-uavhealth1/)里，本包不含。

## 3. 换用本包

关掉 VS Code，删掉原来的 `rk1-sysroot` 文件夹，把这一版解压到同一位置，再运行 `setup.cmd` 和 `selftest.cmd`。已有的工程不用改，下一次编译时会自动全部重新编译一次。两个工程模板与 `20261225-2000-win2` 中的相同，已经建立的工程不需要更换。

## 4. 校验

```powershell
Get-FileHash rk1-sysroot-oe2203sp3-k5.10.zip
```

| 文件 | 字节 | SHA-256 |
|---|---|---|
| `rk1-sysroot-oe2203sp3-k5.10.zip` | 18,535,725 | `5b7a142df4eb710e5914cadd48517e9c1e6bb455768b89cda60e116a346a59d5` |
| `rk1-app-template.zip` | 29,724 | `91e2455bd1fe37feacabec8f82fc5353a0b3b8b2218fc6c850235bde84596287` |
| `rk1-app-template-full.zip` | 87,915 | `b7b288d75bfed4de2d2a08119c73c838c2243687c2748af70dbc9fababb20611` |

## 5. 来源和检查记录

sysroot 包以 `20261225-2000-win2` 的为基础：加入 3 个文件（协议头文件、`tools\rk1-healthctl.cmd`、`tools\rk1-healthctl.ps1`），相应改写 `README.md` 和 `manifest.json`，其余 2,563 个文件逐字节不变。两个工程模板原样复制。

```bash
python3 tools/build_rk1_health_win2.py \
  deliverables/rk1-oe2203sp3-rt62/20261227-0355-uavhealth1/rk1-uav-health-0.2.0-rk1-aarch64.tar.gz 新目录
```

做过的检查和尚需在 Windows 电脑上确认的部分，见 [validation/README.md](validation/README.md)。

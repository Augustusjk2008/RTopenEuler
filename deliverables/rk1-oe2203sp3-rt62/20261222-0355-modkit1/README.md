# RK1 驱动模块编译包（20261222-0355-modkit1）

**文档目的**　为 RK1 的内核提供驱动模块编译包：在 x86-64 Linux 电脑上编译外部驱动（`.ko`），不需要内核源码树，也不必重新编译内核。

**适用读者**　编写或移植 RK1 内核驱动的开发人员。

**主要内容**　按板上的内核选包、编译、上板前的核对、包内文件、已做的检查。

## 1. 按板上的内核选包

在板上运行 `uname -v`，选 `uname -v` 完全相同的一个包：

| 编译包 | `uname -v` | 使用这个内核的系统批次 |
|---|---|---|
| `rk1-module-kit-5.10.0-rk1-rt62-20261218-0335.tar.xz` | `#1 SMP PREEMPT_RT 2026-12-18 03:35:00 UTC` | 20261218-1635、20261218-1928、20261218-2036、20261222-0355 |
| `rk1-module-kit-5.10.0-rk1-rt62-20261208-0802.tar.xz` | `#1 SMP PREEMPT_RT 2026-12-08 08:02:00 UTC` | 20261208-2102、20261218-1147 |
| `rk1-module-kit-5.10.0-rk1-rt62-20261206-0954.tar.xz` | `#1 SMP PREEMPT_RT 2026-12-06 09:54:00 UTC` | 20261206-2344、20261207-0118、20261207-0250、20261207-1327 |

所有 RK1 内核的 `uname -r` 都是 `5.10.0-rk1-rt62`，模块版本标识（vermagic）也相同，内核不会拒绝为另一个内核编译的模块；而不同内核的数据结构布局可能不同，装错会破坏内存。所以按 `uname -v` 选包，装载前再核对一次。

## 2. 编译

需要 x86-64 Linux、bash、GNU make 和 RK1 SDK（`rk1-sdk-20261128-0245`）中的交叉编译器。包内的 `fixdep`、`modpost` 为静态链接，不依赖电脑上的 C 库版本。编译包和驱动源码放在不含空格的路径下。

```bash
tar -xJf rk1-module-kit-5.10.0-rk1-rt62-20261218-0335.tar.xz
source ~/rk1-sdk-20261128-0245-linux-x86_64/environment-setup.sh
cp -r rk1-module-kit-5.10.0-rk1-rt62-20261218-0335/example/rk1_hello ~/rk1_hello
rk1-module-kit-5.10.0-rk1-rt62-20261218-0335/build-module.sh ~/rk1_hello          # 得到 ~/rk1_hello/rk1_hello.ko
```

驱动目录中要有 `Kbuild` 或 `Makefile`，写明 `obj-m := 模块名.o`。`build-module.sh` 先核对编译器与内核所用的是否相同，再执行 `make -C <编译包>/kernel M=<驱动目录> ARCH=arm64 CROSS_COMPILE=$CROSS_COMPILE modules`；编译包只被读取，产物都写在驱动目录中。详细说明见各包内的 `README.md`。

## 3. 上板

```bash
uname -v             # 与所用编译包的 uname -v 完全相同
insmod rk1_hello.ko
dmesg | tail -n 1    # rk1_hello: loaded into 5.10.0-rk1-rt62 <uname -v>
rmmod rk1_hello
```

重新烧写会替换根分区，驱动文件请存放在 `/data`。

## 4. 包内文件

| 路径 | 内容 |
|---|---|
| `kernel/` | 已配置、已准备好的内核树：`.config`、`Module.symvers`、内核头文件、生成的头文件、模块链接脚本、kbuild 脚本，以及静态链接的 `fixdep`、`modpost` |
| `build-module.sh` | 编译脚本，先核对编译器和路径 |
| `example/rk1_hello/` | 最小示例模块 |
| `README.md`、`KIT.json` | 使用说明；对应的内核标识和摘要 |

本目录的 `kits.json` 列出每个包对应的内核标识、内核 `Image` 摘要和使用它的系统批次，`SHA256SUMS` 为全部文件的校验值。

## 5. 已做的检查

每个包解开后设为只读，用与内核相同的编译器（`aarch64-openeuler-linux-gnu-gcc (crosstool-NG 1.26.0) 12.3.1 20230508`，RK1 SDK 中的就是这一版）分别编译示例模块 `rk1_hello` 和实时性测试台的测量模块 `rk1_rtbench`，再在原来的完整内核构建树中编译同样的源码，去掉调试信息后比较：

| 编译包 | `rk1_hello` 与完整内核树的结果 | `rk1_rtbench` |
|---|---|---|
| `rk1-module-kit-5.10.0-rk1-rt62-20261218-0335` | 通过 | 与测试台 1.5.0 随附的 `rk1_rtbench-20261218-0335.ko` 逐字节相同 |
| `rk1-module-kit-5.10.0-rk1-rt62-20261208-0802` | 通过 | 与测试台 1.5.0 随附的 `rk1_rtbench-20261208-0802.ko` 逐字节相同 |
| `rk1-module-kit-5.10.0-rk1-rt62-20261206-0954` | 通过 | 与测试台 1.5.0 随附的 `rk1_rtbench-20261206-0954.ko` 逐字节相同 |

两种模块的 vermagic 都是 `5.10.0-rk1-rt62 SMP preempt_rt mod_unload aarch64`；编译过程没有改动包内任何文件；`fixdep`、`modpost` 为静态链接；包内不含构建电脑的路径。记录见 `validation/`。

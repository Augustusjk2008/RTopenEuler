# 在开发电脑上为 RK1 编译 C/C++ 程序

**文档目的**　让开发人员在电脑上编译一个程序，复制到 RK1 后能用板上已有的系统库运行。文末给出从冻结材料重新制作 SDK 的命令。

**适用读者**　开发 RK1 应用的 C/C++ 工程师，以及维护工具版本和离线安装包的构建人员。

**主要内容**　为批次 `20261228-1644` 安装 SDK、编译 C/C++ 程序、接入健康服务、重建 SDK 和编译内核驱动。

## 1. 在哪里解压

编译器运行在 **x86-64 Linux** 上，产生供 **64 位 ARM（AArch64）的 RK1** 执行的文件。Windows x86-64 开发机可以使用 WSL2 的 Ubuntu，在 Ubuntu 的 Bash 终端操作。用 Linux 的 `tar` 解压到自己的 Linux 主目录，保留工具需要的软链接和执行权限。Windows 上的 USB 烧写工具用于更新整板系统。日常开发可以只传新编译的应用文件。关于 Windows 与 Linux 文件位置的区别，可参阅微软的说明。[WSL 文件存储说明](https://learn.microsoft.com/zh-cn/windows/wsl/filesystems)

进入存放 SDK 压缩包和 `SHA256SUMS` 的目录，执行下面的命令。后续新开 Bash 终端时，再执行最后一行即可。使用成品 SDK 编译应用不需要 Docker 或管理员权限。

```bash
sdk=rk1-sdk-20261228-1644-linux-x86_64
sha256sum -c --ignore-missing SHA256SUMS
tar -xJf "$sdk.tar.xz" -C "$HOME"
source "$HOME/$sdk/environment-setup.sh"
```

## 2. 编译一个程序并确认目标架构

在自己的工作目录执行。`CC`、`CXX` 分别是刚选好的 C 和 C++ 编译器。`-print-sysroot` 显示 SDK 在哪里找 RK1 的头文件和库，这个目录称为 **sysroot**。下面的 C++ 示例启动一个线程并访问文件系统，两项都会用到板上的运行库。

```bash
"$CC" -dumpmachine
"$CC" -print-sysroot
"$CC" -O2 "$RK1_SDK_ROOT/examples/hello.c" -o hello-c
"$CXX" -std=c++17 -O2 -pthread "$RK1_SDK_ROOT/examples/hello.cpp" -o hello-cxx
"$READELF" -hW hello-cxx
"$READELF" -lW hello-cxx | grep interpreter
```

目标应为 `aarch64-openeuler-linux-gnu`，文件头里的 Machine 为 `AArch64`，程序加载器为 `/lib/ld-linux-aarch64.so.1`。将 `hello-c` 和 `hello-cxx` 复制到 RK1 上有执行权限的目录。运行 `./hello-c` 预期显示 `RK1 C: glibc 2.34`，运行 `./hello-cxx` 预期显示 `RK1 C++17: thread and filesystem OK`。

已有 CMake 工程可指定随包的工具链文件。以下命令用 SDK 自带的小工程生成同样的两个程序。CMake 和 make 是开发电脑上的工具。工具链文件负责让 CMake 查找目标板的头文件和库。[CMake 交叉编译手册](https://cmake.org/cmake/help/latest/manual/cmake-toolchains.7.html)

```bash
cmake -S "$RK1_SDK_ROOT/examples" -B build-rk1 \
  -DCMAKE_TOOLCHAIN_FILE="$RK1_SDK_ROOT/rk1-toolchain.cmake"
cmake --build build-rk1
```

也可以把代码编成共享库（`.so`），再让程序链接它。GCC 12 生成的原子操作会调用 `__aarch64_ldadd4_acq_rel` 这类辅助函数，它们只在编译器自带的静态库 `libgcc.a` 里。SDK 的 `libgcc_s.so` 是一个链接脚本，链接共享库时会把板上的 `libgcc_s.so.1` 和 `libgcc.a` 一起交给链接器，所需函数直接编进 `.so`。加上 `-Wl,-z,defs` 可以在电脑上就发现缺少的符号。

```bash
"$CXX" -std=c++17 -O2 -fPIC -shared -Wl,-z,defs mylib.cpp -o libmylib.so
"$CXX" -std=c++17 -O2 main.cpp -L. -lmylib -o main
```

## 3. SDK 中的库如何与镜像对应

| 用途 | SDK 使用的版本和 RK1 上的条件 |
|---|---|
| 编译和链接 | Linux 版交叉 GCC/G++ 12.3.1、GNU binutils 2.41。编译器本身在电脑上运行。 |
| C、POSIX 线程 | 使用 SP3 AArch64 的 glibc 2.34 运行库、开发头文件、启动对象和 Linux 用户接口头文件。与板上的 glibc 版本相同。 |
| C++ | 标准库的头文件和链接库取自 SP3 的 `libstdc++` 10.3.1-49，板上 `libstdc++.so.6` 提供到 `GLIBCXX_3.4.28`。可用的标准库功能取决于这套头文件和库。 |
| zlib、PNG | SDK 带匹配的头文件和链接库。轻量镜像已有 zlib 1.2.11 和 libpng 1.6.38，可用 `-lpng -lz` 链接。 |
| JPEG/TurboJPEG | SDK 带 2.1.1 的头文件和库。使用 `-ljpeg` 或 `-lturbojpeg` 的程序，需要在目标板上安装原交付的 `rootfs/image-offline.tar.xz`。在板上解开后运行 `bash image/install.sh`。 |

原始交叉工具链附带 glibc 2.38 和提供到 `GLIBCXX_3.4.30` 的 C++ 库。这些库能让编译成功，却可能让板端报“找不到 GLIBC 或 GLIBCXX 版本”。本 SDK 将默认搜索路径指向 SP3 开发文件，使程序使用 SP3 的线程头文件，并把默认动态加载器设置为板上实际存在的 `/lib/ld-linux-aarch64.so.1`。编译和运行程序时都能按板上的版本核对。`pkg-config` 读取的也是 SDK 内的库描述，例如 `pkg-config --modversion libpng`。自行添加第三方库时，把同版本 AArch64 开发文件放入 SDK，并确认板上装有该库的运行包。[GCC 的 sysroot 选项](https://gcc.gnu.org/onlinedocs/gcc/Directory-Options.html)

## 4. 让健康服务看护应用

SDK 带健康服务 0.2.1 的客户端库：`rk1/uav_health.h`、`rk1/uav_health_protocol.h`、`libRK1_UAV_Health.so` 和 CMake 包 `RK1UAVHealth`，都在 sysroot 的 `usr/local` 下。接口、约定和一个完整的例子见安装包 `rk1-uav-health-0.2.1-rk1-aarch64.tar.gz` 里的 `README.md`。批次 `20261228-1644` 的镜像预装了服务和库，其他镜像用这个安装包安装。

```bash
"$CC" -O2 app.c -I"$RK1_SYSROOT/usr/local/include" -lRK1_UAV_Health -o app
```

CMake 工程在 `CMakeLists.txt` 里写下面两行，配置时照常指定 `rk1-toolchain.cmake`：

```cmake
find_package(RK1UAVHealth 0.2 REQUIRED)
target_link_libraries(app PRIVATE RK1::UAVHealth)
```

## 5. 如何从原材料构建 SDK

在项目仓库根目录、x86-64 Linux 上运行。需要 Python 3.11+、Docker、GNU tar、xz、zstd 和足够的临时磁盘空间。允许从官方镜像源补取开发包时还需要 curl。原交付目录 `deliverables/rk1-oe2203sp3-rt62/20261128-0245/` 提供编译器归档、已签名的运行库 RPM、SP3 构建容器和公钥。`tools/rk1-sdk/sdk.lock.tsv` 逐项记录所用 RPM 的完整版本、来源、字节数和 SHA-256。

在线构建会使用已经归档的 RPM，从锁定的 openEuler SP3 来源补齐缺少的开发包。传入一个尚不存在的输出目录。

```bash
python3 tools/build_rk1_sdk.py "$PWD/tmp/rk1-sdk-build"
```

若要全程离线，在同一工作区中解开随交付的 `rk1-sdk-extra-devel-rpms.tar.xz`。它补齐 C++、zlib、PNG、JPEG 和 TurboJPEG 五个开发 RPM。再把解压目录传给构建脚本。

```bash
inputs=$(mktemp -d)
tar -xJf "$PWD/deliverables/rk1-oe2203sp3-rt62/20261128-0245-sdk2/rk1-sdk-extra-devel-rpms.tar.xz" -C "$inputs"
python3 tools/build_rk1_sdk.py --offline --rpm-cache "$inputs/rpms" \
  "$PWD/tmp/rk1-sdk-offline-build"
```

脚本先核对原始工具链和各 RPM 的 SHA-256，再用 SP3 公钥逐包验签。它从这些包提取头文件、链接文件、动态加载器和许可证，组合出目标 sysroot，再用新 SDK 编译 C、C++ 示例并核对架构及解释器。它还以 `-Wl,-z,defs` 链接一个使用原子操作的共享库，并让一个程序链接这个库，确认共享库不会留下缺失的辅助函数。输出含可解压使用的 SDK、额外开发包、版本清单、验签记录和 `SHA256SUMS`。全部构建步骤都在开发电脑上完成。

最后加入健康服务的客户端库。脚本需要 CMake 3.13 或更新版本。下例使用在线构建的目录，离线构建时将最后一行的目录改为 `"$PWD/tmp/rk1-sdk-offline-build"`。省略 `--base` 时使用仓库中已归档的 `20261128-0245-sdk2`。

```bash
python3 tools/build_rk1_health_sdk.py \
  deliverables/rk1-oe2203sp3-rt62/20261228-1644-uavhealth1/rk1-uav-health-0.2.1-rk1-aarch64.tar.gz 20261228-1644 "$PWD/tmp/rk1-health-sdk" \
  --base "$PWD/tmp/rk1-sdk-build"
```

## 如果要编译内核驱动

批次 `20261228-1644` 对应的驱动模块编译包和内核版本串见仓库的 `deliverables/rk1-oe2203sp3-rt62/20261228-1644/validation/modkit.json`。请先核对板上的 `uname -v` 与记录中的 `uts_version` 完全一致。

应用看到的 `linux/*.h` 只提供用户接口。编译外部驱动（`.ko`）要用与板上内核完全对应的驱动模块编译包：每个内核一个包，含已配置的内核头文件、`.config`、`Module.symvers`、模块链接脚本和静态链接的 `fixdep`、`modpost`，不需要内核源码树，也不必重新编译内核。编译包放在交付目录的 `<批次>-modkit1` 中：`20261225-2000-modkit1` 是 `20261225-2000` 所用内核的包，`20261222-0355-modkit1` 含此前三个内核的包。各目录的 `README.md` 按 `uname -v` 列出每个包对应的系统批次。

所有 RK1 内核的 `uname -r` 都是 `5.10.0-rk1-rt62`，模块版本标识（vermagic）也相同，内核不会拒绝为另一个内核编译的模块；而不同内核的数据结构布局可能不同，装错会破坏内存。所以先在板上运行 `uname -v`，选 `uname -v` 完全相同的包，装载前再核对一次。`20261225-2000` 的内核打开了 jump label，许多数据结构的布局与此前的内核不同：为此前的内核编译的驱动仍能装载，但会破坏内存，必须用新的编译包重新编译。

在已加载 SDK 环境的终端中，以 `20261225-2000` 所用的内核为例：

```bash
tar -xJf rk1-module-kit-5.10.0-rk1-rt62-20261225-0700-o2-jump-label.tar.xz
rk1-module-kit-5.10.0-rk1-rt62-20261225-0700-o2-jump-label/build-module.sh "$MODULE_DIR"
```

`MODULE_DIR` 是含有 `Kbuild` 或 `Makefile`（`obj-m := 模块名.o`）的驱动目录。`build-module.sh` 先核对 SDK 的编译器与内核所用的是否相同，再执行 `make -C <编译包>/kernel M="$MODULE_DIR" ARCH=arm64 CROSS_COMPILE="$CROSS_COMPILE" modules`，产物写在驱动目录中，编译包只被读取。内核的构建脚本会按空格拆分部分路径，编译包和驱动目录都要放在不含空格的路径下。包内的 `example/rk1_hello` 是最小示例。

新内核的编译包由批次构建脚本 `tools/build_rk1_batch.sh` 的 `modkit` 步骤生成，也可以用 `tools/build_rk1_modkit.py 输出目录 KSRC KOUT …` 从内核构建树单独生成。

## 这版怎样验证

构建脚本把成品解压到新目录，用命令行和 CMake 编译使用健康服务客户端库的 C 和 C++ 程序，核对架构和依赖，并确认其余文件与 `20261128-0245-sdk2` 相同。编译器和系统库的验证沿用那一版：

在 x86-64 Ubuntu 24.04 上把成品解压到另一个目录，用 GCC/G++ 和 CMake 3.28 分别编译了示例，并用 `-Wl,-z,defs` 编译了使用原子操作的共享库。在本批轻量镜像根文件系统的临时副本里，用 QEMU 运行生成的 ARM 程序，C 程序报告 glibc 2.34，C++17 线程、文件系统和异常处理测试通过。PNG/zlib 在基础副本运行，通过 JPEG/TurboJPEG 测试的副本另装了与图像扩展包相同的库。还用配套内核编译了一个外部模块，`vermagic` 为 `5.10.0-rk1-rt62 SMP preempt_rt mod_unload aarch64`。涉及真实传感器、GPIO、时序或实时延迟的程序需另在板上测试。

## 变更记录

- 2026-11-28　首次整理 RK1 用户态交叉开发 SDK，固定 SP3 的 C/C++ 与图像库版本，补充成品用法、离线重建方法及外部模块所需材料。
- 2026-11-30　发布 `20261128-0245-sdk2`。`sdk1` 的 `libgcc_s.so` 是指向 `libgcc_s.so.1` 的软链接，链接共享库时找不到 `libgcc.a` 里的原子操作辅助函数：带 `-z defs` 时直接报错，否则程序链接该库时报 “hidden symbol `__aarch64_ldadd8_acq_rel` … is referenced by DSO”。`sdk2` 改回工具链原有的链接脚本，构建脚本增加共享库检查，编译可执行程序的结果不变。已解开的 `sdk1` 可在加载环境后执行 `printf '/* GNU ld script\n   Use the shared library, but some functions are only in\n   the static library.  */\nGROUP ( libgcc_s.so.1 -lgcc )\n' > "$RK1_SYSROOT/usr/lib64/libgcc_s.so.new" && mv "$RK1_SYSROOT/usr/lib64/libgcc_s.so.new" "$RK1_SYSROOT/usr/lib64/libgcc_s.so"`，效果相同。
- 2026-12-22　编译内核驱动改用每个内核一个的驱动模块编译包（`<批次>-modkit1`），不再需要内核构建目录；去掉文首的部门分工。
- 2026-12-25　增加 `20261225-2000` 所用内核的编译包；说明为此前的内核编译的驱动要重新编译。
- 2026-12-28　加入健康服务 0.2.1 的头文件、客户端库和 CMake 包（批次 `20261228-1644`）。

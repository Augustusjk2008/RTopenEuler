## 目标

以 [RK3588 对外设备树接口表](/home/jiangkai/apps/agents/general-guotaihaitong/board-input/RK3588对外设备树接口表_最终版.xlsx) 为最终硬件接口依据，以 EVB7 DTS 作为节点结构、驱动写法和 SoC 资源的参考，完成当前 openEuler 5.10 内核中的 EVB7 Linux 设备树适配。

第一阶段只解决：

- Excel 接口到 Linux DTS 的映射；
- 当前内核与 EVB7 DTS 的版本兼容；
- 设备树编译和静态一致性验证；
- 为后续 openEuler 启动准备可用的 EVB7 Linux DTB。

第一阶段暂不承诺完成：

- EVB7 专用 DDR/TPL/U-Boot 最终集成；
- eMMC 烧写和量产 `update.img`；
- 所有外设的实机功能验证；
- 电源时序、PHY 延时、摄像头时钟等必须依赖原理图或实测的最终确认。

## 已确认的约束

- Excel 黄色单元格是最终接口真值，共 213 个黄色信号。
- Excel 与 DTS 冲突时，Excel 的 pin、mux、接口归属和业务用途优先。
- `board-input/evb7/rk3588-evb7-v11-linux.dts` 是 openEuler 应使用的 Linux 入口 DTS。
- `board-input/evb7/rk3588_evb7.dts` 包含 SylixOS/Android 专用 bootargs 和 bootdisk，不作为 openEuler 入口。
- 目标芯片按普通 RK3588 处理，不引入 `board-input/evb7/rk3588j.dtsi` 的 RK3588J 限频覆盖。
- 现有 `openEuler-RK3588-kernel` 是较旧的 5.10 Rockchip 内核，不能直接覆盖为 EVB7 压缩包中的新版本 SoC DTS。
- 当前 openEuler 工程的 RT 补丁、内核配置和 rootfs 流程继续复用。

## 并行审计要求

执行时必须先检查 TCB 集群状态，然后使用 tcb-cluster 并行启动以下三个只读任务。每个任务使用当前执行会话的 `run_id`，不允许修改同一文件。

### 任务一：Excel 接口审计

对比：

- Excel 黄色信号；
- `board-input/evb7/rk3588-evb7-v11-linux.dts`；
- `board-input/evb7/rk3588_evb7.dts`；
- `board-input/evb7/rk3588-evb7-v11.dtsi`；
- `board-input/evb7/rk3588-evb7-v11-imx415.dtsi`；
- 当前 Firefly DTS。

输出逐类映射矩阵：

- 网口；
- UART；
- SPI；
- I2C；
- CAN；
- eMMC/SD；
- SARADC；
- GPIO；
- PWM；
- USB；
- HDMI RX/TX；
- PCIe；
- MIPI。

矩阵必须包含：

- Excel 要求的 mux；
- EVB7 DTS 当前 mux；
- 当前 openEuler kernel 可用的 pinctrl label；
- 目标节点；
- 目标状态；
- 冲突原因；
- 是否启用；
- 是否需要原理图确认。

### 任务二：内核版本兼容审计

比较：

- `board-input/evb7/rk3588.dtsi`
- `board-input/evb7/rk3588s.dtsi`
- `board-input/evb7/rk3588s-pinctrl.dtsi`
- `board-input/evb7/rk3588-vccio3-pinctrl.dtsi`
- 当前 `openEuler-RK3588-kernel/arch/arm64/boot/dts/rockchip/` 对应文件。

重点识别：

- 缺失的 label；
- 新增或删除的节点；
- 新增的 dt-binding 宏；
- DMC/OPP/电源域差异；
- EVB7 DTS 在当前内核上的最小兼容修改。

已知编译问题 `SYS_STATUS_VIDEO_SVEP` 必须单独处理：

- 优先使用当前内核已有的 system-status 定义；
- 不直接把新 SoC DTS 或新头文件整份覆盖进旧内核；
- 如果该状态在当前 5.10 驱动中没有对应语义，应删除或降级该条目，并在兼容记录中说明；
- 只有确认语义一致时，才回移缺失宏。

### 任务三：构建流程审计

检查：

- `openeuler-sbc-sig/scripts/build_boot.sh`
- `openeuler-sbc-sig/scripts/build.sh`
- `openeuler-sbc-sig/scripts/gen_image.sh`
- `openeuler-sbc-sig/scripts/boards/firefly-itx-3588j.conf`
- `openeuler-sbc-sig/scripts/bin/u-boot/firefly-rk3588/`
- `board-input/evb7-image-unpacked/`

确认第一阶段需要的最小构建入口：

- DTB 名称；
- kernel DTS Makefile 目标；
- Linux bootargs；
- 是否可以只生成 DTB/boot 文件；
- 哪些 U-Boot 文件暂时只能作为参考；
- 哪些文件必须留到第二阶段处理。

主 agent 必须等待并轮询三个任务全部完成后，再合并审计结果。

## 设备树实现步骤

### 1. 建立 EVB7 Linux 专用文件

在当前 kernel 的 Rockchip DTS 目录新增板级文件，建议使用独立名称，避免覆盖压缩包原文件：

- `openEuler-RK3588-kernel/arch/arm64/boot/dts/rockchip/rk3588-evb7-openEuler.dts`
- `openEuler-RK3588-kernel/arch/arm64/boot/dts/rockchip/rk3588-evb7-openEuler.dtsi`

入口 DTS 使用：

```dts
#include "rk3588-evb7-openEuler.dtsi"
#include "rk3588-linux.dtsi"
```

入口中设置：

```dts
model = "RK3588 EVB7 openEuler";
compatible = "rockchip,rk3588-evb7", "rockchip,rk3588";
```

不要直接使用 SylixOS 入口中的：

- `chosen.bootargs`；
- `bootdisk` UUID；
- SylixOS 文件系统参数；
- Android 专用内容。

### 2. 选择 SoC 基础文件

使用当前 openEuler kernel 已有的：

- `rk3588.dtsi`
- `rk3588s.dtsi`
- `rk3588s-pinctrl.dtsi`
- `rk3588-vccio3-pinctrl.dtsi`

只从 EVB7 压缩包移植板级节点和必要兼容定义，不整体替换当前 SoC 文件。

必须保留普通 RK3588 的 OPP 逻辑，不引入：

```dts
#include "rk3588j.dtsi"
```

### 3. 按 Excel 生成接口映射

以接口矩阵为唯一修改清单。

必须优先处理的已知问题：

- UART3 按 Excel 选择 M2，不沿用 Sylix DTS 的 M0；
- CAN1 按 Excel 选择 M1，不沿用 EVB7 的 M0；
- GMAC0、GMAC1 按 Excel 的 Linux 业务需求核对；
- HDMI TX0 按 Excel 打开；
- HDMI RX 按 Excel 打开并补 HPD/CEC/检测 GPIO；
- PCIe 3.0 x4 按 Excel 打开 `pcie30phy` 和 `pcie3x4`；
- MIPI 按 Excel 的 CSI0 lane 定义补齐 DPHY、CSI、RKCIF 和 sensor endpoint；
- USB Type-C 的 PHY、role switch、PD 控制器和 VBUS 电源分开处理；
- eMMC 明确绑定控制器和 pinctrl；
- SD 是否启用由 Excel 的所属系统和第一阶段 Linux 目标决定；
- `SDMMC_DET_L` 的极性必须按 Excel/硬件定义确认，不能只按节点名字猜测；
- 黄色 GPIO 如果没有 Linux 外设消费者，则保持可用 GPIO，不能被 EVB7 Wi-Fi、蓝牙、PCIe、MIPI、电源节点抢占。

### 4. 处理业务归属

Excel 中标记为 Linux 的接口，第一阶段 Linux DTB 默认启用或完成可启用描述。

Excel 中标记为 SylixOS 的接口：

- 不强行加入 Linux 外设驱动；
- 如果需要保留为可用 GPIO 或 pinmux，写入矩阵；
- 默认不启用会抢占 Linux 业务 pin 的节点；
- 在文档中记录“物理存在、Linux 默认未启用”的原因。

### 5. 加入 DTB 编译入口

修改临时或正式 kernel DTS Makefile：

```make
dtb-$(CONFIG_ARCH_ROCKCHIP) += rk3588-evb7-openEuler.dtb
```

不要在第一阶段修改通用 `rk3588.dtsi` 的板级行为来兼容 EVB7。

## openEuler 构建接入

第一阶段增加一个独立板型配置，例如：

`openeuler-sbc-sig/scripts/boards/evb7-openEuler.conf`

配置至少包含：

- `dtb_name=rk3588-evb7-openEuler`
- `platform=rockchip`
- `soc_name=rk3588`
- `arch=arm64`
- `bootmode=extlinux`
- `part_table=gpt`
- `boot_size=256`

`local_uboot_dir` 暂不把 SylixOS `uboot.img` 直接伪装成当前脚本需要的 `idbloader.img/u-boot.itb`。

第一阶段只要求：

- kernel Image 编译；
- EVB7 Linux DTB 编译；
- boot 目录中生成 Image、initrd、EVB7 DTB、extlinux.conf；
- rootfs 继续使用现有 openEuler rootfs 流程；
- 固件覆盖使用 AP6398S 目录；
- 不生成最终可烧写 `update.img`。

## 验证步骤

### 静态验证

执行：

- 黄色信号数量校验，预期 213；
- Excel 与接口矩阵逐项校验；
- pinmux 重复占用检查；
- `git diff --check`；
- 检查普通 RK3588 未引入 `rk3588j.dtsi`；
- 检查 SylixOS bootargs 未进入 Linux DTS；
- 检查 rootfs、bootargs、DTB 名称一致。

### 设备树编译验证

优先使用：

```bash
make ARCH=arm64 openeuler_rk3588_defconfig
make ARCH=arm64 rk3588-evb7-openEuler.dtb
```

如果构建环境缺少 Kconfig 依赖，使用等价的预处理和 DTC 流程验证：

```bash
cpp -nostdinc -undef -D__DTS__ \
  -I include \
  -I arch/arm64/boot/dts \
  -I arch/arm64/boot/dts/rockchip \
  -I scripts/dtc/include-prefixes \
  arch/arm64/boot/dts/rockchip/rk3588-evb7-openEuler.dts \
  > /tmp/rk3588-evb7-openEuler.pre.dts

dtc -@ -I dts -O dtb \
  -o /tmp/rk3588-evb7-openEuler.dtb \
  /tmp/rk3588-evb7-openEuler.pre.dts
```

编译失败时必须记录：

- 文件；
- 行号；
- 缺失 label 或宏；
- 采用的兼容处理；
- 是否影响运行时功能。

### DTB 内容验证

使用 `fdtdump` 或 `fdtget` 检查：

- `compatible`；
- `model`；
- GMAC0/1；
- UART；
- SPI/I2C/CAN；
- eMMC/SD；
- USB；
- HDMI；
- PCIe；
- MIPI；
- `status`；
- `pinctrl-0`；
- reset/power GPIO；
- AP6398S Wi‑Fi/蓝牙节点。

检查结果必须能反向对应到接口矩阵。

## 第一阶段交付物

- `rk3588-evb7-openEuler.dts`
- `rk3588-evb7-openEuler.dtsi`
- DTS Makefile 条目
- `evb7-openEuler.conf`
- Excel 到 DTS 的接口矩阵
- 当前 5.10 内核兼容性记录
- 编译生成的 EVB7 Linux DTB
- boot 目录验证结果
- 未解决问题清单，特别标记：
  - 需要原理图确认；
  - 需要 U-Boot/DDR 确认；
  - 需要实机验证；
  - 暂时按 Excel 推断。

## 验收标准

第一阶段完成的判断标准：

1. Excel 213 个黄色信号均有映射结论；
2. Excel 与 DTS 冲突时，最终 DTS 采用 Excel 的 mux 和业务归属；
3. EVB7 Linux DTS 能在当前 openEuler kernel 基础上编译，或所有阻塞点都有明确兼容补丁方案；
4. 不覆盖当前通用 RK3588 SoC DTS；
5. 不引入 RK3588J 专用 OPP 限频；
6. 不把 SylixOS bootargs、分区定义或 SylixOS 文件系统带入 openEuler；
7. EVB7 Linux DTB 能生成并通过 `fdtdump/fdtget` 检查；
8. 生成的 boot 配置指向 EVB7 DTB；
9. 所有未决的 DDR、PMIC、PHY、电源和启动介质问题被单独列出；
10. 第一阶段结束时不宣称已经可以量产烧写，第二阶段再处理 EVB7 loader/U-Boot、GPT/update.img 和实机验证。

# EVB7 Excel 到 Linux DTS 接口矩阵

来源：`board-input/RK3588对外设备树接口表_最终版.xlsx`；黄色单元格按 RGB `FFFFFF00` 识别，共 **213** 个（验收预期 213）。
目标实现：`openEuler-RK3588-kernel/arch/arm64/boot/dts/rockchip/rk3588-evb7-openEuler.dts` 与 `.dtsi`。

`Excel mux` 是最终硬件真值；`EVB7 源 mux` 来自 `board-input/evb7/rk3588_evb7.dts`、`rk3588-evb7-v11.dtsi`、`rk3588-evb7-v11-imx415.dtsi`；`kernel label` 是当前 openEuler 5.10 内核的 pinctrl label。SylixOS 所属接口保留 mux 和控制器映射但默认 disabled；UART2 仅作为 Linux early-console 例外。

## 分类计数

| 分类 | 黄色信号数 |
| --- | ---: |
| 网口 | 32 |
| UART | 20 |
| SPI | 10 |
| I2C | 8 |
| PWM | 6 |
| CAN | 4 |
| eMMC | 12 |
| SD | 7 |
| SARADC | 7 |
| GPIO | 20 |
| USB | 28 |
| HDMI_RX | 13 |
| HDMI_TX | 13 |
| PCIe | 20 |
| MIPI | 13 |

## 逐信号矩阵

| 类别 | Excel 信号 | 3588 pin | 所属系统 | Excel mux | EVB7 源 mux | 当前 kernel pinctrl label | 目标节点 | 目标状态 | 冲突/兼容结论 | Linux 决策 | 原理图确认 | Excel 单元格 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 网口 | GMAC0_RXD0 | AD32 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac0_rx_bus2 / gmac0_rgmii_bus | &gmac0 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B2 |
| 网口 | GMAC0_RXD1 | AD31 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac0_rx_bus2 / gmac0_rgmii_bus | &gmac0 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B3 |
| 网口 | GMAC0_RXD2 | AC32 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac0_rx_bus2 / gmac0_rgmii_bus | &gmac0 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B4 |
| 网口 | GMAC0_RXD3 | AC31 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac0_rx_bus2 / gmac0_rgmii_bus | &gmac0 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B5 |
| 网口 | GMAC0_TXD0 | AD33 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac0_tx_bus2 / gmac0_rgmii_bus | &gmac0 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B6 |
| 网口 | GMAC0_TXD1 | AD34 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac0_tx_bus2 / gmac0_rgmii_bus | &gmac0 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B7 |
| 网口 | GMAC0_TXD2 | AC33 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac0_tx_bus2 / gmac0_rgmii_bus | &gmac0 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B8 |
| 网口 | GMAC0_TXD3 | AC34 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac0_tx_bus2 / gmac0_rgmii_bus | &gmac0 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B9 |
| 网口 | GMAC0_RXDV_CRS | AE31 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac0_rx_bus2 / gmac0_rgmii_bus | &gmac0 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B10 |
| 网口 | GMAC0_RXCLK | AE32 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac0_rgmii_clk | &gmac0 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B11 |
| 网口 | GMAC0_TXEN | AE34 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac0_tx_bus2 / gmac0_rgmii_bus | &gmac0 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B12 |
| 网口 | GMAC0_TXCLK | AE33 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac0_rgmii_clk | &gmac0 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B13 |
| 网口 | GMAC0_MDIO | AB33 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac0_miim | &gmac0 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B14 |
| 网口 | GMAC0_MDC | AB34 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac0_miim | &gmac0 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B15 |
| 网口 | GMAC0_MCLKINOUT | AF34 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac0_clkinout | &gmac0 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B16 |
| 网口 | GMAC0_RSTn | AJ24 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | reset GPIO (no pinctrl label) | &gmac0 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B17 |
| 网口 | GMAC1_RXD0 | AG29 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac1_rx_bus2 / gmac1_rgmii_bus | &gmac1 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B18 |
| 网口 | GMAC1_RXD1 | AG28 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac1_rx_bus2 / gmac1_rgmii_bus | &gmac1 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B19 |
| 网口 | GMAC1_RXD2 | AD27 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac1_rx_bus2 / gmac1_rgmii_bus | &gmac1 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B20 |
| 网口 | GMAC1_RXD3 | AE27 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac1_rx_bus2 / gmac1_rgmii_bus | &gmac1 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B21 |
| 网口 | GMAC1_TXD0 | AC28 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac1_tx_bus2 / gmac1_rgmii_bus | &gmac1 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B22 |
| 网口 | GMAC1_TXD1 | AC29 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac1_tx_bus2 / gmac1_rgmii_bus | &gmac1 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B23 |
| 网口 | GMAC1_TXD2 | AA29 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac1_tx_bus2 / gmac1_rgmii_bus | &gmac1 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B24 |
| 网口 | GMAC1_TXD3 | AA30 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac1_tx_bus2 / gmac1_rgmii_bus | &gmac1 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B25 |
| 网口 | GMAC1_RXDV_CRS | AH29 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac1_rx_bus2 / gmac1_rgmii_bus | &gmac1 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B26 |
| 网口 | GMAC1_RXCLK | AH30 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac1_rgmii_clk | &gmac1 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B27 |
| 网口 | GMAC1_TXEN | AD29 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac1_tx_bus2 / gmac1_rgmii_bus | &gmac1 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B28 |
| 网口 | GMAC1_TXCLK | AD28 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac1_rgmii_clk | &gmac1 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B29 |
| 网口 | GMAC1_MDIO | Y30 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac1_miim | &gmac1 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B30 |
| 网口 | GMAC1_MDC | Y31 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac1_miim | &gmac1 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B31 |
| 网口 | GMAC1_MCLKINOUT | AE29 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | gmac1_clkinout | &gmac1 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B32 |
| 网口 | GMAC1_RSTn | AA28 | Linux | — | GMAC0 未配置；GMAC1 rgmii-rxid | reset GPIO (no pinctrl label) | &gmac1 | okay | EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义 | 是 | 是（PHY 地址、reset、delay） | B33 |
| UART | UART0_TX_M2 | AL29 | SylixOS | M2 | M2 | uart0m2_xfer | &uart0 | disabled | UART3 的 EVB7 源文件为 M0，与 Excel M2 冲突；其余 mux 与 Excel 一致 | UART2 为 Linux 调试例外；其余否（SylixOS） | 否（mux）；是（外设归属） | C34 |
| UART | UART0_RX_M2 | AL28 | SylixOS | M2 | M2 | uart0m2_xfer | &uart0 | disabled | UART3 的 EVB7 源文件为 M0，与 Excel M2 冲突；其余 mux 与 Excel 一致 | UART2 为 Linux 调试例外；其余否（SylixOS） | 否（mux）；是（外设归属） | C35 |
| UART | UART1_TX_M1 | E26 | SylixOS | M1 | M1 | uart1m1_xfer | &uart1 | disabled | UART3 的 EVB7 源文件为 M0，与 Excel M2 冲突；其余 mux 与 Excel 一致 | UART2 为 Linux 调试例外；其余否（SylixOS） | 否（mux）；是（外设归属） | C36 |
| UART | UART1_RX_M1 | E27 | SylixOS | M1 | M1 | uart1m1_xfer | &uart1 | disabled | UART3 的 EVB7 源文件为 M0，与 Excel M2 冲突；其余 mux 与 Excel 一致 | UART2 为 Linux 调试例外；其余否（SylixOS） | 否（mux）；是（外设归属） | C37 |
| UART | UART2_TX_M0 | P29 | SylixOS | M0 | M0 | uart2m0_xfer | &uart2 | okay (debug) | UART3 的 EVB7 源文件为 M0，与 Excel M2 冲突；其余 mux 与 Excel 一致 | UART2 为 Linux 调试例外；其余否（SylixOS） | 否（mux）；是（外设归属） | C38 |
| UART | UART2_RX_M0 | R29 | SylixOS | M0 | M0 | uart2m0_xfer | &uart2 | okay (debug) | UART3 的 EVB7 源文件为 M0，与 Excel M2 冲突；其余 mux 与 Excel 一致 | UART2 为 Linux 调试例外；其余否（SylixOS） | 否（mux）；是（外设归属） | C39 |
| UART | UART3_TX_M2 | AK27 | SylixOS | M2 | M0 | uart3m2_xfer | &uart3 | disabled | UART3 的 EVB7 源文件为 M0，与 Excel M2 冲突；其余 mux 与 Excel 一致 | UART2 为 Linux 调试例外；其余否（SylixOS） | 否（mux）；是（外设归属） | C40 |
| UART | UART3_RX_M2 | AL27 | SylixOS | M2 | M0 | uart3m2_xfer | &uart3 | disabled | UART3 的 EVB7 源文件为 M0，与 Excel M2 冲突；其余 mux 与 Excel 一致 | UART2 为 Linux 调试例外；其余否（SylixOS） | 否（mux）；是（外设归属） | C41 |
| UART | UART4_TX_M1 | AG23 | SylixOS | M1 | M1 | uart4m1_xfer | &uart4 | disabled | UART3 的 EVB7 源文件为 M0，与 Excel M2 冲突；其余 mux 与 Excel 一致 | UART2 为 Linux 调试例外；其余否（SylixOS） | 否（mux）；是（外设归属） | C42 |
| UART | UART4_RX_M1 | AH24 | SylixOS | M1 | M1 | uart4m1_xfer | &uart4 | disabled | UART3 的 EVB7 源文件为 M0，与 Excel M2 冲突；其余 mux 与 Excel 一致 | UART2 为 Linux 调试例外；其余否（SylixOS） | 否（mux）；是（外设归属） | C43 |
| UART | UART5_TX_M1 | AH26 | SylixOS | M1 | M1 | uart5m1_xfer | &uart5 | disabled | UART3 的 EVB7 源文件为 M0，与 Excel M2 冲突；其余 mux 与 Excel 一致 | UART2 为 Linux 调试例外；其余否（SylixOS） | 否（mux）；是（外设归属） | C44 |
| UART | UART5_RX_M1 | AH25 | SylixOS | M1 | M1 | uart5m1_xfer | &uart5 | disabled | UART3 的 EVB7 源文件为 M0，与 Excel M2 冲突；其余 mux 与 Excel 一致 | UART2 为 Linux 调试例外；其余否（SylixOS） | 否（mux）；是（外设归属） | C45 |
| UART | UART6_TX_M1 | A25 | SylixOS | M1 | M1 | uart6m1_xfer | &uart6 | disabled | UART3 的 EVB7 源文件为 M0，与 Excel M2 冲突；其余 mux 与 Excel 一致 | UART2 为 Linux 调试例外；其余否（SylixOS） | 否（mux）；是（外设归属） | C46 |
| UART | UART6_RX_M1 | A24 | SylixOS | M1 | M1 | uart6m1_xfer | &uart6 | disabled | UART3 的 EVB7 源文件为 M0，与 Excel M2 冲突；其余 mux 与 Excel 一致 | UART2 为 Linux 调试例外；其余否（SylixOS） | 否（mux）；是（外设归属） | C47 |
| UART | UART7_TX_M0 | AB30 | SylixOS | M0 | M0 | uart7m0_xfer | &uart7 | disabled | UART3 的 EVB7 源文件为 M0，与 Excel M2 冲突；其余 mux 与 Excel 一致 | UART2 为 Linux 调试例外；其余否（SylixOS） | 否（mux）；是（外设归属） | C48 |
| UART | UART7_RX_M0 | AB31 | SylixOS | M0 | M0 | uart7m0_xfer | &uart7 | disabled | UART3 的 EVB7 源文件为 M0，与 Excel M2 冲突；其余 mux 与 Excel 一致 | UART2 为 Linux 调试例外；其余否（SylixOS） | 否（mux）；是（外设归属） | C49 |
| UART | UART8_TX_M0 | AK26 | SylixOS | M0 | M0 | uart8m0_xfer | &uart8 | disabled | UART3 的 EVB7 源文件为 M0，与 Excel M2 冲突；其余 mux 与 Excel 一致 | UART2 为 Linux 调试例外；其余否（SylixOS） | 否（mux）；是（外设归属） | C50 |
| UART | UART8_RX_M0 | AL24 | SylixOS | M0 | M0 | uart8m0_xfer | &uart8 | disabled | UART3 的 EVB7 源文件为 M0，与 Excel M2 冲突；其余 mux 与 Excel 一致 | UART2 为 Linux 调试例外；其余否（SylixOS） | 否（mux）；是（外设归属） | C51 |
| UART | UART9_TX_M2 | AB28 | SylixOS | M2 | M2 | uart9m2_xfer | &uart9 | disabled | UART3 的 EVB7 源文件为 M0，与 Excel M2 冲突；其余 mux 与 Excel 一致 | UART2 为 Linux 调试例外；其余否（SylixOS） | 否（mux）；是（外设归属） | C52 |
| UART | UART9_RX_M2 | AA27 | SylixOS | M2 | M2 | uart9m2_xfer | &uart9 | disabled | UART3 的 EVB7 源文件为 M0，与 Excel M2 冲突；其余 mux 与 Excel 一致 | UART2 为 Linux 调试例外；其余否（SylixOS） | 否（mux）；是（外设归属） | C53 |
| SPI | SPI0_CLK_M2 | D27 | SylixOS | M2 | M2 | spi0m2_pins | &spi0 | disabled | SylixOS 所属；Linux 保留 mux 描述但不抢占引脚 | 否（SylixOS） | 是（外设片选） | D54 |
| SPI | SPI0_MOSI_M2 | D26 | SylixOS | M2 | M2 | spi0m2_pins | &spi0 | disabled | SylixOS 所属；Linux 保留 mux 描述但不抢占引脚 | 否（SylixOS） | 是（外设片选） | D55 |
| SPI | SPI0_MISO_M2 | D25 | SylixOS | M2 | M2 | spi0m2_pins | &spi0 | disabled | SylixOS 所属；Linux 保留 mux 描述但不抢占引脚 | 否（SylixOS） | 是（外设片选） | D56 |
| SPI | SPI0_CS0_M2 | E24 | SylixOS | M2 | M2 | spi0m2_pins | &spi0 | disabled | SylixOS 所属；Linux 保留 mux 描述但不抢占引脚 | 否（SylixOS） | 是（外设片选） | D57 |
| SPI | SPI0_CS1_M2 | E25 | SylixOS | M2 | M2 | spi0m2_pins | &spi0 | disabled | SylixOS 所属；Linux 保留 mux 描述但不抢占引脚 | 否（SylixOS） | 是（外设片选） | D58 |
| SPI | SPI1_CLK_M2 | F28 | SylixOS | M2 | M2 | spi1m2_pins | &spi1 | disabled | SylixOS 所属；Linux 保留 mux 描述但不抢占引脚 | 否（SylixOS） | 是（外设片选） | D59 |
| SPI | SPI1_MOSI_M2 | F27 | SylixOS | M2 | M2 | spi1m2_pins | &spi1 | disabled | SylixOS 所属；Linux 保留 mux 描述但不抢占引脚 | 否（SylixOS） | 是（外设片选） | D60 |
| SPI | SPI1_MISO_M2 | F26 | SylixOS | M2 | M2 | spi1m2_pins | &spi1 | disabled | SylixOS 所属；Linux 保留 mux 描述但不抢占引脚 | 否（SylixOS） | 是（外设片选） | D61 |
| SPI | SPI1_CS0_M2 | E28 | SylixOS | M2 | M2 | spi1m2_pins | &spi1 | disabled | SylixOS 所属；Linux 保留 mux 描述但不抢占引脚 | 否（SylixOS） | 是（外设片选） | D62 |
| SPI | SPI1_CS1_M2 | G26 | SylixOS | M2 | M2 | spi1m2_pins | &spi1 | disabled | SylixOS 所属；Linux 保留 mux 描述但不抢占引脚 | 否（SylixOS） | 是（外设片选） | D63 |
| I2C | I2C2_SCL_M3 | D30 | SylixOS | M3 | M3 | i2c2m3_xfer | &i2c2 | disabled | SylixOS 所属；I2C3 仅为后续 CSI0 sensor 控制总线预留 | 否（SylixOS） | 是（挂载器件） | E64 |
| I2C | I2C2_SDA_M3 | E30 | SylixOS | M3 | M3 | i2c2m3_xfer | &i2c2 | disabled | SylixOS 所属；I2C3 仅为后续 CSI0 sensor 控制总线预留 | 否（SylixOS） | 是（挂载器件） | E65 |
| I2C | I2C3_SCL_M0 | G27 | SylixOS | M0 | M0 | i2c3m0_xfer | &i2c3 | disabled | SylixOS 所属；I2C3 仅为后续 CSI0 sensor 控制总线预留 | 否（SylixOS） | 是（挂载器件） | E66 |
| I2C | I2C3_SDA_M0 | G29 | SylixOS | M0 | M0 | i2c3m0_xfer | &i2c3 | disabled | SylixOS 所属；I2C3 仅为后续 CSI0 sensor 控制总线预留 | 否（SylixOS） | 是（挂载器件） | E67 |
| I2C | I2C4_SDA_M4 | D29 | SylixOS | M4 | M4 | i2c4m4_xfer | &i2c4 | disabled | SylixOS 所属；I2C3 仅为后续 CSI0 sensor 控制总线预留 | 否（SylixOS） | 是（挂载器件） | E68 |
| I2C | I2C4_SCL_M4 | E29 | SylixOS | M4 | M4 | i2c4m4_xfer | &i2c4 | disabled | SylixOS 所属；I2C3 仅为后续 CSI0 sensor 控制总线预留 | 否（SylixOS） | 是（挂载器件） | E69 |
| I2C | I2C6_SDA_M1 | F30 | SylixOS | M1 | M1 | i2c6m1_xfer | &i2c6 | disabled | SylixOS 所属；I2C3 仅为后续 CSI0 sensor 控制总线预留 | 否（SylixOS） | 是（挂载器件） | E70 |
| I2C | I2C6_SCL_M1 | E31 | SylixOS | M1 | M1 | i2c6m1_xfer | &i2c6 | disabled | SylixOS 所属；I2C3 仅为后续 CSI0 sensor 控制总线预留 | 否（SylixOS） | 是（挂载器件） | E71 |
| CAN | CAN0_TX_M0 | T28 | SylixOS | M0 | M0 | can0m0_pins | &can0 | disabled | CAN1 源文件为 M0，与 Excel M1 冲突；两路均为 SylixOS 所属 | 否（SylixOS，mux 已按 Excel 描述） | 是（收发器待确认） | G72 |
| CAN | CAN0_RX_M0 | T31 | SylixOS | M0 | M0 | can0m0_pins | &can0 | disabled | CAN1 源文件为 M0，与 Excel M1 冲突；两路均为 SylixOS 所属 | 否（SylixOS，mux 已按 Excel 描述） | 是（收发器待确认） | G73 |
| CAN | CAN1_TX_M1 | AM25 | SylixOS | M1 | M0 | can1m1_pins | &can1 | disabled | CAN1 源文件为 M0，与 Excel M1 冲突；两路均为 SylixOS 所属 | 否（SylixOS，mux 已按 Excel 描述） | 是（收发器待确认） | G74 |
| CAN | CAN1_RX_M1 | AK25 | SylixOS | M1 | M0 | can1m1_pins | &can1 | disabled | CAN1 源文件为 M0，与 Excel M1 冲突；两路均为 SylixOS 所属 | 否（SylixOS，mux 已按 Excel 描述） | 是（收发器待确认） | G75 |
| eMMC | eMMC_D0 | — | SylixOS | — | — | emmc_bus8 | &sdhci | disabled | Excel 所属 SylixOS；当前 Linux DTB 只保留控制器与 pinctrl 映射 | 否（SylixOS） | 是（电压/HS400/启动介质） | H76 |
| eMMC | eMMC_D1 | — | SylixOS | — | — | emmc_bus8 | &sdhci | disabled | Excel 所属 SylixOS；当前 Linux DTB 只保留控制器与 pinctrl 映射 | 否（SylixOS） | 是（电压/HS400/启动介质） | H77 |
| eMMC | eMMC_D2 | — | SylixOS | — | — | emmc_bus8 | &sdhci | disabled | Excel 所属 SylixOS；当前 Linux DTB 只保留控制器与 pinctrl 映射 | 否（SylixOS） | 是（电压/HS400/启动介质） | H78 |
| eMMC | eMMC_D3 | — | SylixOS | — | — | emmc_bus8 | &sdhci | disabled | Excel 所属 SylixOS；当前 Linux DTB 只保留控制器与 pinctrl 映射 | 否（SylixOS） | 是（电压/HS400/启动介质） | H79 |
| eMMC | eMMC_D4 | — | SylixOS | — | — | emmc_bus8 | &sdhci | disabled | Excel 所属 SylixOS；当前 Linux DTB 只保留控制器与 pinctrl 映射 | 否（SylixOS） | 是（电压/HS400/启动介质） | H80 |
| eMMC | eMMC_D5 | — | SylixOS | — | — | emmc_bus8 | &sdhci | disabled | Excel 所属 SylixOS；当前 Linux DTB 只保留控制器与 pinctrl 映射 | 否（SylixOS） | 是（电压/HS400/启动介质） | H81 |
| eMMC | eMMC_D6 | — | SylixOS | — | — | emmc_bus8 | &sdhci | disabled | Excel 所属 SylixOS；当前 Linux DTB 只保留控制器与 pinctrl 映射 | 否（SylixOS） | 是（电压/HS400/启动介质） | H82 |
| eMMC | eMMC_D7 | — | SylixOS | — | — | emmc_bus8 | &sdhci | disabled | Excel 所属 SylixOS；当前 Linux DTB 只保留控制器与 pinctrl 映射 | 否（SylixOS） | 是（电压/HS400/启动介质） | H83 |
| eMMC | eMMC_CMD | — | SylixOS | — | — | emmc_cmd | &sdhci | disabled | Excel 所属 SylixOS；当前 Linux DTB 只保留控制器与 pinctrl 映射 | 否（SylixOS） | 是（电压/HS400/启动介质） | H84 |
| eMMC | eMMC_CLKOUT | — | SylixOS | — | — | emmc_clk | &sdhci | disabled | Excel 所属 SylixOS；当前 Linux DTB 只保留控制器与 pinctrl 映射 | 否（SylixOS） | 是（电压/HS400/启动介质） | H85 |
| eMMC | eMMC_DATA_STROBE | — | SylixOS | — | — | emmc_data_strobe | &sdhci | disabled | Excel 所属 SylixOS；当前 Linux DTB 只保留控制器与 pinctrl 映射 | 否（SylixOS） | 是（电压/HS400/启动介质） | H86 |
| eMMC | eMMC_RSTn | — | SylixOS | — | — | emmc_rstnout | &sdhci | disabled | Excel 所属 SylixOS；当前 Linux DTB 只保留控制器与 pinctrl 映射 | 否（SylixOS） | 是（电压/HS400/启动介质） | H87 |
| SD | SDMMC_D0 | AD2 | SylixOS | — | disabled; DET active-high | sdmmc_bus4 / sdmmc_cmd / sdmmc_clk / sdmmc_det | &sdmmc | disabled | Excel 为 SDMMC_DET_L；源文件 active-high 与低有效命名冲突，Linux 保持 disabled | 否（SylixOS） | 是（SDMMC_DET_L 极性） | I88 |
| SD | SDMMC_D1 | AD1 | SylixOS | — | disabled; DET active-high | sdmmc_bus4 / sdmmc_cmd / sdmmc_clk / sdmmc_det | &sdmmc | disabled | Excel 为 SDMMC_DET_L；源文件 active-high 与低有效命名冲突，Linux 保持 disabled | 否（SylixOS） | 是（SDMMC_DET_L 极性） | I89 |
| SD | SDMMC_D2 | AF2 | SylixOS | — | disabled; DET active-high | sdmmc_bus4 / sdmmc_cmd / sdmmc_clk / sdmmc_det | &sdmmc | disabled | Excel 为 SDMMC_DET_L；源文件 active-high 与低有效命名冲突，Linux 保持 disabled | 否（SylixOS） | 是（SDMMC_DET_L 极性） | I90 |
| SD | SDMMC_D3 | AF1 | SylixOS | — | disabled; DET active-high | sdmmc_bus4 / sdmmc_cmd / sdmmc_clk / sdmmc_det | &sdmmc | disabled | Excel 为 SDMMC_DET_L；源文件 active-high 与低有效命名冲突，Linux 保持 disabled | 否（SylixOS） | 是（SDMMC_DET_L 极性） | I91 |
| SD | SDMMC_CMD | AE2 | SylixOS | — | disabled; DET active-high | sdmmc_bus4 / sdmmc_cmd / sdmmc_clk / sdmmc_det | &sdmmc | disabled | Excel 为 SDMMC_DET_L；源文件 active-high 与低有效命名冲突，Linux 保持 disabled | 否（SylixOS） | 是（SDMMC_DET_L 极性） | I92 |
| SD | SDMMC_CLK | AE1 | SylixOS | — | disabled; DET active-high | sdmmc_bus4 / sdmmc_cmd / sdmmc_clk / sdmmc_det | &sdmmc | disabled | Excel 为 SDMMC_DET_L；源文件 active-high 与低有效命名冲突，Linux 保持 disabled | 否（SylixOS） | 是（SDMMC_DET_L 极性） | I93 |
| SD | SDMMC_DET_L | P31 | SylixOS | — | disabled; DET active-high | sdmmc_bus4 / sdmmc_cmd / sdmmc_clk / sdmmc_det | &sdmmc | disabled | Excel 为 SDMMC_DET_L；源文件 active-high 与低有效命名冲突，Linux 保持 disabled | 否（SylixOS） | 是（SDMMC_DET_L 极性） | I94 |
| SARADC | SARADC_IN0 | AM16 | SylixOS | — | — | SARADC channel (no pinctrl label) | &saradc | disabled | Excel 所属 SylixOS，Linux 不创建按键/检测消费者 | 否（SylixOS） | 是（通道电压/阈值） | J95 |
| SARADC | SARADC_IN1 | AL16 | SylixOS | — | — | SARADC channel (no pinctrl label) | &saradc | disabled | Excel 所属 SylixOS，Linux 不创建按键/检测消费者 | 否（SylixOS） | 是（通道电压/阈值） | J96 |
| SARADC | SARADC_IN2 | AK16 | SylixOS | — | — | SARADC channel (no pinctrl label) | &saradc | disabled | Excel 所属 SylixOS，Linux 不创建按键/检测消费者 | 否（SylixOS） | 是（通道电压/阈值） | J97 |
| SARADC | SARADC_IN3 | AN17 | SylixOS | — | — | SARADC channel (no pinctrl label) | &saradc | disabled | Excel 所属 SylixOS，Linux 不创建按键/检测消费者 | 否（SylixOS） | 是（通道电压/阈值） | J98 |
| SARADC | SARADC_IN4 | AM17 | SylixOS | — | — | SARADC channel (no pinctrl label) | &saradc | disabled | Excel 所属 SylixOS，Linux 不创建按键/检测消费者 | 否（SylixOS） | 是（通道电压/阈值） | J99 |
| SARADC | SARADC_IN5 | AK15 | SylixOS | — | — | SARADC channel (no pinctrl label) | &saradc | disabled | Excel 所属 SylixOS，Linux 不创建按键/检测消费者 | 否（SylixOS） | 是（通道电压/阈值） | J100 |
| SARADC | SARADC_IN6 | AL17 | SylixOS | — | — | SARADC channel (no pinctrl label) | &saradc | disabled | Excel 所属 SylixOS，Linux 不创建按键/检测消费者 | 否（SylixOS） | 是（通道电压/阈值） | J101 |
| GPIO | GPIO0_D3_u | U33 | SylixOS | — | — | GPIO controller (no Linux consumer) | &gpio0 | disabled | 黄色 GPIO 没有 Linux 消费者时不分配给 Wi-Fi/蓝牙/PCIe/MIPI/电源节点 | Linux 行保留 GPIO；其余否（SylixOS） | 是（方向/上下拉/消费者） | K102 |
| GPIO | GPIO3_A6_d | AH27 | SylixOS | — | — | GPIO controller (no Linux consumer) | &gpio3 | disabled | 黄色 GPIO 没有 Linux 消费者时不分配给 Wi-Fi/蓝牙/PCIe/MIPI/电源节点 | Linux 行保留 GPIO；其余否（SylixOS） | 是（方向/上下拉/消费者） | K103 |
| GPIO | GPIO3_B2_d | AE28 | SylixOS | — | — | GPIO controller (no Linux consumer) | &gpio3 | disabled | 黄色 GPIO 没有 Linux 消费者时不分配给 Wi-Fi/蓝牙/PCIe/MIPI/电源节点 | Linux 行保留 GPIO；其余否（SylixOS） | 是（方向/上下拉/消费者） | K104 |
| GPIO | GPIO3_C0_d | Y29 | SylixOS | — | — | GPIO controller (no Linux consumer) | &gpio3 | disabled | 黄色 GPIO 没有 Linux 消费者时不分配给 Wi-Fi/蓝牙/PCIe/MIPI/电源节点 | Linux 行保留 GPIO；其余否（SylixOS） | 是（方向/上下拉/消费者） | K105 |
| GPIO | GPIO3_C1_d | Y27 | SylixOS | — | — | GPIO controller (no Linux consumer) | &gpio3 | disabled | 黄色 GPIO 没有 Linux 消费者时不分配给 Wi-Fi/蓝牙/PCIe/MIPI/电源节点 | Linux 行保留 GPIO；其余否（SylixOS） | 是（方向/上下拉/消费者） | K106 |
| GPIO | GPIO3_C6_u | AG26 | SylixOS | — | — | GPIO controller (no Linux consumer) | &gpio3 | disabled | 黄色 GPIO 没有 Linux 消费者时不分配给 Wi-Fi/蓝牙/PCIe/MIPI/电源节点 | Linux 行保留 GPIO；其余否（SylixOS） | 是（方向/上下拉/消费者） | K107 |
| GPIO | GPIO1_A4_d | B25 | SylixOS | — | — | GPIO controller (no Linux consumer) | &gpio1 | disabled | 黄色 GPIO 没有 Linux 消费者时不分配给 Wi-Fi/蓝牙/PCIe/MIPI/电源节点 | Linux 行保留 GPIO；其余否（SylixOS） | 是（方向/上下拉/消费者） | K108 |
| GPIO | GPIO0_D0_d | W31 | SylixOS | — | — | GPIO controller (no Linux consumer) | &gpio0 | disabled | 黄色 GPIO 没有 Linux 消费者时不分配给 Wi-Fi/蓝牙/PCIe/MIPI/电源节点 | Linux 行保留 GPIO；其余否（SylixOS） | 是（方向/上下拉/消费者） | K109 |
| GPIO | GPIO1_A6_d | C24 | SylixOS | — | — | GPIO controller (no Linux consumer) | &gpio1 | disabled | 黄色 GPIO 没有 Linux 消费者时不分配给 Wi-Fi/蓝牙/PCIe/MIPI/电源节点 | Linux 行保留 GPIO；其余否（SylixOS） | 是（方向/上下拉/消费者） | K110 |
| GPIO | GPIO0_A0_d | P33 | SylixOS | — | — | GPIO controller (no Linux consumer) | &gpio0 | disabled | 黄色 GPIO 没有 Linux 消费者时不分配给 Wi-Fi/蓝牙/PCIe/MIPI/电源节点 | Linux 行保留 GPIO；其余否（SylixOS） | 是（方向/上下拉/消费者） | K111 |
| GPIO | GPIO0_B0_z | L30 | SylixOS | — | — | GPIO controller (no Linux consumer) | &gpio0 | disabled | 黄色 GPIO 没有 Linux 消费者时不分配给 Wi-Fi/蓝牙/PCIe/MIPI/电源节点 | Linux 行保留 GPIO；其余否（SylixOS） | 是（方向/上下拉/消费者） | K112 |
| GPIO | GPIO0_B2_u | K29 | Linux | — | — | GPIO controller (no Linux consumer) | &gpio0 | available | 黄色 GPIO 没有 Linux 消费者时不分配给 Wi-Fi/蓝牙/PCIe/MIPI/电源节点 | Linux 行保留 GPIO；其余否（SylixOS） | 是（方向/上下拉/消费者） | K113 |
| GPIO | GPIO0_C2_d | T32 | Linux | — | — | GPIO controller (no Linux consumer) | &gpio0 | available | 黄色 GPIO 没有 Linux 消费者时不分配给 Wi-Fi/蓝牙/PCIe/MIPI/电源节点 | Linux 行保留 GPIO；其余否（SylixOS） | 是（方向/上下拉/消费者） | K114 |
| GPIO | GPIO1_D4_d | D28 | Linux | — | — | GPIO controller (no Linux consumer) | &gpio1 | available | 黄色 GPIO 没有 Linux 消费者时不分配给 Wi-Fi/蓝牙/PCIe/MIPI/电源节点 | Linux 行保留 GPIO；其余否（SylixOS） | 是（方向/上下拉/消费者） | K115 |
| GPIO | GPIO2_C3_d | AD30 | Linux | — | — | GPIO controller (no Linux consumer) | &gpio2 | available | 黄色 GPIO 没有 Linux 消费者时不分配给 Wi-Fi/蓝牙/PCIe/MIPI/电源节点 | Linux 行保留 GPIO；其余否（SylixOS） | 是（方向/上下拉/消费者） | K116 |
| GPIO | GPIO2_C4_d | AC30 | Linux | — | — | GPIO controller (no Linux consumer) | &gpio2 | available | 黄色 GPIO 没有 Linux 消费者时不分配给 Wi-Fi/蓝牙/PCIe/MIPI/电源节点 | Linux 行保留 GPIO；其余否（SylixOS） | 是（方向/上下拉/消费者） | K117 |
| GPIO | GPIO2_C5_d | AE30 | Linux | — | — | GPIO controller (no Linux consumer) | &gpio2 | available | 黄色 GPIO 没有 Linux 消费者时不分配给 Wi-Fi/蓝牙/PCIe/MIPI/电源节点 | Linux 行保留 GPIO；其余否（SylixOS） | 是（方向/上下拉/消费者） | K118 |
| GPIO | GPIO1_A7_u | C25 | Linux | — | — | GPIO controller (no Linux consumer) | &gpio1 | available | 黄色 GPIO 没有 Linux 消费者时不分配给 Wi-Fi/蓝牙/PCIe/MIPI/电源节点 | Linux 行保留 GPIO；其余否（SylixOS） | 是（方向/上下拉/消费者） | K119 |
| GPIO | GPIO4_B4_u | AL26 | Linux | — | — | GPIO controller (no Linux consumer) | &gpio4 | available | 黄色 GPIO 没有 Linux 消费者时不分配给 Wi-Fi/蓝牙/PCIe/MIPI/电源节点 | Linux 行保留 GPIO；其余否（SylixOS） | 是（方向/上下拉/消费者） | K120 |
| GPIO | GPIO4_A2_d | AM29 | Linux | — | — | GPIO controller (no Linux consumer) | &gpio4 | available | 黄色 GPIO 没有 Linux 消费者时不分配给 Wi-Fi/蓝牙/PCIe/MIPI/电源节点 | Linux 行保留 GPIO；其余否（SylixOS） | 是（方向/上下拉/消费者） | K121 |
| PWM | PWM0_M2 | A26 | SylixOS | M2 | M2 | pwm0m2_pins | &pwm0 | disabled | SylixOS 所属；不让风扇/背光节点抢占 Excel GPIO | 否（SylixOS） | 是（负载极性/频率） | F122 |
| PWM | PWM1_M2 | A27 | SylixOS | M2 | M2 | pwm1m2_pins | &pwm1 | disabled | SylixOS 所属；不让风扇/背光节点抢占 Excel GPIO | 否（SylixOS） | 是（负载极性/频率） | F123 |
| PWM | PWM2_M0 | R30 | SylixOS | M0 | M0 | pwm2m0_pins | &pwm2 | disabled | SylixOS 所属；不让风扇/背光节点抢占 Excel GPIO | 否（SylixOS） | 是（负载极性/频率） | F124 |
| PWM | PWM4_M0 | P30 | SylixOS | M0 | M0 | pwm4m0_pins | &pwm4 | disabled | SylixOS 所属；不让风扇/背光节点抢占 Excel GPIO | 否（SylixOS） | 是（负载极性/频率） | F125 |
| PWM | PWM5_M1 | T29 | SylixOS | M1 | M1 | pwm5m1_pins | &pwm5 | disabled | SylixOS 所属；不让风扇/背光节点抢占 Excel GPIO | 否（SylixOS） | 是（负载极性/频率） | F126 |
| PWM | PWM6_M0 | V31 | SylixOS | M0 | M0 | pwm6m0_pins | &pwm6 | disabled | SylixOS 所属；不让风扇/背光节点抢占 Excel GPIO | 否（SylixOS） | 是（负载极性/频率） | F127 |
| USB | TYPEC0_OTG_DP | AL12 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L128 |
| USB | TYPEC0_OTG_DM | AM12 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L129 |
| USB | TYPEC0_SBU1 | AL15 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L130 |
| USB | TYPEC0_SBU2 | AM15 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L131 |
| USB | TYPEC0_SSTX1P | AP14 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L132 |
| USB | TYPEC0_SSTX1N | AN14 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L133 |
| USB | TYPEC0_SSRX1P | AN13 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L134 |
| USB | TYPEC0_SSRX1N | AP13 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L135 |
| USB | TYPEC0_SSTX2P | AP16 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L136 |
| USB | TYPEC0_SSTX2N | AN16 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L137 |
| USB | TYPEC0_SSRX2P | AN15 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L138 |
| USB | TYPEC0_SSRX2N | AP15 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L139 |
| USB | TYPEC1_OTG_DP | AK9 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L140 |
| USB | TYPEC1_OTG_DM | AL9 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L141 |
| USB | TYPEC1_SBU1 | AL10 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L142 |
| USB | TYPEC1_SBU2 | AM10 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L143 |
| USB | TYPEC1_SSTX1P | AP9 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L144 |
| USB | TYPEC1_SSTX1N | AN9 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L145 |
| USB | TYPEC1_SSRX1P | AN8 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L146 |
| USB | TYPEC1_SSRX1N | AP8 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L147 |
| USB | TYPEC1_SSTX2P | AP11 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L148 |
| USB | TYPEC1_SSTX2N | AN11 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L149 |
| USB | TYPEC1_SSRX2P | AN10 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L150 |
| USB | TYPEC1_SSRX2N | AP10 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L151 |
| USB | USB20_HOST0_DP | AK6 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L152 |
| USB | USB20_HOST0_DM | AL6 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L153 |
| USB | USB20_HOST1_DP | AL7 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L154 |
| USB | USB20_HOST1_DM | AM7 | Linux | — | Type-C0 partial; Type-C1/host depends on v11 defaults | usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1 | Type-C0/1 + USB host PHY | okay | Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认 | 是（Linux） | 是（PD/VBUS/lane flip） | L155 |
| HDMI_RX | HDMI_RX_D0P | AG5 | Linux | — | disabled; hdmim1_rx | hdmim1_rx (CEC/SCL/SDA/HPD) | &hdmirx_ctrler | okay | Linux 入口补齐 RX HPD/CEC/detect；DET 极性需原理图确认 | 是（Linux） | 是（HPD/CEC/DET） | M156 |
| HDMI_RX | HDMI_RX_D0N | AG4 | Linux | — | disabled; hdmim1_rx | hdmim1_rx (CEC/SCL/SDA/HPD) | &hdmirx_ctrler | okay | Linux 入口补齐 RX HPD/CEC/detect；DET 极性需原理图确认 | 是（Linux） | 是（HPD/CEC/DET） | M157 |
| HDMI_RX | HDMI_RX_D1P | AH6 | Linux | — | disabled; hdmim1_rx | hdmim1_rx (CEC/SCL/SDA/HPD) | &hdmirx_ctrler | okay | Linux 入口补齐 RX HPD/CEC/detect；DET 极性需原理图确认 | 是（Linux） | 是（HPD/CEC/DET） | M158 |
| HDMI_RX | HDMI_RX_D1N | AH5 | Linux | — | disabled; hdmim1_rx | hdmim1_rx (CEC/SCL/SDA/HPD) | &hdmirx_ctrler | okay | Linux 入口补齐 RX HPD/CEC/detect；DET 极性需原理图确认 | 是（Linux） | 是（HPD/CEC/DET） | M159 |
| HDMI_RX | HDMI_RX_D2P | AJ5 | Linux | — | disabled; hdmim1_rx | hdmim1_rx (CEC/SCL/SDA/HPD) | &hdmirx_ctrler | okay | Linux 入口补齐 RX HPD/CEC/detect；DET 极性需原理图确认 | 是（Linux） | 是（HPD/CEC/DET） | M160 |
| HDMI_RX | HDMI_RX_D2N | AJ4 | Linux | — | disabled; hdmim1_rx | hdmim1_rx (CEC/SCL/SDA/HPD) | &hdmirx_ctrler | okay | Linux 入口补齐 RX HPD/CEC/detect；DET 极性需原理图确认 | 是（Linux） | 是（HPD/CEC/DET） | M161 |
| HDMI_RX | HDMI_RX_CLKP | AF6 | Linux | — | disabled; hdmim1_rx | hdmim1_rx (CEC/SCL/SDA/HPD) | &hdmirx_ctrler | okay | Linux 入口补齐 RX HPD/CEC/detect；DET 极性需原理图确认 | 是（Linux） | 是（HPD/CEC/DET） | M162 |
| HDMI_RX | HDMI_RX_CLKN | AF5 | Linux | — | disabled; hdmim1_rx | hdmim1_rx (CEC/SCL/SDA/HPD) | &hdmirx_ctrler | okay | Linux 入口补齐 RX HPD/CEC/detect；DET 极性需原理图确认 | 是（Linux） | 是（HPD/CEC/DET） | M163 |
| HDMI_RX | HDMI_RX_SCL_M1 | AG25 | Linux | M1 | disabled; hdmim1_rx | hdmim1_rx (CEC/SCL/SDA/HPD) | &hdmirx_ctrler | okay | Linux 入口补齐 RX HPD/CEC/detect；DET 极性需原理图确认 | 是（Linux） | 是（HPD/CEC/DET） | M164 |
| HDMI_RX | HDMI_RX_SDA_M1 | AG24 | Linux | M1 | disabled; hdmim1_rx | hdmim1_rx (CEC/SCL/SDA/HPD) | &hdmirx_ctrler | okay | Linux 入口补齐 RX HPD/CEC/detect；DET 极性需原理图确认 | 是（Linux） | 是（HPD/CEC/DET） | M165 |
| HDMI_RX | HDMI_RX_HPDOUT_M0 | AJ27 | Linux | M0 | disabled; hdmim1_rx | hdmim1_rx (CEC/SCL/SDA/HPD) | &hdmirx_ctrler | okay | Linux 入口补齐 RX HPD/CEC/detect；DET 极性需原理图确认 | 是（Linux） | 是（HPD/CEC/DET） | M166 |
| HDMI_RX | HDMI_RX_CEC_M0 | AJ26 | Linux | M0 | disabled; hdmim1_rx | hdmim1_rx (CEC/SCL/SDA/HPD) | &hdmirx_ctrler | okay | Linux 入口补齐 RX HPD/CEC/detect；DET 极性需原理图确认 | 是（Linux） | 是（HPD/CEC/DET） | M167 |
| HDMI_RX | HDMI_RX_DET_L | AL30 | Linux | — | disabled; hdmim1_rx | hdmim1_rx (CEC/SCL/SDA/HPD) | &hdmirx_ctrler | okay | Linux 入口补齐 RX HPD/CEC/detect；DET 极性需原理图确认 | 是（Linux） | 是（HPD/CEC/DET） | M168 |
| HDMI_TX | HDMI_TX0_D0P | AJ2 | Linux | — | HDMI0 okay in v11; Linux entry disabled | hdmim0_tx0_scl/sda/hpd/cec | &hdmi0 / &hdptxphy_hdmi0 | okay | Excel 要求 HDMI TX0；Linux 专用入口重新打开 TX0 并保持 TX1 不抢占 | 是（Linux） | 是（TX_ON/PHY 电源） | N169 |
| HDMI_TX | HDMI_TX0_D0N | AJ1 | Linux | — | HDMI0 okay in v11; Linux entry disabled | hdmim0_tx0_scl/sda/hpd/cec | &hdmi0 / &hdptxphy_hdmi0 | okay | Excel 要求 HDMI TX0；Linux 专用入口重新打开 TX0 并保持 TX1 不抢占 | 是（Linux） | 是（TX_ON/PHY 电源） | N170 |
| HDMI_TX | HDMI_TX0_D1P | AK3 | Linux | — | HDMI0 okay in v11; Linux entry disabled | hdmim0_tx0_scl/sda/hpd/cec | &hdmi0 / &hdptxphy_hdmi0 | okay | Excel 要求 HDMI TX0；Linux 专用入口重新打开 TX0 并保持 TX1 不抢占 | 是（Linux） | 是（TX_ON/PHY 电源） | N171 |
| HDMI_TX | HDMI_TX0_D1N | AK2 | Linux | — | HDMI0 okay in v11; Linux entry disabled | hdmim0_tx0_scl/sda/hpd/cec | &hdmi0 / &hdptxphy_hdmi0 | okay | Excel 要求 HDMI TX0；Linux 专用入口重新打开 TX0 并保持 TX1 不抢占 | 是（Linux） | 是（TX_ON/PHY 电源） | N172 |
| HDMI_TX | HDMI_TX0_D2P | AL2 | Linux | — | HDMI0 okay in v11; Linux entry disabled | hdmim0_tx0_scl/sda/hpd/cec | &hdmi0 / &hdptxphy_hdmi0 | okay | Excel 要求 HDMI TX0；Linux 专用入口重新打开 TX0 并保持 TX1 不抢占 | 是（Linux） | 是（TX_ON/PHY 电源） | N173 |
| HDMI_TX | HDMI_TX0_D2N | AL1 | Linux | — | HDMI0 okay in v11; Linux entry disabled | hdmim0_tx0_scl/sda/hpd/cec | &hdmi0 / &hdptxphy_hdmi0 | okay | Excel 要求 HDMI TX0；Linux 专用入口重新打开 TX0 并保持 TX1 不抢占 | 是（Linux） | 是（TX_ON/PHY 电源） | N174 |
| HDMI_TX | HDMI_TX0_D3P | AH3 | Linux | — | HDMI0 okay in v11; Linux entry disabled | hdmim0_tx0_scl/sda/hpd/cec | &hdmi0 / &hdptxphy_hdmi0 | okay | Excel 要求 HDMI TX0；Linux 专用入口重新打开 TX0 并保持 TX1 不抢占 | 是（Linux） | 是（TX_ON/PHY 电源） | N175 |
| HDMI_TX | HDMI_TX0_D3N | AH2 | Linux | — | HDMI0 okay in v11; Linux entry disabled | hdmim0_tx0_scl/sda/hpd/cec | &hdmi0 / &hdptxphy_hdmi0 | okay | Excel 要求 HDMI TX0；Linux 专用入口重新打开 TX0 并保持 TX1 不抢占 | 是（Linux） | 是（TX_ON/PHY 电源） | N176 |
| HDMI_TX | HDMI_TX0_SCL_M0 | AJ28 | Linux | M0 | HDMI0 okay in v11; Linux entry disabled | hdmim0_tx0_scl/sda/hpd/cec | &hdmi0 / &hdptxphy_hdmi0 | okay | Excel 要求 HDMI TX0；Linux 专用入口重新打开 TX0 并保持 TX1 不抢占 | 是（Linux） | 是（TX_ON/PHY 电源） | N177 |
| HDMI_TX | HDMI_TX0_SDA_M0 | AJ25 | Linux | M0 | HDMI0 okay in v11; Linux entry disabled | hdmim0_tx0_scl/sda/hpd/cec | &hdmi0 / &hdptxphy_hdmi0 | okay | Excel 要求 HDMI TX0；Linux 专用入口重新打开 TX0 并保持 TX1 不抢占 | 是（Linux） | 是（TX_ON/PHY 电源） | N178 |
| HDMI_TX | HDMI_TX0_HPD_M0 | B26 | Linux | M0 | HDMI0 okay in v11; Linux entry disabled | hdmim0_tx0_scl/sda/hpd/cec | &hdmi0 / &hdptxphy_hdmi0 | okay | Excel 要求 HDMI TX0；Linux 专用入口重新打开 TX0 并保持 TX1 不抢占 | 是（Linux） | 是（TX_ON/PHY 电源） | N179 |
| HDMI_TX | HDMI_TX0_CEC_M0 | AK24 | Linux | M0 | HDMI0 okay in v11; Linux entry disabled | hdmim0_tx0_scl/sda/hpd/cec | &hdmi0 / &hdptxphy_hdmi0 | okay | Excel 要求 HDMI TX0；Linux 专用入口重新打开 TX0 并保持 TX1 不抢占 | 是（Linux） | 是（TX_ON/PHY 电源） | N180 |
| HDMI_TX | HDMI0_TX_ON_H | AK30 | Linux | — | HDMI0 okay in v11; Linux entry disabled | hdmim0_tx0_scl/sda/hpd/cec | &hdmi0 / &hdptxphy_hdmi0 | okay | Excel 要求 HDMI TX0；Linux 专用入口重新打开 TX0 并保持 TX1 不抢占 | 是（Linux） | 是（TX_ON/PHY 电源） | N181 |
| PCIe | PCIE30_PORT0_REF_CLKP | E33 | Linux | — | disabled | pcie30x4m1_pins (sideband) | &pcie30phy / &pcie3x4 | okay | Excel 为 PCIe 3.0 x4；打开 aggregation 与 x4 控制器，reset/power 待确认 | 是（Linux） | 是（refclk/reset/power） | O182 |
| PCIe | PCIE30_PORT0_REF_CLKN | E34 | Linux | — | disabled | pcie30x4m1_pins (sideband) | &pcie30phy / &pcie3x4 | okay | Excel 为 PCIe 3.0 x4；打开 aggregation 与 x4 控制器，reset/power 待确认 | 是（Linux） | 是（refclk/reset/power） | O183 |
| PCIe | PCIE30_PORT0_TX0P | D32 | Linux | — | disabled | pcie30x4m1_pins (sideband) | &pcie30phy / &pcie3x4 | okay | Excel 为 PCIe 3.0 x4；打开 aggregation 与 x4 控制器，reset/power 待确认 | 是（Linux） | 是（refclk/reset/power） | O184 |
| PCIe | PCIE30_PORT0_TX0N | D33 | Linux | — | disabled | pcie30x4m1_pins (sideband) | &pcie30phy / &pcie3x4 | okay | Excel 为 PCIe 3.0 x4；打开 aggregation 与 x4 控制器，reset/power 待确认 | 是（Linux） | 是（refclk/reset/power） | O185 |
| PCIe | PCIE30_PORT0_RX0P | G33 | Linux | — | disabled | pcie30x4m1_pins (sideband) | &pcie30phy / &pcie3x4 | okay | Excel 为 PCIe 3.0 x4；打开 aggregation 与 x4 控制器，reset/power 待确认 | 是（Linux） | 是（refclk/reset/power） | O186 |
| PCIe | PCIE30_PORT0_RX0N | G34 | Linux | — | disabled | pcie30x4m1_pins (sideband) | &pcie30phy / &pcie3x4 | okay | Excel 为 PCIe 3.0 x4；打开 aggregation 与 x4 控制器，reset/power 待确认 | 是（Linux） | 是（refclk/reset/power） | O187 |
| PCIe | PCIE30_PORT0_TX1P | C33 | Linux | — | disabled | pcie30x4m1_pins (sideband) | &pcie30phy / &pcie3x4 | okay | Excel 为 PCIe 3.0 x4；打开 aggregation 与 x4 控制器，reset/power 待确认 | 是（Linux） | 是（refclk/reset/power） | O188 |
| PCIe | PCIE30_PORT0_TX1N | C34 | Linux | — | disabled | pcie30x4m1_pins (sideband) | &pcie30phy / &pcie3x4 | okay | Excel 为 PCIe 3.0 x4；打开 aggregation 与 x4 控制器，reset/power 待确认 | 是（Linux） | 是（refclk/reset/power） | O189 |
| PCIe | PCIE30_PORT0_RX1P | F32 | Linux | — | disabled | pcie30x4m1_pins (sideband) | &pcie30phy / &pcie3x4 | okay | Excel 为 PCIe 3.0 x4；打开 aggregation 与 x4 控制器，reset/power 待确认 | 是（Linux） | 是（refclk/reset/power） | O190 |
| PCIe | PCIE30_PORT0_RX1N | F33 | Linux | — | disabled | pcie30x4m1_pins (sideband) | &pcie30phy / &pcie3x4 | okay | Excel 为 PCIe 3.0 x4；打开 aggregation 与 x4 控制器，reset/power 待确认 | 是（Linux） | 是（refclk/reset/power） | O191 |
| PCIe | PCIE30_PORT1_REF_CLKP | A28 | Linux | — | disabled | pcie30x4m1_pins (sideband) | &pcie30phy / &pcie3x4 | okay | Excel 为 PCIe 3.0 x4；打开 aggregation 与 x4 控制器，reset/power 待确认 | 是（Linux） | 是（refclk/reset/power） | O192 |
| PCIe | PCIE30_PORT1_REF_CLKN | B28 | Linux | — | disabled | pcie30x4m1_pins (sideband) | &pcie30phy / &pcie3x4 | okay | Excel 为 PCIe 3.0 x4；打开 aggregation 与 x4 控制器，reset/power 待确认 | 是（Linux） | 是（refclk/reset/power） | O193 |
| PCIe | PCIE30_PORT1_TX0P | B30 | Linux | — | disabled | pcie30x4m1_pins (sideband) | &pcie30phy / &pcie3x4 | okay | Excel 为 PCIe 3.0 x4；打开 aggregation 与 x4 控制器，reset/power 待确认 | 是（Linux） | 是（refclk/reset/power） | O194 |
| PCIe | PCIE30_PORT1_TX0N | A30 | Linux | — | disabled | pcie30x4m1_pins (sideband) | &pcie30phy / &pcie3x4 | okay | Excel 为 PCIe 3.0 x4；打开 aggregation 与 x4 控制器，reset/power 待确认 | 是（Linux） | 是（refclk/reset/power） | O195 |
| PCIe | PCIE30_PORT1_RX0P | B32 | Linux | — | disabled | pcie30x4m1_pins (sideband) | &pcie30phy / &pcie3x4 | okay | Excel 为 PCIe 3.0 x4；打开 aggregation 与 x4 控制器，reset/power 待确认 | 是（Linux） | 是（refclk/reset/power） | O196 |
| PCIe | PCIE30_PORT1_RX0N | A32 | Linux | — | disabled | pcie30x4m1_pins (sideband) | &pcie30phy / &pcie3x4 | okay | Excel 为 PCIe 3.0 x4；打开 aggregation 与 x4 控制器，reset/power 待确认 | 是（Linux） | 是（refclk/reset/power） | O197 |
| PCIe | PCIE30_PORT1_TX1P | C29 | Linux | — | disabled | pcie30x4m1_pins (sideband) | &pcie30phy / &pcie3x4 | okay | Excel 为 PCIe 3.0 x4；打开 aggregation 与 x4 控制器，reset/power 待确认 | 是（Linux） | 是（refclk/reset/power） | O198 |
| PCIe | PCIE30_PORT1_TX1N | B29 | Linux | — | disabled | pcie30x4m1_pins (sideband) | &pcie30phy / &pcie3x4 | okay | Excel 为 PCIe 3.0 x4；打开 aggregation 与 x4 控制器，reset/power 待确认 | 是（Linux） | 是（refclk/reset/power） | O199 |
| PCIe | PCIE30_PORT1_RX1P | C31 | Linux | — | disabled | pcie30x4m1_pins (sideband) | &pcie30phy / &pcie3x4 | okay | Excel 为 PCIe 3.0 x4；打开 aggregation 与 x4 控制器，reset/power 待确认 | 是（Linux） | 是（refclk/reset/power） | O200 |
| PCIe | PCIE30_PORT1_RX1N | B31 | Linux | — | disabled | pcie30x4m1_pins (sideband) | &pcie30phy / &pcie3x4 | okay | Excel 为 PCIe 3.0 x4；打开 aggregation 与 x4 控制器，reset/power 待确认 | 是（Linux） | 是（refclk/reset/power） | O201 |
| MIPI | MIPI_CSI0_RX_D0N | AG34 | Linux | — | disabled | csi2_dphy0 + mipi0_csi2 + mipim0_camera3_clk | CSI0 graph / IMX415 endpoint | okay (pipeline); sensor disabled | Excel 要求 CSI0 四 lane；Linux 专用入口补四 lane graph，sensor 电源/时钟待实测 | 是（pipeline）；sensor 否（待确认） | 是（lane/clock/power/sensor） | P202 |
| MIPI | MIPI_CSI0_RX_D0P | AG33 | Linux | — | disabled | csi2_dphy0 + mipi0_csi2 + mipim0_camera3_clk | CSI0 graph / IMX415 endpoint | okay (pipeline); sensor disabled | Excel 要求 CSI0 四 lane；Linux 专用入口补四 lane graph，sensor 电源/时钟待实测 | 是（pipeline）；sensor 否（待确认） | 是（lane/clock/power/sensor） | P203 |
| MIPI | MIPI_CSI0_RX_D1N | AH34 | Linux | — | disabled | csi2_dphy0 + mipi0_csi2 + mipim0_camera3_clk | CSI0 graph / IMX415 endpoint | okay (pipeline); sensor disabled | Excel 要求 CSI0 四 lane；Linux 专用入口补四 lane graph，sensor 电源/时钟待实测 | 是（pipeline）；sensor 否（待确认） | 是（lane/clock/power/sensor） | P204 |
| MIPI | MIPI_CSI0_RX_D1P | AH33 | Linux | — | disabled | csi2_dphy0 + mipi0_csi2 + mipim0_camera3_clk | CSI0 graph / IMX415 endpoint | okay (pipeline); sensor disabled | Excel 要求 CSI0 四 lane；Linux 专用入口补四 lane graph，sensor 电源/时钟待实测 | 是（pipeline）；sensor 否（待确认） | 是（lane/clock/power/sensor） | P205 |
| MIPI | MIPI_CSI0_RX_D2N | AK34 | Linux | — | disabled | csi2_dphy0 + mipi0_csi2 + mipim0_camera3_clk | CSI0 graph / IMX415 endpoint | okay (pipeline); sensor disabled | Excel 要求 CSI0 四 lane；Linux 专用入口补四 lane graph，sensor 电源/时钟待实测 | 是（pipeline）；sensor 否（待确认） | 是（lane/clock/power/sensor） | P206 |
| MIPI | MIPI_CSI0_RX_D2P | AK33 | Linux | — | disabled | csi2_dphy0 + mipi0_csi2 + mipim0_camera3_clk | CSI0 graph / IMX415 endpoint | okay (pipeline); sensor disabled | Excel 要求 CSI0 四 lane；Linux 专用入口补四 lane graph，sensor 电源/时钟待实测 | 是（pipeline）；sensor 否（待确认） | 是（lane/clock/power/sensor） | P207 |
| MIPI | MIPI_CSI0_RX_D3N | AL34 | Linux | — | disabled | csi2_dphy0 + mipi0_csi2 + mipim0_camera3_clk | CSI0 graph / IMX415 endpoint | okay (pipeline); sensor disabled | Excel 要求 CSI0 四 lane；Linux 专用入口补四 lane graph，sensor 电源/时钟待实测 | 是（pipeline）；sensor 否（待确认） | 是（lane/clock/power/sensor） | P208 |
| MIPI | MIPI_CSI0_RX_D3P | AL33 | Linux | — | disabled | csi2_dphy0 + mipi0_csi2 + mipim0_camera3_clk | CSI0 graph / IMX415 endpoint | okay (pipeline); sensor disabled | Excel 要求 CSI0 四 lane；Linux 专用入口补四 lane graph，sensor 电源/时钟待实测 | 是（pipeline）；sensor 否（待确认） | 是（lane/clock/power/sensor） | P209 |
| MIPI | MIPI_CSI0_RX_CLK0N | AJ34 | Linux | — | disabled | csi2_dphy0 + mipi0_csi2 + mipim0_camera3_clk | CSI0 graph / IMX415 endpoint | okay (pipeline); sensor disabled | Excel 要求 CSI0 四 lane；Linux 专用入口补四 lane graph，sensor 电源/时钟待实测 | 是（pipeline）；sensor 否（待确认） | 是（lane/clock/power/sensor） | P210 |
| MIPI | MIPI_CSI0_RX_CLK0P | AJ33 | Linux | — | disabled | csi2_dphy0 + mipi0_csi2 + mipim0_camera3_clk | CSI0 graph / IMX415 endpoint | okay (pipeline); sensor disabled | Excel 要求 CSI0 四 lane；Linux 专用入口补四 lane graph，sensor 电源/时钟待实测 | 是（pipeline）；sensor 否（待确认） | 是（lane/clock/power/sensor） | P211 |
| MIPI | MIPI_CSI0_RX_CLK1N | AM34 | Linux | — | disabled | csi2_dphy0 + mipi0_csi2 + mipim0_camera3_clk | CSI0 graph / IMX415 endpoint | okay (pipeline); sensor disabled | Excel 要求 CSI0 四 lane；Linux 专用入口补四 lane graph，sensor 电源/时钟待实测 | 是（pipeline）；sensor 否（待确认） | 是（lane/clock/power/sensor） | P212 |
| MIPI | MIPI_CSI0_RX_CLK1P | AM33 | Linux | — | disabled | csi2_dphy0 + mipi0_csi2 + mipim0_camera3_clk | CSI0 graph / IMX415 endpoint | okay (pipeline); sensor disabled | Excel 要求 CSI0 四 lane；Linux 专用入口补四 lane graph，sensor 电源/时钟待实测 | 是（pipeline）；sensor 否（待确认） | 是（lane/clock/power/sensor） | P213 |
| MIPI | MIPI_CAMERA3_CLK_M0 | F24 | 未标注 | M0 | disabled | csi2_dphy0 + mipi0_csi2 + mipim0_camera3_clk | CSI0 graph / IMX415 endpoint | okay (pipeline); sensor disabled | Excel 要求 CSI0 四 lane；Linux 专用入口补四 lane graph，sensor 电源/时钟待实测 | 是（pipeline）；sensor 否（待确认） | 是（lane/clock/power/sensor） | P214 |

## 关键冲突和兼容处理

- UART3：Excel 为 M2，EVB7 SylixOS 入口为 M0；Linux 专用 dtsi 使用 `uart3m2_xfer`，节点仍按所属系统 disabled。
- CAN1：Excel 为 M1，EVB7 入口为 M0；Linux 专用 dtsi 使用 `can1m1_pins`，节点仍按所属系统 disabled。
- GMAC0/GMAC1：Excel 两组 RGMII 全量保留，Linux 节点均打开；PHY 地址、reset GPIO、TX/RX delay 需原理图/实测。
- HDMI TX0：Linux 入口打开 `hdmi0`、`hdptxphy_hdmi0`、`route_hdmi0`，并绑定 `hdmim0_tx0_*`。
- HDMI RX：Linux 入口打开 `hdmirx_ctrler`，绑定 `hdmim1_rx`，补 `hdmirx-det-gpios`；HPD/CEC/DET 极性仍需原理图确认。
- PCIe 3.0 x4：打开 `pcie30phy` aggregation 和 `pcie3x4`，绑定 `pcie30x4m1_pins`；reset、refclk、3.3 V 电源待确认。
- MIPI CSI0：建立 DPHY→CSI host→RKCIF 四 lane graph；IMX415 sensor 节点保留 endpoint 但 disabled，等待 sensor、电源、时钟和 lane 实测。
- USB Type-C：PHY、role switch、PD 控制器、VBUS 分开；当前 connector/role graph 可编译，VBUS enable GPIO 和 HUSB311 地址待确认。
- `SDMMC_DET_L`：Linux 节点 disabled，描述使用 active-low；Excel/原理图必须最终确认，不能按节点名称单独推断。
- 黄色 GPIO：没有 Linux 消费者的引脚未分配给 Wi-Fi、蓝牙、PCIe、MIPI 或电源节点。AP6398S 仅在板型 overlay 中提供固件。

## 未决项分类

| 类别 | 当前处理 |
| --- | --- |
| 需要原理图确认 | GMAC PHY/reset/delay、SDMMC_DET_L、USB VBUS/PD、HDMI HPD/CEC/DET、PCIe reset/refclk/power、MIPI sensor/clock/lane、所有外设电气方向 |
| 需要 U-Boot/DDR 确认 | EVB7 `MiniLoaderAll.bin`、`uboot.img`、`syboot.img`、DDR/TPL 和最终 loader；第一阶段不接入 Linux 构建 |
| 需要实机验证 | 双网口链路、HDMI RX/TX、PCIe FPGA link、USB-C role/DP altmode、MIPI capture、AP6398S Wi-Fi/蓝牙 |
| 暂按 Excel 推断 | 所有黄色 mux、所属系统和业务用途；矩阵中的 disabled 仅表达 Linux 第一阶段归属，不否定物理存在 |

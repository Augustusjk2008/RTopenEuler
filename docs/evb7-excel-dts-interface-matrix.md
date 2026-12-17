# RK1 接口与芯片引脚对照表

**文档目的**　根据原理图和 Excel，查出一根信号线接到芯片哪里，以及 Linux 应使用哪一组引脚。

**适用读者**　负责板卡接线、硬件配置和台架测试的人员。

**所属部门（项目分工）**　内核与实时移植组维护板级配置。硬件和 FPGA 联调人员核对实际接线。

**主要内容**　列出 98 条接口信号和 12 条板载存储信号，并说明调试口、网口和启动存储接到哪里。

## 怎样查一根线

以 UART0 的发送线为例。Excel 的 `C34` 写着 `UART0_TX_M2`。`TX` 表示从芯片发出，`AL29` 是芯片底面焊球的位置。`M2` 是这组引脚的选择编号，对应 Linux 硬件配置（设备树）里的 `&uart0 / uart0m2_xfer`。下一行 `C35` 是接收线 `RX`，球位为 `AL28`。两根线经过可编程逻辑芯片（FPGA）后才到实际接线处。

数据来自 `RK3588对外设备树接口表_最终版_电路图冲突标注后修改.xlsx` 的 `Sheet1`。“原表系统”照录工作簿，本版启用的控制器统一由 RK1 的 openEuler 管理。表中选用黄色信号，另计已经沿 U24 电平转换芯片对图确认的两条绿色 I²C4 信号。Excel 的 12 个 eMMC 球位留空，对照表从核心板原理图第 4 页补齐。

## 到板上哪里找

| 接口 | 实际接线或使用方法 |
| --- | --- |
| 串口 UART | 按接口需求，Linux 调试口用 UART2 M0（`ttyS2`），即主板图第 2 页 J56 上的 `UART2_*_M0_DEBUG`，速率 1500000，8 位数据、无校验、1 位停止位（8N1）。其余九路经 FPGA 引出供业务设备使用，YF3.5、YF4.0 的 UART0 接数传。最早的开机日志从哪里输出还要看启动固件和 FPGA。 |
| 器件总线 SPI、I²C | SPI0、SPI1 都选 M2，每组有两根片选线，用于指定本次通信的器件。惯性测量单元由应用通过 spidev 访问：SPI0 CS0 接主 IMU ICM20602（`/dev/spidev0.0`），SPI1 CS0、CS1 接从 IMU ICM42605、ICM42688（`/dev/spidev1.0`、`/dev/spidev1.1`）。设备树把三个设备的最高速率设为 10 MHz，这也是 spidev 的默认传输速率，应用按器件手册设置模式和更低的速率。I²C2、3、4、6 分别选 M3、M0、M4、M1。现有 rk3x I²C 驱动靠中断通知或主动查询来收发数据。由控制器直接搬运数据（DMA）这一项尚无 I²C 实测结果。 |
| USB0、USB1 | 两路 USB 3.0 Type-C 控制器。USB0 保持主机/设备双角色，用于升级和预留外设。USB1 接激光雷达网口，固定为主机。主板图第 5 页的 J194 只画出 USB1 的 D+/D− 两根 USB 2.0 数据线，高速线出口和正反插要用实物确认。 |
| CAN0、CAN1 | RK2603 的 CAN0 选 M0（T28/T31）接电调，CAN1 选 M1（AM25/AK25）接电池 BMS，经 FPGA 后由主板 CAN 收发器引出。Linux 网卡名为 `can0`、`can1`，用 `ip link` 设置波特率，镜像带 can-utils。CAN 引脚不计入下表的 98 条信号，由校验脚本另查是否与其他接口冲突。 |
| NET2、NET3 | 电源板图第 4 页的 U8、U9 各有一颗 CH397A，将 USB2、USB3 两路主机接口分别转为 NET2、NET3 的 10/100 Mbit/s 网口。Linux 按芯片实际报告的 USB 模式选网卡驱动，CDC-ECM 模式使用 `cdc_ether`。 |
| NET1、板内网 | RK1 的 GMAC1 通过 RTL8211FI 网口芯片接面板 NET1，GMAC0 通过另一颗同型芯片接 RK2。两颗芯片各有独立的管理总线（MDIO），地址均为 1。图中时钟由网口芯片的 CLKOUT 送回 MCLKINOUT，芯片与网口间的 RGMII 信号时序仍需实测。 |
| 板载存储 eMMC | Linux 将 `mmc0` 分配给焊在板上的 8 位 eMMC。项目镜像的第 1 分区放启动文件，第 2 分区存放 ext4 根文件系统。HDMI、PCIe、摄像头和可移除 SD 卡在本版验收范围以外。 |

## 信号数量

| 接口 | 信号数 |
| --- | ---: |
| GMAC | 32 |
| UART | 20 |
| SPI | 10 |
| I2C | 8 |
| eMMC | 12 |
| USB | 28 |

## 按 Excel 单元格核对

| 接口 | 信号 | RK3588 球位 | 原表系统 | 配置或接线 | 原表位置 |
| --- | --- | --- | --- | --- | --- |
| GMAC | GMAC0_RXD0 | AD32 | Linux | &gmac0 / gmac0_rx_bus2 | B2 |
| GMAC | GMAC0_RXD1 | AD31 | Linux | &gmac0 / gmac0_rx_bus2 | B3 |
| GMAC | GMAC0_RXD2 | AC32 | Linux | &gmac0 / gmac0_rgmii_bus | B4 |
| GMAC | GMAC0_RXD3 | AC31 | Linux | &gmac0 / gmac0_rgmii_bus | B5 |
| GMAC | GMAC0_TXD0 | AD33 | Linux | &gmac0 / gmac0_tx_bus2 | B6 |
| GMAC | GMAC0_TXD1 | AD34 | Linux | &gmac0 / gmac0_tx_bus2 | B7 |
| GMAC | GMAC0_TXD2 | AC33 | Linux | &gmac0 / gmac0_rgmii_bus | B8 |
| GMAC | GMAC0_TXD3 | AC34 | Linux | &gmac0 / gmac0_rgmii_bus | B9 |
| GMAC | GMAC0_RXDV_CRS | AE31 | Linux | &gmac0 / gmac0_rx_bus2 | B10 |
| GMAC | GMAC0_RXCLK | AE32 | Linux | &gmac0 / gmac0_rgmii_clk | B11 |
| GMAC | GMAC0_TXEN | AE34 | Linux | &gmac0 / gmac0_tx_bus2 | B12 |
| GMAC | GMAC0_TXCLK | AE33 | Linux | &gmac0 / gmac0_rgmii_clk | B13 |
| GMAC | GMAC0_MDIO | AB33 | Linux | &gmac0 / gmac0_miim | B14 |
| GMAC | GMAC0_MDC | AB34 | Linux | &gmac0 / gmac0_miim | B15 |
| GMAC | GMAC0_MCLKINOUT | AF34 | Linux | &gmac0 / gmac0_clkinout | B16 |
| GMAC | GMAC0_RSTn | AJ24 | Linux | &gmac0 / PHY 复位 GPIO3_C7 低有效 | B17 |
| GMAC | GMAC1_RXD0 | AG29 | Linux | &gmac1 / gmac1_rx_bus2 | B18 |
| GMAC | GMAC1_RXD1 | AG28 | Linux | &gmac1 / gmac1_rx_bus2 | B19 |
| GMAC | GMAC1_RXD2 | AD27 | Linux | &gmac1 / gmac1_rgmii_bus | B20 |
| GMAC | GMAC1_RXD3 | AE27 | Linux | &gmac1 / gmac1_rgmii_bus | B21 |
| GMAC | GMAC1_TXD0 | AC28 | Linux | &gmac1 / gmac1_tx_bus2 | B22 |
| GMAC | GMAC1_TXD1 | AC29 | Linux | &gmac1 / gmac1_tx_bus2 | B23 |
| GMAC | GMAC1_TXD2 | AA29 | Linux | &gmac1 / gmac1_rgmii_bus | B24 |
| GMAC | GMAC1_TXD3 | AA30 | Linux | &gmac1 / gmac1_rgmii_bus | B25 |
| GMAC | GMAC1_RXDV_CRS | AH29 | Linux | &gmac1 / gmac1_rx_bus2 | B26 |
| GMAC | GMAC1_RXCLK | AH30 | Linux | &gmac1 / gmac1_rgmii_clk | B27 |
| GMAC | GMAC1_TXEN | AD29 | Linux | &gmac1 / gmac1_tx_bus2 | B28 |
| GMAC | GMAC1_TXCLK | AD28 | Linux | &gmac1 / gmac1_rgmii_clk | B29 |
| GMAC | GMAC1_MDIO | Y30 | Linux | &gmac1 / gmac1_miim | B30 |
| GMAC | GMAC1_MDC | Y31 | Linux | &gmac1 / gmac1_miim | B31 |
| GMAC | GMAC1_MCLKINOUT | AE29 | Linux | &gmac1 / gmac1_clkinout | B32 |
| GMAC | GMAC1_RSTn | AA28 | Linux | &gmac1 / PHY 复位 GPIO3_B7 低有效 | B33 |
| UART | UART0_TX_M2 | AL29 | SylixOS | &uart0 / uart0m2_xfer | C34 |
| UART | UART0_RX_M2 | AL28 | SylixOS | &uart0 / uart0m2_xfer | C35 |
| UART | UART1_TX_M1 | E26 | SylixOS | &uart1 / uart1m1_xfer | C36 |
| UART | UART1_RX_M1 | E27 | SylixOS | &uart1 / uart1m1_xfer | C37 |
| UART | UART2_TX_M0 | P29 | SylixOS | &uart2 / uart2m0_xfer | C38 |
| UART | UART2_RX_M0 | R29 | SylixOS | &uart2 / uart2m0_xfer | C39 |
| UART | UART3_TX_M2 | AK27 | SylixOS | &uart3 / uart3m2_xfer | C40 |
| UART | UART3_RX_M2 | AL27 | SylixOS | &uart3 / uart3m2_xfer | C41 |
| UART | UART4_TX_M1 | AG23 | SylixOS | &uart4 / uart4m1_xfer | C42 |
| UART | UART4_RX_M1 | AH24 | SylixOS | &uart4 / uart4m1_xfer | C43 |
| UART | UART5_TX_M1 | AH26 | SylixOS | &uart5 / uart5m1_xfer | C44 |
| UART | UART5_RX_M1 | AH25 | SylixOS | &uart5 / uart5m1_xfer | C45 |
| UART | UART6_TX_M1 | A25 | SylixOS | &uart6 / uart6m1_xfer | C46 |
| UART | UART6_RX_M1 | A24 | SylixOS | &uart6 / uart6m1_xfer | C47 |
| UART | UART7_TX_M0 | AB30 | SylixOS | &uart7 / uart7m0_xfer | C48 |
| UART | UART7_RX_M0 | AB31 | SylixOS | &uart7 / uart7m0_xfer | C49 |
| UART | UART8_TX_M0 | AK26 | SylixOS | &uart8 / uart8m0_xfer | C50 |
| UART | UART8_RX_M0 | AL24 | SylixOS | &uart8 / uart8m0_xfer | C51 |
| UART | UART9_TX_M2 | AB28 | SylixOS | &uart9 / uart9m2_xfer | C52 |
| UART | UART9_RX_M2 | AA27 | SylixOS | &uart9 / uart9m2_xfer | C53 |
| SPI | SPI0_CLK_M2 | D27 | SylixOS | &spi0 / spi0m2_pins | D54 |
| SPI | SPI0_MOSI_M2 | D26 | SylixOS | &spi0 / spi0m2_pins | D55 |
| SPI | SPI0_MISO_M2 | D25 | SylixOS | &spi0 / spi0m2_pins | D56 |
| SPI | SPI0_CS0_M2 | E24 | SylixOS | &spi0 / spi0m2_cs0 | D57 |
| SPI | SPI0_CS1_M2 | E25 | SylixOS | &spi0 / spi0m2_cs1 | D58 |
| SPI | SPI1_CLK_M2 | F28 | SylixOS | &spi1 / spi1m2_pins | D59 |
| SPI | SPI1_MOSI_M2 | F27 | SylixOS | &spi1 / spi1m2_pins | D60 |
| SPI | SPI1_MISO_M2 | F26 | SylixOS | &spi1 / spi1m2_pins | D61 |
| SPI | SPI1_CS0_M2 | E28 | SylixOS | &spi1 / spi1m2_cs0 | D62 |
| SPI | SPI1_CS1_M2 | G26 | SylixOS | &spi1 / spi1m2_cs1 | D63 |
| I2C | I2C2_SCL_M3 | D30 | SylixOS | &i2c2 / i2c2m3_xfer | E64 |
| I2C | I2C2_SDA_M3 | E30 | SylixOS | &i2c2 / i2c2m3_xfer | E65 |
| I2C | I2C3_SCL_M0 | G27 | SylixOS | &i2c3 / i2c3m0_xfer | E66 |
| I2C | I2C3_SDA_M0 | G29 | SylixOS | &i2c3 / i2c3m0_xfer | E67 |
| I2C | I2C4_SDA_M4 | D29 | SylixOS | &i2c4 / i2c4m4_xfer | E68 |
| I2C | I2C4_SCL_M4 | E29 | SylixOS | &i2c4 / i2c4m4_xfer | E69 |
| I2C | I2C6_SDA_M1 | F30 | SylixOS | &i2c6 / i2c6m1_xfer | E70 |
| I2C | I2C6_SCL_M1 | E31 | SylixOS | &i2c6 / i2c6m1_xfer | E71 |
| eMMC | eMMC_D0 | Y33 | SylixOS | &sdhci / emmc_bus8 | H76 |
| eMMC | eMMC_D1 | W33 | SylixOS | &sdhci / emmc_bus8 | H77 |
| eMMC | eMMC_D2 | V32 | SylixOS | &sdhci / emmc_bus8 | H78 |
| eMMC | eMMC_D3 | AA33 | SylixOS | &sdhci / emmc_bus8 | H79 |
| eMMC | eMMC_D4 | Y32 | SylixOS | &sdhci / emmc_bus8 | H80 |
| eMMC | eMMC_D5 | AA32 | SylixOS | &sdhci / emmc_bus8 | H81 |
| eMMC | eMMC_D6 | W32 | SylixOS | &sdhci / emmc_bus8 | H82 |
| eMMC | eMMC_D7 | V33 | SylixOS | &sdhci / emmc_bus8 | H83 |
| eMMC | eMMC_CMD | W34 | SylixOS | &sdhci / emmc_cmd | H84 |
| eMMC | eMMC_CLKOUT | V34 | SylixOS | &sdhci / emmc_clk | H85 |
| eMMC | eMMC_DATA_STROBE | Y34 | SylixOS | &sdhci / emmc_data_strobe | H86 |
| eMMC | eMMC_RSTn | AA34 | SylixOS | &sdhci / emmc_rstnout | H87 |
| USB | TYPEC0_OTG_DP | AL12 | Linux | &usbdrd_dwc3_0 / u2phy0_otg | L129 |
| USB | TYPEC0_OTG_DM | AM12 | Linux | &usbdrd_dwc3_0 / u2phy0_otg | L130 |
| USB | TYPEC0_SBU1 | AL15 | Linux | Type-C0 SBU 辅助线（DP 未纳入数据口验收） | L131 |
| USB | TYPEC0_SBU2 | AM15 | Linux | Type-C0 SBU 辅助线（DP 未纳入数据口验收） | L132 |
| USB | TYPEC0_SSTX1P | AP14 | Linux | &usbdrd_dwc3_0 / usbdp_phy0_u3 | L133 |
| USB | TYPEC0_SSTX1N | AN14 | Linux | &usbdrd_dwc3_0 / usbdp_phy0_u3 | L134 |
| USB | TYPEC0_SSRX1P | AN13 | Linux | &usbdrd_dwc3_0 / usbdp_phy0_u3 | L135 |
| USB | TYPEC0_SSRX1N | AP13 | Linux | &usbdrd_dwc3_0 / usbdp_phy0_u3 | L136 |
| USB | TYPEC0_SSTX2P | AP16 | Linux | &usbdrd_dwc3_0 / usbdp_phy0_u3 | L137 |
| USB | TYPEC0_SSTX2N | AN16 | Linux | &usbdrd_dwc3_0 / usbdp_phy0_u3 | L138 |
| USB | TYPEC0_SSRX2P | AN15 | Linux | &usbdrd_dwc3_0 / usbdp_phy0_u3 | L139 |
| USB | TYPEC0_SSRX2N | AP15 | Linux | &usbdrd_dwc3_0 / usbdp_phy0_u3 | L140 |
| USB | TYPEC1_OTG_DP | AK9 | Linux | &usbdrd_dwc3_1 / u2phy1_otg | L141 |
| USB | TYPEC1_OTG_DM | AL9 | Linux | &usbdrd_dwc3_1 / u2phy1_otg | L142 |
| USB | TYPEC1_SBU1 | AL10 | Linux | Type-C1 SBU 辅助线（DP 未纳入数据口验收） | L143 |
| USB | TYPEC1_SBU2 | AM10 | Linux | Type-C1 SBU 辅助线（DP 未纳入数据口验收） | L144 |
| USB | TYPEC1_SSTX1P | AP9 | Linux | &usbdrd_dwc3_1 / usbdp_phy1_u3 | L145 |
| USB | TYPEC1_SSTX1N | AN9 | Linux | &usbdrd_dwc3_1 / usbdp_phy1_u3 | L146 |
| USB | TYPEC1_SSRX1P | AN8 | Linux | &usbdrd_dwc3_1 / usbdp_phy1_u3 | L147 |
| USB | TYPEC1_SSRX1N | AP8 | Linux | &usbdrd_dwc3_1 / usbdp_phy1_u3 | L148 |
| USB | TYPEC1_SSTX2P | AP11 | Linux | &usbdrd_dwc3_1 / usbdp_phy1_u3 | L149 |
| USB | TYPEC1_SSTX2N | AN11 | Linux | &usbdrd_dwc3_1 / usbdp_phy1_u3 | L150 |
| USB | TYPEC1_SSRX2P | AN10 | Linux | &usbdrd_dwc3_1 / usbdp_phy1_u3 | L151 |
| USB | TYPEC1_SSRX2N | AP10 | Linux | &usbdrd_dwc3_1 / usbdp_phy1_u3 | L152 |
| USB | USB20_HOST0_DP | AK6 | Linux | &usb_host0_ehci/ohci / u2phy2_host / U8 / NET2 | L153 |
| USB | USB20_HOST0_DM | AL6 | Linux | &usb_host0_ehci/ohci / u2phy2_host / U8 / NET2 | L154 |
| USB | USB20_HOST1_DP | AL7 | Linux | &usb_host1_ehci/ohci / u2phy3_host / U9 / NET3 | L155 |
| USB | USB20_HOST1_DM | AM7 | Linux | &usb_host1_ehci/ohci / u2phy3_host / U9 / NET3 | L156 |

本表由 `python3 tools/evb7_excel_matrix.py` 生成。维护说明文字时应同步修改生成脚本。

## 变更记录

- 2026-11-28　补充读者和项目分工。增加 UART0 的查表示例，将实物接线说明移到逐行明细之前。
- 2026-12-01　按接口需求改用 UART2 作调试口，补充 IMU 的 spidev 设备、USB1 固定主机和 CAN0/CAN1。SPI 设备最高速率定为 10 MHz。

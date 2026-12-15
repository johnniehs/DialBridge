// 集中定义屏板外设连接引脚。
// 这些数值对应当前板型布线，不是任意可用的通用引脚。
// 更换板型时应核对原理图与外设驱动，不能只按引脚名字猜测替换。
#pragma once

// 选择 AXP2101 电源芯片的库配置，不是 GPIO 编号。
#define XPOWERS_CHIP_AXP2101

// LCD_SDIO0：屏幕 QSPI 数据线 0，GPIO 4。
#define LCD_SDIO0 4
// LCD_SDIO1：屏幕 QSPI 数据线 1，GPIO 5。
#define LCD_SDIO1 5
// LCD_SDIO2：屏幕 QSPI 数据线 2，GPIO 6。
#define LCD_SDIO2 6
// LCD_SDIO3：屏幕 QSPI 数据线 3，GPIO 7。
#define LCD_SDIO3 7
// LCD_SCLK：屏幕 QSPI 时钟线，GPIO 38。
#define LCD_SCLK 38
// LCD_RESET：屏幕硬件复位线，GPIO 1。
#define LCD_RESET 1
// LCD_CS：屏幕片选线，GPIO 12。
#define LCD_CS 12
// LCD_WIDTH：逻辑屏幕宽度，466 像素。
// 不是物理毫米。
#define LCD_WIDTH 466
// LCD_HEIGHT：逻辑屏幕高度，466 像素。
// 圆形外不可见角落仍在逻辑坐标内。
#define LCD_HEIGHT 466

// 触摸与共享 I2C 引脚。
// IIC_SDA：共用 I2C 数据线，GPIO 15，连接触摸和电源等外设。
#define IIC_SDA 15
// IIC_SCL：共用 I2C 时钟线，GPIO 14。
#define IIC_SCL 14
// TP_INT：触摸芯片中断线，GPIO 11。
#define TP_INT 11
// TP_RST：触摸芯片复位线，GPIO 2。
#define TP_RST 2

// PIN_ES7210_BCLK：音频位时钟引脚，GPIO 9，当前仪表未启用录音。
#define PIN_ES7210_BCLK 9
// PIN_ES7210_LRCK：音频左右声道时钟引脚，GPIO 45。
#define PIN_ES7210_LRCK 45
// PIN_ES7210_DIN：音频输入数据引脚，GPIO 10。
#define PIN_ES7210_DIN 10
// PIN_ES7210_MCLK：音频主时钟引脚，GPIO 16。
#define PIN_ES7210_MCLK 16
// PIN_ES8311_DOUT：音频输出数据引脚，GPIO 8。
#define PIN_ES8311_DOUT 8

// PA：功放控制引脚，GPIO 46。
// 此定义本身不会使功放开启。
#define PA 46

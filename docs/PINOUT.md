# FS6818 M4 扩展接口表

## J14/J16 扩展口引脚

| 引脚 | J16 信号 | 6818资源 | J14 信号 | 6818资源 |
|------|---------|----------|---------|----------|
| 1 | VCC3P3 | — | VCC3P3 | — |
| 2 | GPIOC8 | GPIO | MCU_CAM1_D6 | GPIOB8 |
| 3 | MCU_SPI0_TXD | GPIOC31 | **ADC5** | ADC ch5 |
| 4 | WIFI_CHIP_EN | GPIOC7 | **MCU_SCL_2** | GPIOD6/SCL2 |
| 5 | MCU_SPI0_CLK | GPIOC29 | **ADC6** | ADC ch6 |
| 6 | MCU_SPI0_RXD | GPIOD0/PWM3 | **MCU_SDA_2** | GPIOD7/SDA2 |
| 7 | MCU_SPI0_FRM | GPIOC30 | **ADC7** | ADC ch7 |
| 8 | MCU_CAMERA_PD | GPIOC6 | MCU_TSI_ERR1 | GPIOC1 |
| 9 | GND | — | GND | — |
| 10 | DC5V | — | DC5V | — |

---

## 传感器板 (Arduino-传感器板)

| 设备 | 标号 | 引脚 | 6818资源 | 代码设备路径 |
|------|------|------|----------|-------------|
| 烟雾 | AD4 | J16-3 | **ADC5** | `/dev/adc` ch5 |
| 光强 | AD2 | J16-5 | **ADC6** | `/dev/adc` ch6 |
| 火焰 | AD3 | J16-5 | **ADC6** | `/dev/adc` ch6 |
| 酒精 | AD1 | J16-7 | **ADC7** | `/dev/adc` ch7 |
| 温度 | SCL | J16-4 | GPIOD6/SCL2 | I2C (LM75A) |
| 温度 | SDA | J16-6 | GPIOD7/SDA2 | I2C (LM75A) |
| 蜂鸣器 | D15 | J14-5 | GPIOC29 | `/sys/.../pwm.2` |
| 光电 | D14 | J16-8 | GPIOC1 | GPIO |
| 继电器 | D16 | J14-7 | GPIOC30 | `/dev/relay` |
| 红外 | D2 | J16-8 | GPIOC1 | `/dev/infrared` |

> 注意：光电 D14 和 红外 D2 共享 J16-8(SPIOC1)，光强 AD2 和 火焰 AD3 共享 J16-5(ADC6)

---

## 电机板 (Arduino-电机板)

| 设备 | 标号 | 引脚 | 6818资源 | 代码设备路径 |
|------|------|------|----------|-------------|
| 步进电机 | D8/D9/D10/D11 | J14-7/8/4/5 | GPIOC30/C6/C7/C29 | `/dev/stepper` |
| 舵机 | D6 | J14-4 | GPIOC7 | `/dev/servo` |
| 直流电机(风扇) | D13/D12 | J14-7/8 | GPIOC30/C6 | `/dev/dc_motor` |
| 调速 | SCL/SDA | J16-4/6 | SCL2/SDA2 | I2C PWM |

---

## 设备路径汇总

| 外设 | 用户态路径 | 操作 |
|------|----------|------|
| LED1~8 | `/sys/class/leds/led{N}/brightness` | 0=亮 1=灭 |
| 蜂鸣器 | `/sys/devices/platform/pwm/pwm.2` | 写 "频率,占空比" |
| ADC | `/dev/adc` | ioctl选通道(ch5/6/7), read 2字节 |
| 风扇 | `/dev/dc_motor` | ioctl |
| 舵机 | `/dev/servo` | ioctl |
| 步进电机 | `/dev/stepper` | ioctl |
| 继电器 | `/dev/relay` | ioctl |
| 红外 | `/dev/infrared` | read int |
| DHT11 | `/dev/dht11` | read 4字节 (主板上?) |
| I2C | `/dev/i2c-?` | LM75A 温度传感器 |

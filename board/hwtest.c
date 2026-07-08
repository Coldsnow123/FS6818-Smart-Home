/**
 * hwtest.c — FS6818 M4 外设测试 (ioctl 已验证)
 * 编译: arm-linux-gcc -std=gnu99 -o hwtest hwtest.c
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <linux/i2c-dev.h>

/* ── 已验证的 ioctl ── */
#define MY_IO(a,b) ((a)<<8|(b))

#define MOTOR_ON   MY_IO('D', 0)
#define MOTOR_OFF  MY_IO('D', 1)
#define SV(n)      MY_IO('S', n)
#define RELAY_ON   MY_IO('R', 0)
#define RELAY_OFF  MY_IO('R', 1)

/* ADC (基于官方驱动 adc_driver.h) */
#define SET_CHANNEL    MY_IO('A', 0)   /* _IO('A',0) */
#define ADC_CH_SMOKE   5               /* 烟雾 AD4 → ADC5 */
#define ADC_CH_LIGHT   6               /* 光强/火焰 → ADC6 */
#define ADC_CH_ALCOHOL 7               /* 酒精 AD1 → ADC7 */

/* ── LED ── */
static void led(int n, int on) {
    char p[64]; snprintf(p, sizeof(p), "/sys/class/leds/led%d/brightness", n);
    int fd = open(p, O_WRONLY);
    if (fd >= 0) { write(fd, on ? "0" : "1", 1); close(fd); }
}

int main(void) {
    printf("========================================\n");
    printf("  FS6818 M4 外设测试 (ioctl已确认)\n");
    printf("========================================\n\n");

    /* 1. LED */
    printf("[1] LED 闪烁\n");
    for (int i = 1; i <= 3; i++) { led(i,1); usleep(150000); led(i,0); usleep(50000); }

    /* 2. 蜂鸣器 */
    printf("[2] 蜂鸣器\n");
    int bz = open("/sys/devices/platform/pwm/pwm.2", O_WRONLY);
    if (bz >= 0) { write(bz, "2500,50",7); usleep(200000); write(bz,"0,0",3); close(bz); printf("  OK\n"); }

    /* 3. ADC — 扫描全部8通道 */
    printf("[3] ADC 全通道扫描 (0-7)\n");
    int adc = open("/dev/adc", O_RDWR);
    if (adc >= 0) {
        const char *nm[] = {"ch0","ch1","ch2","ch3","ch4",
                            "烟雾ch5","光强/火焰ch6","酒精ch7"};
        for (int i = 0; i < 8; i++) {
            ioctl(adc, SET_CHANNEL, i);
            int data = 0;
            int n = read(adc, &data, sizeof(data));
            if (n == (int)sizeof(data))
                printf("  %s = %4d (%.3fV)\n", nm[i], data&0xFFF, 1.8*(data&0xFFF)/4096.0);
            else
                printf("  %s: read=%d\n", nm[i], n);
        }
        close(adc);
    } else printf("  /dev/adc MISS\n");

    /* 4. 继电器 (先测，避免 GPIOC30 与电机冲突) */
    printf("[4] 继电器\n");
    int r = open("/dev/relay", O_RDWR);
    if (r >= 0) { printf("  吸合..."); ioctl(r, RELAY_ON); sleep(1); printf("断开\n"); ioctl(r, RELAY_OFF); close(r); }

    /* 5. 舵机 */
    printf("[5] 舵机 S0~S4\n");
    int s = open("/dev/servo", O_RDWR);
    if (s >= 0) {
        for (int i = 0; i < 5; i++) { printf("  S%d ", i); ioctl(s, SV(i)); usleep(600000); }
        printf("\n"); close(s);
    }

    /* 6. 直流电机 (最后测，避免 GPIOC30 被继电器/步进干扰) */
    printf("[6] 直流电机 D0=ON D1=OFF\n");
    int m = open("/dev/dc_motor", O_RDWR);
    if (m >= 0) { printf("  ON..."); ioctl(m, MOTOR_ON); sleep(2); printf("OFF\n"); ioctl(m, MOTOR_OFF); close(m); }

    /* 7. 步进电机 — 跳过 */

    /* 8. 光电开关 (GPIOC1 → /dev/light_E 或 GPIO sysfs) */
    printf("[9] 光电开关\n");
    int le = open("/dev/light_E", O_RDONLY);
    if (le >= 0) {
        char v; read(le, &v, 1);
        printf("  /dev/light_E = %d (%s)\n", v, v ? "遮挡" : "通光");
        close(le);
    } else {
        /* 回退: 试 sysfs GPIO */
        printf("  /dev/light_E MISS, 试 GPIO65...\n");
        int g = open("/sys/class/gpio/gpio65/value", O_RDONLY);
        if (g < 0) {
            /* 导出 GPIO65 (GPIOC1) */
            int exp = open("/sys/class/gpio/export", O_WRONLY);
            if (exp >= 0) { write(exp, "65", 2); close(exp); usleep(100000); }
            g = open("/sys/class/gpio/gpio65/value", O_RDONLY);
        }
        if (g >= 0) { char v; read(g, &v, 1); printf("  GPIO65=%c (%s)\n", v, v=='1'?"高":"低"); close(g); }
        else printf("  GPIO65 不通\n");
    }

    /* 9. I2C — 仅确认总线存在 */
    printf("[9] I2C-2\n");
    int i2 = open("/dev/i2c-2", O_RDWR);
    printf("  %s\n", i2 >= 0 ? "OK" : "MISS");
    if (i2 >= 0) close(i2);

    printf("\n========================================\n");
    printf("  完成\n========================================\n");
    return 0;
}

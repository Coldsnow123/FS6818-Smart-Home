/**
 * adc_correct.c — FS6818 ADC 传感器正确测试程序
 * ===============================================
 * 基于官方驱动 adc_driver.c/adc_driver.h 的正确接口:
 *   ioctl(fd, SET_CHANNEL, channel)  选择通道 (arg 直接是通道号)
 *   read(fd, &data, sizeof(data))    读 4 字节 int, 12位精度 0-4095
 *   参考电压 1.8V
 *
 * 通道映射:
 *   ch0 = 电位器 (无需拨码)
 *   ch5 = 烟雾 AD4 (拨码 AD4=ON)
 *   ch6 = 光强 AD2 / 火焰 AD3 (拨码 AD2 或 AD3=ON, 共享)
 *   ch7 = 酒精 AD1 (拨码 AD1=ON)
 *
 * 编译: arm-linux-gcc -std=gnu99 -o adc_correct adc_correct.c
 * 运行: /app/adc_correct
 */

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <termios.h>

/* ── 与驱动 adc_driver.h 一致的常量 ── */
#define MY_IO(a,b)      ((a)<<8|(b))
#define SET_CHANNEL     MY_IO('A', 0)   /* _IO('A', 0) */
#define CH_POT          0               /* 电位器 */
#define CH_SMOKE        5               /* 烟雾 AD4 → ADC5 */
#define CH_LIGHT        6               /* 光强 AD2 → ADC6 */
#define CH_FLAME        6               /* 火焰 AD3 → ADC6 (与光强共享) */
#define CH_ALCOHOL      7               /* 酒精 AD1 → ADC7 */

/* ── 终端非阻塞输入 ── */
static void term_nonblock(void)
{
    struct termios t;
    tcgetattr(0, &t);
    t.c_lflag &= ~(ICANON | ECHO);
    tcsetattr(0, TCSANOW, &t);
}

static int kbhit(void)
{
    struct timeval tv = {0, 0};
    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(0, &fds);
    return select(1, &fds, NULL, NULL, &tv) > 0;
}

/* ── 读取指定通道的 ADC 值 ── */
static int adc_read_ch(int fd, int channel)
{
    int data = 0;

    /* 选择通道 */
    if (ioctl(fd, SET_CHANNEL, channel) < 0) {
        printf("  [错误] ioctl(SET_CHANNEL, %d) 失败\n", channel);
        return -1;
    }

    /* 读 4 字节 int (驱动校验 count != sizeof(int) 则返回 -EINVAL) */
    int n = read(fd, &data, sizeof(data));
    if (n != sizeof(data)) {
        printf("  [错误] read 返回 %d (期望 %zu)\n", n, sizeof(data));
        return -1;
    }

    return data & 0xFFF;  /* 12位掩码 */
}

/* ── 主函数 ── */
int main(void)
{
    int fd;
    int ch;
    int count = 0;

    printf("┌──────────────────────────────────────┐\n");
    printf("│  FS6818 ADC 传感器测试 (正确接口)     │\n");
    printf("├──────────────────────────────────────┤\n");
    printf("│ ioctl: SET_CHANNEL = _IO('A',0)      │\n");
    printf("│ read:  4 字节 int, 12bit (0-4095)    │\n");
    printf("│ Vref:  1.8V                          │\n");
    printf("└──────────────────────────────────────┘\n\n");

    fd = open("/dev/adc", O_RDWR);
    if (fd < 0) {
        perror("open /dev/adc");
        printf("\n[提示] 请检查:\n");
        printf("  1. adc_driver.ko 是否已加载? (lsmod | grep adc)\n");
        printf("  2. /dev/adc 是否存在? (ls -la /dev/adc)\n");
        return 1;
    }

    /* 先测试电位器 ch0 (无需传感器板) */
    printf("=== 步骤1: 测试电位器 ch0 (无需拨码) ===\n");
    for (int i = 0; i < 5; i++) {
        int val = adc_read_ch(fd, CH_POT);
        if (val >= 0)
            printf("  [%d] ch0(电位器) = %4d (%.3fV)\n", i, val, 1.8 * val / 4096.0);
        usleep(500000);
    }

    printf("\n=== 步骤2: 传感器通道测试 ===\n");
    printf("请设置传感器板拨码开关，然后选择通道:\n");
    printf("  5 = 烟雾传感器 (拨码 AD4=ON, 其余OFF)\n");
    printf("  6 = 光强/火焰   (拨码 AD2或AD3=ON, 其余OFF)\n");
    printf("  7 = 酒精传感器 (拨码 AD1=ON, 其余OFF)\n");
    printf("  0 = 电位器\n");
    printf("  q = 退出\n\n");

    term_nonblock();

    /* 默认先读 ch5 */
    ch = 5;

    while (1) {
        if (kbhit()) {
            char c = getchar();
            if (c == 'q' || c == 'Q') break;
            if (c >= '0' && c <= '7') {
                ch = c - '0';
                printf("\n→ 切换到通道 %d\n", ch);
            }
        }

        int val = adc_read_ch(fd, ch);
        count++;

        const char *name = "?";
        switch (ch) {
        case 0: name = "电位器"; break;
        case 5: name = "烟雾";   break;
        case 6: name = "光强/火焰"; break;
        case 7: name = "酒精";   break;
        }

        if (val >= 0) {
            /* 简单判断: 烟雾/酒精传感器 0=无, >0=有信号 */
            const char *status = (ch >= 5 && val < 10) ? " (传感器无信号? 检查拨码和供电)"
                               : "";
            printf("\r[%4d] ch%d(%-8s) = %4d  %.3fV%s",
                   count, ch, name, val, 1.8 * val / 4096.0, status);
        }
        fflush(stdout);
        usleep(500000);
    }

    printf("\n\n测试结束。\n");
    close(fd);
    return 0;
}

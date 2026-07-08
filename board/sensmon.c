/**
 * sensmon.c — 传感器连续监控 (ADC 3通道, 每秒刷新)
 * 编译: arm-linux-gcc -std=gnu99 -o sensmon sensmon.c
 */
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>

#define MY_IO(a,b)  ((a)<<8|(b))
#define SET_CHANNEL MY_IO('A', 0)

static int read_ch(int fd, int ch) {
    ioctl(fd, SET_CHANNEL, ch);
    int data = 0;
    if (read(fd, &data, sizeof(data)) == sizeof(data))
        return data & 0xFFF;
    return -1;
}

int main(void) {
    int fd = open("/dev/adc", O_RDWR);
    if (fd < 0) { perror("adc"); return 1; }

    printf("=== 传感器实时监控 ===\n");
    printf("时间        烟雾(ch5)  光强(ch6)  酒精(ch7)\n");
    printf("AD DIP: 只开一个AD看对应通道变化\n\n");

    int cnt = 0;
    while (1) {
        int s5 = read_ch(fd, 5);
        int s6 = read_ch(fd, 6);
        int s7 = read_ch(fd, 7);

        printf("[%3d]  ", cnt++);
        printf("烟雾=%4d", s5);
        printf(s5>1000?"⚠️ ":"   ");
        printf("  光强=%4d", s6);
        printf(s6>2500?"●暗 ":(s6<500?"○亮 ":"~   "));
        printf("  酒精=%4d", s7);
        printf(s7>2500?"⚠️":"");
        printf("\n");

        fflush(stdout);
        sleep(1);
    }
    close(fd);
    return 0;
}

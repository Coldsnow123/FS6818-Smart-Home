/* iotest.c — servo 用 _IO, stepper 暴力试探 */
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>

#define _IO(a,b)  ((a)<<8|(b))
#define _IOW(a,b,t) ((a)<<8|(b)|(sizeof(t)<<16))

int main(void) {
    /* Servo: _IO('S', n) 无参调用 */
    printf("=== Servo (cmd S0~S4, _IO) ===\n");
    int srv = open("/dev/servo", O_RDWR);
    if (srv >= 0) {
        for (int i = 0; i < 5; i++) {
            int r = ioctl(srv, _IO('S', i));
            printf("  S%d → %d\n", i, r);
            usleep(600000);
        }
        close(srv);
    }

    /* Stepper: 试 magic=0, magic=魔数, 各种 arg 格式 */
    printf("\n=== Stepper 暴力试探 ===\n");
    int stp = open("/dev/stepper", O_RDWR);
    if (stp < 0) { printf("MISS\n"); return 1; }

    /* 方法1: magic=0 */
    for (int n = 0; n < 10; n++) {
        if (ioctl(stp, _IO(0, n)) == 0) printf("  magic0 nr=%d OK\n", n);
    }

    /* 方法2: 所有字母 _IO + 指针 arg */
    for (char m = 'A'; m <= 'Z'; m++) {
        for (int n = 0; n < 10; n++) {
            /* 传 int 指针 */
            int v = n;
            if (ioctl(stp, _IO(m, n), &v) == 0)
                printf("  %c%d ptr=%d OK\n", m, n, v);
        }
    }

    /* 方法3: cmd=引脚值, 无magic */
    for (int c = 0; c < 10; c++) {
        int v = c;
        if (ioctl(stp, c, &v) == 0) printf("  cmd=%d val=%d OK\n", c, v);
    }

    close(stp);
    return 0;
}

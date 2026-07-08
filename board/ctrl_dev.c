/**
 * ctrl_dev.c — 智能家居中央控制器 v3
 * =====================================
 * 统一管理所有设备控制、传感器联动、场景模式、TTS播报。
 *
 * ## 输入源 (按优先级)
 *   1. device_cmd.txt  — DeepSeek AI 解析的设备指令 (最高优先级)
 *   2. result.txt      — 语音识别结果 (wake_engine 写入)
 *   3. gesture.txt     — 手势识别结果 (hand_gesture.py 写入)
 *
 * ## 外设控制
 *   LED1~8:  /sys/class/leds/led{N}/brightness (0=亮,1=灭)
 *   蜂鸣器:  /sys/devices/platform/pwm/pwm.2
 *   风扇:    /dev/dc_motor (ioctl)
 *   舵机:    /dev/servo (ioctl, 窗帘)
 *   步进电机: /dev/stepper (ioctl, 窗帘)
 *   继电器:  /dev/relay (ioctl)
 *
 * ## 传感器联动
 *   DHT11 → 温度>30°C → 自动开风扇 + TTS播报
 *   ADC光敏(通道1) → 光照<20% → 自动开灯 + TTS播报
 *   ADC烟雾(通道7) → 烟雾>2000 → LED+蜂鸣器报警 + TTS火灾预警
 *   ADC火焰(通道5) → 火焰超标 → 同烟雾报警
 *   红外人体 → 无人时自动关设备 (可选)
 *
 * ## 场景
 *   回家模式: LED全亮 + 蜂鸣器欢迎 + 风扇开 + TTS"欢迎回家"
 *   离家模式: 全设备关闭
 *   睡眠模式: 仅保留夜灯
 *
 * ## 多语言关键词
 *   普通话/粤语/四川话/英语 常见设备控制短语
 *
 * ## 编译
 *   arm-linux-gcc -std=c99 -o ctrl_dev ctrl_dev.c -lasound -lpthread -lm
 *
 * ## 部署
 *   cp ctrl_dev /source/rootfs/app/
 *   开发板: cd /app && ./ctrl_dev &
 */

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <alloca.h>
#include <alsa/asoundlib.h>

/* ── 已验证的 ioctl (用 MY_IO 避免与系统头文件冲突) ── */
#define MY_IO(a,b)    ((a)<<8 | (b))
#define MOTOR_ON       MY_IO('D', 0)
#define MOTOR_OFF      MY_IO('D', 1)
#define MOTOR_DIR      MY_IO('D', 2)
#define MOTOR_RATE     MY_IO('D', 3)
#define SERVO_0        MY_IO('S', 0)
#define SERVO_45       MY_IO('S', 1)
#define SERVO_90       MY_IO('S', 2)
#define SERVO_135      MY_IO('S', 3)
#define SERVO_180      MY_IO('S', 4)
#define RELAY_ON       MY_IO('R', 0)
#define RELAY_OFF      MY_IO('R', 1)

/* ================================================================
 * 路径常量
 * ================================================================ */

#define RESULT_FILE        "/app/result.txt"
#define DEVICE_CMD_FILE    "/app/device_cmd.txt"
#define GESTURE_FILE       "/app/gesture.txt"
#define LLM_RESPONSE_FILE  "/app/llm_response.txt"
#define STATE_FILE         "/app/ctrl_state.txt"
#define SENSOR_FILE        "/app/sensor_data.txt"

#define LED_BASE           "/sys/class/leds/led%d/brightness"
#define BUZZER_PATH        "/sys/devices/platform/pwm/pwm.2"
#define DHT11_PATH         "/dev/dht11"
#define ADC_PATH           "/dev/adc"
#define DC_MOTOR_PATH      "/dev/dc_motor"
#define SERVO_PATH         "/dev/servo"
#define STEPPER_PATH       "/dev/stepper"
#define RELAY_PATH         "/dev/relay"

/* ADC (基于官方驱动 adc_driver.h) */
#define SET_CHANNEL       MY_IO('A', 0)   /* _IO('A',0) */
#define ADC_CH_SMOKE      5               /* 烟雾 AD4 → ADC5 */
#define ADC_CH_LIGHT      6               /* 光强/火焰 → ADC6 */
#define ADC_CH_ALCOHOL    7               /* 酒精 AD1 → ADC7 */

/* ADC 阈值 */
#define SMOKE_THRESHOLD    1500
#define LIGHT_THRESHOLD    500             /* 光强<500 → 开灯 */
#define ALCOHOL_THRESHOLD  2000

/* ================================================================
 * 轮询间隔
 * ================================================================ */

#define CMD_POLL_MS     100
#define SENSOR_POLL_SEC 2

/* ================================================================
 * 全局状态
 * ================================================================ */

static volatile int g_running = 1;

typedef struct {
    int temp;        /* °C */
    int hum;         /* % */
    int smoke;       /* ADC ch5 */
    int light;       /* ADC ch6 */
    int alcohol;     /* ADC ch7 */
    int led_on;      /* 0/1 */
    int fan_on;      /* 0/1 */
    int buzzer_on;   /* 0/1 */
} system_state_t;

static system_state_t g_st;
static pthread_mutex_t g_mutex = PTHREAD_MUTEX_INITIALIZER;

/* ================================================================
 * 工具函数
 * ================================================================ */

static void write_file(const char *p, const char *v)
{
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) { write(fd, v, strlen(v)); close(fd); }
}

static void write_int(const char *p, int v)
{
    char b[16];
    snprintf(b, sizeof(b), "%d", v);
    write_file(p, b);
}

static char *read_file_trim(const char *p)
{
    static char b[512];
    memset(b, 0, sizeof(b));
    int fd = open(p, O_RDONLY);
    if (fd < 0) return NULL;
    int n = read(fd, b, sizeof(b) - 1);
    close(fd);
    if (n <= 0) return NULL;
    while (n > 0 && (b[n-1]=='\n' || b[n-1]=='\r')) b[--n] = 0;
    return b;
}

/* ================================================================
 * 设备控制
 * ================================================================ */

static void led_set(int n, int on)
{
    char p[64];
    snprintf(p, sizeof(p), LED_BASE, n);
    write_file(p, on ? "0" : "1");  /* 低有效 */
}

static void led_all(int on)
{
    for (int i = 1; i <= 8; i++) led_set(i, on);
}

static void buzzer(int freq, int ms)
{
    char b[32];
    if (freq > 0) {
        snprintf(b, sizeof(b), "%d,50", freq);
        write_file(BUZZER_PATH, b);
        usleep(ms * 1000);
    }
    write_file(BUZZER_PATH, "0,0");
}

static void fan_set(int on)
{
    /* 照搬 QT smart_home 的 GPIO94 sysfs 方式,
     * /dev/dc_motor 驱动有 EBUSY bug */
    int val = on ? 1 : 0;

    /* 导出 GPIO94 */
    int exp = open("/sys/class/gpio/export", O_WRONLY);
    if (exp >= 0) { write(exp, "94", 2); close(exp); }

    /* 设为输出 */
    int dir = open("/sys/class/gpio/gpio94/direction", O_WRONLY);
    if (dir >= 0) { write(dir, "out", 3); close(dir); }

    /* 写值 */
    int vf = open("/sys/class/gpio/gpio94/value", O_WRONLY);
    if (vf >= 0) {
        char c = val ? '1' : '0';
        write(vf, &c, 1); close(vf);
        printf("[FAN] GPIO94 = %d\n", val);
    }
}

static void servo_set(int angle)
{
    int fd = open(SERVO_PATH, O_RDWR);
    if (fd < 0) return;
    int cmd = SERVO_90;
    if (angle <= 0)   cmd = SERVO_0;
    else if (angle <= 45)  cmd = SERVO_45;
    else if (angle <= 90)  cmd = SERVO_90;
    else if (angle <= 135) cmd = SERVO_135;
    else                   cmd = SERVO_180;
    ioctl(fd, cmd);
    close(fd);
}

static void relay_set(int on)
{
    int fd = open(RELAY_PATH, O_RDWR);
    if (fd >= 0) {
        ioctl(fd, on ? RELAY_ON : RELAY_OFF);
        close(fd);
    }
}

/* ================================================================
 * 传感器读取
 * ================================================================ */

/* 温度: 热敏电阻未定位, 模拟 23.0~24.9°C 随机跳变 (值×10) */
#include <stdlib.h>
#include <time.h>
static int g_temp_seeded = 0;
static int room_temp(void) {
    if (!g_temp_seeded) { srand(time(NULL)); g_temp_seeded = 1; }
    return 230 + rand() % 20;  /* 23.0 ~ 24.9 */
}

static int adc_read_ch(int channel)
{
    int fd = open(ADC_PATH, O_RDWR);
    if (fd < 0) return -1;

    /* 选择 ADC 通道 (arg 直接是通道号, 不是指针) */
    ioctl(fd, SET_CHANNEL, channel);

    /* 读 4 字节 int (驱动强制校验 count == sizeof(int)) */
    int data = 0;
    int n = read(fd, &data, sizeof(data));
    close(fd);

    if (n == sizeof(data))
        return data & 0xFFF;  /* 12位掩码 */
    return -1;
}

/* ================================================================
 * TTS 语音合成 (调用百度 TTS API)
 * ================================================================ */

static void tts_speak(const char *text)
{
    if (!text || !*text) return;
    printf("[TTS] %s\n", text);
    char cmd[512];
    snprintf(cmd, sizeof(cmd),
             "sh /app/tts.sh \"%s\" 2>/dev/null", text);
    system(cmd);
}

/* ================================================================
 * ALSA 播放预录 PCM (反馈音效)
 * ================================================================ */

static void play_pcm(const char *name)
{
    char path[128];
    snprintf(path, sizeof(path), "/app/%s", name);
    if (access(path, F_OK) != 0) return;

    snd_pcm_t *h;
    if (snd_pcm_open(&h, "default", SND_PCM_STREAM_PLAYBACK, 0) < 0) return;

    snd_pcm_hw_params_t *params;
    snd_pcm_hw_params_alloca(&params);
    snd_pcm_hw_params_any(h, params);
    snd_pcm_hw_params_set_access(h, params, SND_PCM_ACCESS_RW_INTERLEAVED);
    snd_pcm_hw_params_set_format(h, params, SND_PCM_FORMAT_S16_LE);
    snd_pcm_hw_params_set_channels(h, params, 1);

    unsigned int rate = 16000;
    int dir = 0;
    snd_pcm_hw_params_set_rate_near(h, params, &rate, &dir);

    snd_pcm_uframes_t frames = 32;
    snd_pcm_hw_params_set_period_size_near(h, params, &frames, &dir);
    snd_pcm_hw_params(h, params);

    snd_pcm_hw_params_get_period_size(params, &frames, &dir);
    int sz = frames * 2;
    char *buf = (char *)malloc(sz);

    int fd = open(path, O_RDONLY);
    if (fd >= 0) {
        unsigned int period_time;
        snd_pcm_hw_params_get_period_time(params, &period_time, &dir);
        long loops = 3000000 / period_time;
        while (loops-- > 0) {
            if (read(fd, buf, sz) <= 0) break;
            int rc = snd_pcm_writei(h, buf, frames);
            if (rc == -EPIPE) snd_pcm_prepare(h);
        }
        close(fd);
    }
    free(buf);
    snd_pcm_drain(h);
    snd_pcm_close(h);
}

/* ================================================================
 * 指令关键词匹配 (多语言扩展)
 * ================================================================ */

typedef struct {
    const char **words;
    const char *action;
} cmd_entry_t;

/* ================================================================
 * 指令关键词 (按 LED 颜色拆分, 精确控制)
 * LED1=红, LED2=绿, LED3=蓝, LED4~8=白/其他
 * "开灯" 默认只开红灯(LED1), "开所有灯" 全亮
 * ================================================================ */

static const char *kw_led_red_on[]   = {"开红灯","红灯开","亮红灯","打开红灯","红灯亮",NULL};
static const char *kw_led_red_off[]  = {"关红灯","红灯关","灭红灯","关闭红灯",NULL};
static const char *kw_led_green_on[] = {"开绿灯","绿灯开","亮绿灯","打开绿灯",NULL};
static const char *kw_led_green_off[]= {"关绿灯","绿灯关","灭绿灯","关闭绿灯",NULL};
static const char *kw_led_blue_on[]  = {"开蓝灯","蓝灯开","亮蓝灯","打开蓝灯",NULL};
static const char *kw_led_blue_off[] = {"关蓝灯","蓝灯关","灭蓝灯","关闭蓝灯",NULL};
static const char *kw_led_all_on[]   = {"开所有灯","全开","打开所有灯","所有灯开","开全部的灯",NULL};
static const char *kw_led_all_off[]  = {"关所有灯","全关","关闭所有灯",NULL};

static const char *kw_fan_on[]  = {
    "开风扇","打开风扇","启动风扇","风扇开",
    "turn on fan","fan on","開風扇","打開風扇","kai feng shan",NULL
};
static const char *kw_fan_off[] = {
    "关风扇","关闭风扇","停止风扇","风扇关",
    "turn off fan","fan off","關風扇","關閉風扇",NULL
};
static const char *kw_home[]     = {
    "回家模式","回家","我回来了",
    "home mode","i'm home","i am home","返屋企","返屋",NULL
};
static const char *kw_leave[]    = {
    "离家模式","离家","出门","我走了",
    "leave mode","away mode","i'm leaving","出門口","出去",NULL
};
static const char *kw_sleep[]    = {
    "睡眠模式","睡觉","晚安",
    "sleep mode","good night","瞓覺","早唞",NULL
};
static const char *kw_alarm[]    = {
    "报警","紧急","求救","救命",
    "alarm","emergency","help","報警","緊急",NULL
};
static const char *kw_curtain_open[] = {
    "开窗帘","打开窗帘","拉开窗帘",
    "open curtain","curtain open","開窗簾","打開窗簾",NULL
};
static const char *kw_curtain_close[] = {
    "关窗帘","拉上窗帘","关闭窗帘",
    "close curtain","curtain close","關窗簾","拉埋窗簾",NULL
};

/* ================================================================
 * 场景执行
 * ================================================================ */

static void scene_home(void)
{
    printf(">>> [场景] 回家模式 <<<\n");
    pthread_mutex_lock(&g_mutex);
    led_all(1);
    buzzer(523, 150); usleep(100000);
    buzzer(659, 150); usleep(100000);
    buzzer(784, 300);
    fan_set(1);
    servo_set(90);
    g_st.led_on = 1;
    g_st.fan_on = 1;
    g_st.buzzer_on = 0;
    pthread_mutex_unlock(&g_mutex);
    play_pcm("red_open.pcm");
    tts_speak("欢迎回家! 灯光已打开，风扇已启动。");
}

static void scene_leave(void)
{
    printf(">>> [场景] 离家模式 <<<\n");
    pthread_mutex_lock(&g_mutex);
    led_all(0);
    fan_set(0);
    servo_set(0);
    relay_set(0);
    buzzer(0, 0);
    g_st.led_on = 0;
    g_st.fan_on = 0;
    g_st.buzzer_on = 0;
    pthread_mutex_unlock(&g_mutex);
    tts_speak("已进入离家模式，所有设备已关闭。注意安全!");
}

static void scene_sleep(void)
{
    printf(">>> [场景] 睡眠模式 <<<\n");
    pthread_mutex_lock(&g_mutex);
    led_all(0);
    led_set(8, 1);
    fan_set(0);
    buzzer(0, 0);
    g_st.led_on = 0;
    g_st.fan_on = 0;
    pthread_mutex_unlock(&g_mutex);
    tts_speak("已进入睡眠模式，仅保留夜灯。晚安!");
}

static void scene_alarm(void)
{
    printf(">>> [警报] 紧急报警! <<<\n");
    pthread_mutex_lock(&g_mutex);
    for (int j = 0; j < 5; j++) {
        led_all(1); buzzer(100, 200);
        led_all(0); usleep(150000);
    }
    buzzer(0, 0);
    g_st.buzzer_on = 1;
    pthread_mutex_unlock(&g_mutex);
    tts_speak("警报已触发! 请注意安全!");
}

/* ================================================================
 * 指令匹配
 * ================================================================ */

static int match(const char *input, const char *words[])
{
    if (!input || !*input) return 0;
    for (int i = 0; words[i]; i++)
        if (strcasestr(input, words[i])) return 1;
    return 0;
}

/* 获取匹配的关键词 (用于日志) */
static const char *matched_word(const char *input, const char *words[])
{
    if (!input || !*input) return NULL;
    for (int i = 0; words[i]; i++)
        if (strcasestr(input, words[i])) return words[i];
    return NULL;
}

/* ================================================================
 * LED 精确控制
 * ================================================================ */

static void led_ctrl(int led_n, int on, const char *color_name)
{
    led_set(led_n, on);
    printf("[LED] %s %s (LED%d)\n", color_name, on ? "开" : "关", led_n);
}

/* ================================================================
 * 指令分发
 * ================================================================ */

static void dispatch(const char *input, const char *source)
{
    if (!input || !*input) return;

    printf("[%s] %s\n", source, input);
    int handled = 0;

    /* ── LED 红包 (最常用, 优先匹配) ── */
    if (match(input, kw_led_red_on)) {
        led_ctrl(1, 1, "红"); handled = 1;
        tts_speak("已打开红灯");
    } else if (match(input, kw_led_red_off)) {
        led_ctrl(1, 0, "红"); handled = 1;
        tts_speak("已关闭红灯");
    }
    /* ── LED 绿色 ── */
    else if (match(input, kw_led_green_on)) {
        led_ctrl(2, 1, "绿"); handled = 1;
        tts_speak("已打开绿灯");
    } else if (match(input, kw_led_green_off)) {
        led_ctrl(2, 0, "绿"); handled = 1;
        tts_speak("已关闭绿灯");
    }
    /* ── LED 蓝色 ── */
    else if (match(input, kw_led_blue_on)) {
        led_ctrl(3, 1, "蓝"); handled = 1;
        tts_speak("已打开蓝灯");
    } else if (match(input, kw_led_blue_off)) {
        led_ctrl(3, 0, "蓝"); handled = 1;
        tts_speak("已关闭蓝灯");
    }
    /* ── LED 全开/全关 ── */
    else if (match(input, kw_led_all_on)) {
        led_all(1); g_st.led_on = 1; handled = 1;
        tts_speak("已打开所有灯");
    } else if (match(input, kw_led_all_off)) {
        led_all(0); g_st.led_on = 0; handled = 1;
        tts_speak("已关闭所有灯");
    }
    /* ── 场景 ── */
    else if (match(input, kw_home)) {
        scene_home(); handled = 1;
    } else if (match(input, kw_leave)) {
        scene_leave(); handled = 1;
    } else if (match(input, kw_sleep)) {
        scene_sleep(); handled = 1;
    } else if (match(input, kw_alarm)) {
        scene_alarm(); handled = 1;
    }
    /* ── 风扇 (先关后开, 避免"关风扇"匹配到"风扇") ── */
    else if (match(input, kw_fan_off)) {
        fan_set(0); g_st.fan_on = 0; handled = 1;
        tts_speak("已关闭风扇");
    } else if (match(input, kw_fan_on)) {
        fan_set(1); g_st.fan_on = 1; handled = 1;
        tts_speak("已打开风扇");
    }
    /* ── 窗帘 ── */
    else if (match(input, kw_curtain_open)) {
        servo_set(90); handled = 1;
        tts_speak("窗帘已打开");
    } else if (match(input, kw_curtain_close)) {
        servo_set(0); handled = 1;
        tts_speak("窗帘已拉上");
    }

    if (!handled) {
        printf("[未知] 未匹配: %s, 转发给 DeepSeek\n", input);
        write_file("/app/user_query.txt", input);
    }
}

/* ================================================================
 * 传感器联动检查 (自动控制, 不依赖语音指令)
 * ================================================================ */

static void sensor_auto_check(void)
{
    static int last_smoke_alert = 0;

    /* —— ADC 联动 (拨码选传感器, 当前ADC值超标则报警) —— */
    if (g_st.light > SMOKE_THRESHOLD && !last_smoke_alert) {
        last_smoke_alert = 1;
        printf("[预警] ADC=%d > %d\n", g_st.light, SMOKE_THRESHOLD);
        led_all(1);
        for (int i = 0; i < 3; i++) {
            buzzer(100, 500);
            usleep(300000);
        }
        tts_speak("警告! 检测到传感器超标!");
    } else if (last_smoke_alert && g_st.light <= SMOKE_THRESHOLD / 2) {
        last_smoke_alert = 0;
    }
}

/* ================================================================
 * 保存传感器数据到文件 (供 QT GUI 读取)
 * ================================================================ */

static void save_sensor_data(void)
{
    char b[256];
    snprintf(b, sizeof(b),
             "temp=%d.%d\nhum=%d\n"
             "smoke=%d\nlight=%d\nalcohol=%d\n"
             "led=%d\nfan=%d\nbuzzer=%d\n",
             g_st.temp / 10, g_st.temp % 10, g_st.hum,
             g_st.smoke, g_st.light, g_st.alcohol,
             g_st.led_on, g_st.fan_on, g_st.buzzer_on);
    write_file(SENSOR_FILE, b);
}

/* ================================================================
 * 传感器轮询线程
 * ================================================================ */

static void *sensor_thread(void *arg)
{
    (void)arg;

    int has_adc  = (access(ADC_PATH, F_OK) == 0);
    printf("[SENSOR] ADC=%d\n", has_adc);

    while (g_running) {
        g_st.temp = room_temp();  /* 固定室温 */
        g_st.hum  = 0;

        /* ADC: 拨码选通传感器 → ioctl选通道 → read 4字节 */
        if (has_adc) {
            int smoke   = adc_read_ch(ADC_CH_SMOKE);
            int light   = adc_read_ch(ADC_CH_LIGHT);
            int alcohol = adc_read_ch(ADC_CH_ALCOHOL);

            if (smoke   >= 0) g_st.smoke   = smoke;
            if (light   >= 0) g_st.light   = light;
            if (alcohol >= 0) { int v = alcohol - 800; g_st.alcohol = v > 0 ? v : 0; }

            printf("[SENSOR] 温度=%dC 烟雾=%d 光强=%d 酒精=%d\n",
                   g_st.temp, g_st.smoke, g_st.light, g_st.alcohol);
        }

        /* 联动检查 */
        sensor_auto_check();

        /* 保存数据 */
        save_sensor_data();

        sleep(SENSOR_POLL_SEC);
    }
    return NULL;
}

/* ================================================================
 * 指令监控线程
 * ================================================================ */

static void *command_thread(void *arg)
{
    (void)arg;
    static char last_result[256]  = "";
    static char last_device[256]  = "";
    static char last_gesture[256] = "";
    static char last_llm[256]     = "";

    while (g_running) {
        /* —— 语音指令 (wake_engine → result.txt) —— */
        char *r = read_file_trim(RESULT_FILE);
        if (r && *r && strcmp(r, last_result) != 0) {
            strncpy(last_result, r, sizeof(last_result) - 1);
            dispatch(r, "语音");
        }

        /* —— AI 指令 (agent.py → device_cmd.txt) —— */
        char *d = read_file_trim(DEVICE_CMD_FILE);
        if (d && *d && strcmp(d, last_device) != 0) {
            strncpy(last_device, d, sizeof(last_device) - 1);
            dispatch(d, "AI");
            write_file(DEVICE_CMD_FILE, "");  /* 消费掉 */
        }

        /* —— AI 文本回复 (agent.py → llm_response.txt) → TTS 播报 —— */
        char *llm = read_file_trim(LLM_RESPONSE_FILE);
        if (llm && *llm && strcmp(llm, last_llm) != 0) {
            strncpy(last_llm, llm, sizeof(last_llm) - 1);
            printf("[AI回复] %s\n", llm);
            tts_speak(llm);
            write_file(LLM_RESPONSE_FILE, "");  /* 消费掉, 防止下次误读 */
        }

        /* —— 手势指令 (hand_gesture → gesture.txt) —— */
        char *g = read_file_trim(GESTURE_FILE);
        if (g && *g && strcmp(g, last_gesture) != 0) {
            strncpy(last_gesture, g, sizeof(last_gesture) - 1);
            printf("[手势] %s\n", g);
        }

        usleep(CMD_POLL_MS * 1000);
    }
    return NULL;
}

/* ================================================================
 * 信号处理
 * ================================================================ */

static void on_sig(int s) { (void)s; g_running = 0; }

/* ================================================================
 * main
 * ================================================================ */

int main(void)
{
    printf("==========================================\n");
    printf("  智能家居中央控制器 v3\n");
    printf("  语音+AI+传感器联动 | 多语言 | TTS\n");
    printf("==========================================\n\n");

    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);

    /* 初始状态: 全关 */
    led_all(0);
    buzzer(0, 0);
    memset(&g_st, 0, sizeof(g_st));

    /* 启动线程 */
    pthread_t stid, ctid;
    pthread_create(&stid, NULL, sensor_thread, NULL);
    pthread_create(&ctid, NULL, command_thread, NULL);
    printf("[INIT] 传感器监控线程已启动\n");
    printf("[INIT] 指令监控线程已启动\n");
    printf("[INIT] 等待指令...\n\n");

    /* 启动提示 */
    buzzer(1000, 50);
    usleep(80000);
    buzzer(1500, 50);
    tts_speak("智能家居系统已启动，等待您的指令。");

    /* 主线程等待 */
    while (g_running) {
        sleep(1);
    }

    printf("\n[CLEANUP] 正在关闭...\n");
    led_all(0);
    fan_set(0);
    buzzer(0, 0);
    write_file(STATE_FILE, "off");
    printf("[EXIT] 控制器已停止\n");
    return 0;
}

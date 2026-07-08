/**
 * wake_engine.c — 小鲸语音唤醒引擎 v3
 * =====================================
 * 职责: 纯语音管线 (录音 → VAD → ASR唤醒词 → ASR指令 → result.txt)
 * 设备控制由 ctrl_dev 负责, 本程序不操作任何硬件。
 *
 * ## 解决的问题 (vs wake_loop.sh)
 * 原方案每次循环都 snd_pcm_open → record → snd_pcm_close,
 * FS6818 ALSA 驱动在快速 close/reopen 时 DMA 缓冲区未及时释放,
 * 导致后续 open 拿到脏状态, 录出静音 (ASR 返回 result:[""])。
 *
 * 本方案:
 *   启动时 snd_pcm_open 一次 → 每次录音前仅 snd_pcm_prepare()
 *   → 退出时才 snd_pcm_close。彻底消除 close/reopen 竞态。
 *
 * ## 状态机
 *   SLEEP → VAD(语音?) → RECORD_WAKE → ASR → 匹配"小鲸"? → WOKEN
 *        → VAD(语音?) → RECORD_CMD → ASR → 写入 result.txt → SLEEP
 *
 * ## 编译
 *   arm-linux-gcc -std=c99 -o wake_engine wake_engine.c -lasound -lm
 *
 * ## 部署
 *   cp wake_engine /source/rootfs/app/
 *   开发板: cd /app && ./wake_engine &
 */

#define _DEFAULT_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <errno.h>
#include <math.h>
#include <time.h>
#include <sys/stat.h>
#include <alloca.h>
#include <alsa/asoundlib.h>

/* ================================================================
 * 配置
 * ================================================================ */

#define SAMPLE_RATE          16000
#define CHANNELS             1
#define BITS_PER_SAMPLE      16

#define WAKE_RECORD_SECS     4     /* 唤醒录音最大时长 */
#define CMD_RECORD_SECS      6     /* 指令录音最大时长 */
#define SILENCE_STOP_SECS    1     /* 连续静音1秒自动停录 */

/* ★ asrmain 硬编码读取 rec.wav, 不可改 */
#define WAV_FILE             "/app/rec.wav"
#define RESULT_FILE          "/app/result.txt"
#define STATE_FILE           "/app/wake_state.txt"
#define USER_QUERY_FILE      "/app/user_query.txt"

#define TTS_PLAYING_FILE     "/app/tts_playing"

/* VAD — 自适应噪声门限 (高抗噪版) */
#define VAD_FRAME_MS         30
#define VAD_FRAME_SAMPLES    (SAMPLE_RATE * VAD_FRAME_MS / 1000)
#define VAD_NOISE_FLOOR_INIT 300.0
#define VAD_SNR_RATIO        1.3     /* 信噪比 */
#define VAD_SPEECH_FRAMES    6       /* 连续语音帧 (~180ms) */
#define VAD_NOISE_SMOOTH     0.08   /* 噪声自适应速度 */
#define PREEMPH_COEFF        0.85    /* 预加重 */
#define DC_SMOOTH            0.01    /* DC偏移消除 */

/* 唤醒后超时 */
#define WOKEN_TIMEOUT_SECS   20

/* 唤醒词列表 */
static const char *wake_words[] = {
    "小鲸","小经","小京","小金","小晶","小精","小静",
    "晓鲸","晓经","晓京","晓金","晓晶","晓静","小今","晓今",
    "小金小金","小鸡小鸡","小鲸小鲸", NULL
};

/* ================================================================
 * 全局状态
 * ================================================================ */

static volatile int g_running = 1;
static snd_pcm_t *g_pcm = NULL;
static snd_pcm_uframes_t g_frames = 512;
static unsigned int g_period_us = 0;
static int g_period_bytes = 0;

/* ================================================================
 * WAV 文件头 (PCM 格式, 16kHz, mono, 16bit)
 * ================================================================ */

static void wav_write_hdr(FILE *fp, int data_sz)
{
    unsigned char h[44] = {0};
    int sr = SAMPLE_RATE, br = sr * 2, ba = 2;
    int fsz = 36 + data_sz;

    h[0]='R';h[1]='I';h[2]='F';h[3]='F';
    memcpy(h+4, &fsz, 4);
    h[8]='W';h[9]='A';h[10]='V';h[11]='E';
    h[12]='f';h[13]='m';h[14]='t';h[15]=' ';
    h[16]=16; h[20]=1; h[22]=1;
    memcpy(h+24, &sr, 4);
    memcpy(h+28, &br, 4);
    memcpy(h+32, &ba, 2); h[34]=16;
    h[36]='d';h[37]='a';h[38]='t';h[39]='a';
    memcpy(h+40, &data_sz, 4);
    fwrite(h, 1, 44, fp);
}

/* ================================================================
 * 文件辅助
 * ================================================================ */

static void write_file(const char *p, const char *v)
{
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) { write(fd, v, strlen(v)); close(fd); }
}

static char *read_file(const char *p)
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
 * 唤醒词匹配
 * ================================================================ */

static int is_wake(const char *t)
{
    if (!t || !*t) return 0;
    for (int i = 0; wake_words[i]; i++)
        if (strstr(t, wake_words[i])) return 1;
    return 0;
}

/* ================================================================
 * ALSA 初始化 (只调用一次)
 * ================================================================ */

static int audio_init(void)
{
    snd_pcm_hw_params_t *params;
    unsigned int val = SAMPLE_RATE;
    int dir = 0, rc;

    rc = snd_pcm_open(&g_pcm, "default", SND_PCM_STREAM_CAPTURE, 0);
    if (rc < 0) {
        fprintf(stderr, "[FATAL] ALSA open: %s\n", snd_strerror(rc));
        return -1;
    }

    snd_pcm_hw_params_alloca(&params);
    snd_pcm_hw_params_any(g_pcm, params);
    snd_pcm_hw_params_set_access(g_pcm, params, SND_PCM_ACCESS_RW_INTERLEAVED);
    snd_pcm_hw_params_set_format(g_pcm, params, SND_PCM_FORMAT_S16_LE);
    snd_pcm_hw_params_set_channels(g_pcm, params, CHANNELS);
    snd_pcm_hw_params_set_rate_near(g_pcm, params, &val, &dir);

    g_frames = 32;  /* 匹配原版 recording.c */
    snd_pcm_hw_params_set_period_size_near(g_pcm, params, &g_frames, &dir);

    rc = snd_pcm_hw_params(g_pcm, params);
    if (rc < 0) {
        fprintf(stderr, "[FATAL] ALSA params: %s\n", snd_strerror(rc));
        snd_pcm_close(g_pcm); g_pcm = NULL;
        return -1;
    }

    snd_pcm_hw_params_get_period_size(params, &g_frames, &dir);
    snd_pcm_hw_params_get_period_time(params, &g_period_us, &dir);
    g_period_bytes = g_frames * (BITS_PER_SAMPLE / 8) * CHANNELS;

    printf("[AUDIO] period=%lu frames, %u us, %d bytes\n",
           (unsigned long)g_frames, g_period_us, g_period_bytes);
    return 0;
}

/* ================================================================
 * 自适应录音 — 持续录到用户停嘴或超时
 *
 * 流程: 持续监听 → 检测到语音时开始写入 WAV
 *      → 连续静音 SILENCE_STOP_SECS 秒 → 自动停止
 *      → 或达到 max_sec 超时停止
 *
 * 返回: >0=录音字节数, -1=超时未检测到语音, -2=错误
 * ================================================================ */

static double g_noise_floor = VAD_NOISE_FLOOR_INIT;

static int audio_record_until_silence(int max_sec)
{
    if (!g_pcm) return -2;

    short *buf = (short *)malloc(g_period_bytes);
    if (!buf) return -2;

    long max_loops  = (long)max_sec * 1000000L / g_period_us;
    long sil_loops  = (long)SILENCE_STOP_SECS * 1000000L / g_period_us;
    if (max_loops < 10) max_loops = 10;
    if (sil_loops < 5)  sil_loops = 5;

    int state = 0;        /* 0=等待语音, 1=正在录 */
    int speech_cnt = 0;
    int silence_cnt = 0;
    int total_bytes = 0;
    int started = 0;

    FILE *fp = NULL;

    for (long i = 0; i < max_loops; i++) {
        int rc = snd_pcm_readi(g_pcm, buf, g_frames);
        if (rc == -EPIPE) { snd_pcm_prepare(g_pcm); continue; }
        if (rc <= 0) break;

        /* DC偏移消除 + 预加重高通滤波 + RMS */
        double sum = 0.0, dc = 0.0;
        short prev = 0;
        for (int j = 0; j < rc; j++) {
            /* 消除 DC 偏移 */
            dc = (1.0 - DC_SMOOTH) * dc + DC_SMOOTH * buf[j];
            double clean = (double)buf[j] - dc;
            /* 预加重: y[n]=x[n]-coeff*x[n-1], 滤除<300Hz低频 */
            double y = clean - PREEMPH_COEFF * prev;
            prev = (short)clean;
            sum += y * y;
        }
        double rms = sqrt(sum / rc);

        double threshold = g_noise_floor * VAD_SNR_RATIO;
        if (threshold < 230.0) threshold = 230.0;

        int is_speech = (rms > threshold && rms < 2000.0);  /* 上限过滤电噪脉冲 */

        /* 每0.5秒输出VAD调试 */
        static long dbg_tick = 0;
        if (++dbg_tick % 16 == 0)
            printf("[VAD] rms=%.0f noise=%.0f thresh=%.0f speech=%d\n",
                   rms, g_noise_floor, threshold, is_speech);

        if (is_speech) {
            speech_cnt++;
            silence_cnt = 0;

            /* 语音帧数够 → 开始录 */
            if (!started && speech_cnt >= VAD_SPEECH_FRAMES) {
                started = 1;
                state = 1;
                fp = fopen(WAV_FILE, "wb");
                if (!fp) { free(buf); return -2; }
                wav_write_hdr(fp, 0);
                printf("[REC] 开始录音\n");
            }
        } else {
            silence_cnt++;
            speech_cnt = 0;
            /* 更新噪声估计 */
            g_noise_floor = (1.0 - VAD_NOISE_SMOOTH) * g_noise_floor
                          + VAD_NOISE_SMOOTH * rms;
        }

        /* 正在录: 写入数据 */
        if (state == 1) {
            int bytes = rc * (BITS_PER_SAMPLE / 8) * CHANNELS;
            fwrite(buf, 1, bytes, fp);
            total_bytes += bytes;

            /* 连续静音 → 停录 */
            if (silence_cnt >= sil_loops) {
                printf("[REC] 检测到静音, 停录 (%d bytes)\n", total_bytes);
                break;
            }
        }
    }

    free(buf);

    if (!started) return -1;  /* 始终没检测到语音 */

    /* 修正 WAV 头 */
    rewind(fp);
    wav_write_hdr(fp, total_bytes);
    fclose(fp);

    return total_bytes;
}

/* ================================================================
 * VM 代理模式 — 等待 VM asr_proxy.py 处理 rec.wav → result.txt
 * ================================================================
 * 不再在板子上直接调 asrmain (板子没联网, 百度API不通)。
 * VM 的 asr_proxy.py 监控 rec.wav 的 mtime, 检测到变化后:
 *   1. 读 rec.wav → 百度 ASR API → 写 result.txt
 * 本函数只需: 删旧 result.txt → 等新结果出现 → 返回
 */

static char *run_asr(void)
{
    unlink(RESULT_FILE);

    /* 等待 VM asr_proxy.py 处理 (最多等 5 秒, 每 200ms 检查) */
    for (int i = 0; i < 25; i++) {
        usleep(200000);  /* 200ms */
        char *r = read_file(RESULT_FILE);
        if (r && *r) return r;
    }
    return NULL;  /* 超时, 无结果 */
}

/* ================================================================
 * 信号处理
 * ================================================================ */

static void on_sig(int s) { (void)s; g_running = 0; }

/* ================================================================
 * main
 * ================================================================ */

typedef enum { S_SLEEP, S_WOKEN } st_t;

int main(void)
{
    printf("==========================================\n");
    printf("  小鲸语音唤醒引擎 v4\n");
    printf("  改进: 自适应录音 (说话→录→停嘴→自动结束)\n");
    printf("==========================================\n\n");

    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);

    if (audio_init() < 0) return 1;

    /* 启动预热: 丢弃前3秒的codec电噪 */
    printf("[WARMUP] 等待codec稳定...\n");
    for (int i = 0; i < 150; i++) {
        short dummy[32];
        snd_pcm_readi(g_pcm, dummy, 32);
    }
    printf("[WARMUP] 完成\n");

    chdir("/app");

    st_t state = S_SLEEP;
    time_t woken_at = 0;
    write_file(STATE_FILE, "sleep");

    while (g_running) {

        /* TTS播放期间跳过录音，防止自触发死循环 */
        if (access(TTS_PLAYING_FILE, F_OK) == 0) {
            usleep(200000);  /* TTS正在播放，等200ms再检查 */
            continue;
        }

        if (state == S_SLEEP) {
            /* ── 自适应录音 → ASR 检查唤醒词 ── */
            snd_pcm_prepare(g_pcm);
            int bytes = audio_record_until_silence(WAKE_RECORD_SECS);

            if (bytes <= 0) {
                usleep(50000);  /* 无语音, 短暂休息后继续 */
                continue;
            }

            write_file(STATE_FILE, "listening");
            char *r = run_asr();
            printf("[ASR-唤醒] %s\n", r ? r : "(空)");

            if (r && is_wake(r)) {
                printf(">>> 小鲸唤醒! 请说指令\n");
                state = S_WOKEN;
                woken_at = time(NULL);
                write_file(STATE_FILE, "woken");
            } else {
                printf("[唤醒] 未匹配, 继续监听\n");
                write_file(STATE_FILE, "sleep");
                write_file(RESULT_FILE, "");  /* 清空防止误读 */
            }
            continue;
        }

        if (state == S_WOKEN) {
            /* ── 超时检查 ── */
            if (time(NULL) - woken_at > WOKEN_TIMEOUT_SECS) {
                printf("[TIMEOUT] 回到休眠\n");
                state = S_SLEEP;
                write_file(STATE_FILE, "sleep");
                continue;
            }

            /* ── 自适应录音 → ASR 识别指令 → 写入 result.txt ── */
            snd_pcm_prepare(g_pcm);
            int bytes = audio_record_until_silence(CMD_RECORD_SECS);

            if (bytes <= 0) {
                usleep(50000);
                continue;
            }

            write_file(STATE_FILE, "command");
            char *cmd = run_asr();
            printf("[ASR-指令] %s\n", cmd ? cmd : "(空)");

            if (cmd && *cmd) {
                write_file(RESULT_FILE, cmd);
                write_file(USER_QUERY_FILE, cmd);
            }

            state = S_SLEEP;
            write_file(STATE_FILE, "sleep");
            printf("[STATE] 回到休眠 (等待TTS播完)\n\n");
            sleep(4);  /* 等TTS播完, 防止自触发 */
            continue;
        }
    }

    if (g_pcm) { snd_pcm_drain(g_pcm); snd_pcm_close(g_pcm); }
    write_file(STATE_FILE, "sleep");
    printf("[EXIT] 引擎已停止\n");
    return 0;
}

/**
 * mainwindow.h — 智能家居 QT 主窗口
 * ====================================
 * 功能:
 *   - 手势左右挥动 → TabWidget 翻页 (监听 gesture.txt)
 *   - 传感器数据实时显示 (读取 sensor_data.txt)
 *   - 设备控制: LED/风扇/舵机/继电器/蜂鸣器 (ioctl/sysfs)
 *   - 语音指令日志 (读取 result.txt)
 *   - AI对话回复显示 (读取 llm_response.txt)
 *
 * 架构: 直接读写文件/设备节点, 不依赖 Hal 库
 * 与 ctrl_dev 通过文件管道协作:
 *   ctrl_dev 写入 sensor_data.txt → QT 读取显示
 *   QT 写入 device_cmd.txt → ctrl_dev 执行 (可选)
 *   hand_gesture.py 写入 gesture.txt → QT 读取翻页
 */

#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QTabWidget>
#include <QTimer>
#include <QFileSystemWatcher>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QTextEdit>
#include <QLCDNumber>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QPropertyAnimation>
#include <QGraphicsOpacityEffect>

/* ── 设备路径 (与 ctrl_dev.c 一致) ── */
#define LED_PATH        "/sys/class/leds/led%d/brightness"
#define BUZZER_PATH     "/sys/devices/platform/pwm/pwm.2"
#define ADC_PATH        "/dev/adc"
#define DC_MOTOR_PATH   "/dev/dc_motor"
#define SERVO_PATH      "/dev/servo"
#define RELAY_PATH      "/dev/relay"

#define GESTURE_FILE    "/app/gesture.txt"
#define SENSOR_FILE     "/app/sensor_data.txt"
#define RESULT_FILE      "/app/result.txt"
#define LLM_RESPONSE_FILE "/app/llm_response.txt"
#define DEVICE_CMD_FILE   "/app/device_cmd.txt"

/* ── ioctl 命令 (已验证) ── */
#define MY_IO(a,b)      ((a)<<8|(b))
#define SET_CHANNEL     MY_IO('A', 0)
#define MOTOR_ON        MY_IO('D', 0)
#define MOTOR_OFF       MY_IO('D', 1)
#define RELAY_ON        MY_IO('R', 0)
#define RELAY_OFF       MY_IO('R', 1)
#define SERVO(n)        MY_IO('S', n)

/* ADC 通道 */
#define ADC_CH_SMOKE    5
#define ADC_CH_LIGHT    6
#define ADC_CH_ALCOHOL  7

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

private slots:
    /* ── 手势 ── */
    void pollGesture();

    /* ── 传感器轮询 ── */
    void pollSensors();

    /* ── 设备控制 ── */
    void led1Toggle();
    void led2Toggle();
    void led3Toggle();
    void ledAllOn();
    void ledAllOff();
    void fanToggle();
    void relayToggle();
    void beepToggle();
    void servoChanged(int value);
    void toggleTheme();

    /* ── 语音/AI 日志 ── */
    void pollVoiceLog();

private:
    /* ── 硬件操作 (内联, 无额外依赖) ── */
    int  ledWrite(int n, int on);
    int  buzzerWrite(int freq, int duty);
    int  adcReadChannel(int channel);
    int  motorIo(int cmd);
    int  relayIo(int cmd);
    int  servoIo(int angle);
    int  readFileInt(const char *path);
    void writeFileStr(const char *path, const char *str);

    /* ── 初始化 ── */
    void setupUi();
    void setupStyleSheet();

    /* ── 页面组件 ── */
    QTabWidget  *m_tabs;

    /* Page 0: 首页状态总览 */
    QLabel      *m_gestureLabel;
    QLabel      *m_tempLabel;
    QLabel      *m_humLabel;
    QLabel      *m_adcSmokeLabel;
    QLabel      *m_adcLightLabel;
    QLabel      *m_adcAlcoholLabel;
    QLabel      *m_ledStatusLabel;
    QLabel      *m_fanStatusLabel;
    QLabel      *m_relayStatusLabel;
    QLabel      *m_voiceLastLabel;

    /* Page 1: LED 控制 */
    QPushButton *m_led1Btn, *m_led2Btn, *m_led3Btn;
    QPushButton *m_ledAllOnBtn, *m_ledAllOffBtn;

    /* Page 2: 风扇+继电器+蜂鸣器 */
    QPushButton *m_fanBtn, *m_relayBtn, *m_beepBtn;
    QSlider     *m_servoSlider;
    QLabel      *m_servoValueLabel;

    /* Page 3: 传感器详情 */
    QLCDNumber  *m_lcdTemp, *m_lcdHum;
    QLCDNumber  *m_lcdSmoke, *m_lcdLight, *m_lcdAlcohol;

    /* Page 4: 语音/AI 日志 */
    QTextEdit   *m_logView;

    /* ── 定时器 ── */
    QTimer       *m_sensorTimer;
    QTimer       *m_voiceTimer;
    QTimer       *m_gestureTimer;

    /* ── 状态 ── */
    QString m_lastGesture;
    int m_ledState[3];
    int m_fanState;
    int m_relayState;
    int m_beepState;
    int m_servoAngle;
    int m_currentTab;

    /* ── 传感器上一次值 (用于动画) ── */
    int m_lastTemp, m_lastHum, m_lastSmoke, m_lastLight, m_lastAlcohol;

    /* ── 持久 fd (避免反复开关导致 GPIO 冲突) ── */
    int m_servoFd;

    /* ── 主题 ── */
    bool m_darkTheme;
};

#endif // MAINWINDOW_H

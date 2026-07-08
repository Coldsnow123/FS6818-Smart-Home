/**
 * mainwindow.cpp — 智能家居 QT 主窗口实现
 */

#include "mainwindow.h"

#include <QDebug>
#include <QFile>
#include <QFont>
#include <QGraphicsDropShadowEffect>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ================================================================
 * 硬件操作 (直接 ioctl/sysfs, 不依赖外部 Hal 库)
 * ================================================================ */

int MainWindow::ledWrite(int n, int on)
{
    char path[64];
    snprintf(path, sizeof(path), LED_PATH, n);
    int fd = ::open(path, O_WRONLY);
    if (fd < 0) return -1;
    /* 0=亮, 1=灭 — FS6818 底板 LED 是低电平驱动 */
    const char *val = on ? "0" : "1";
    ::write(fd, val, 1);
    ::close(fd);
    return 0;
}

int MainWindow::buzzerWrite(int freq, int duty)
{
    int fd = ::open(BUZZER_PATH, O_WRONLY);
    if (fd < 0) return -1;
    char buf[32];
    snprintf(buf, sizeof(buf), "%d,%d", freq, duty);
    ::write(fd, buf, strlen(buf));
    ::close(fd);
    return 0;
}

int MainWindow::adcReadChannel(int channel)
{
    int fd = ::open(ADC_PATH, O_RDWR);
    if (fd < 0) return -1;

    ::ioctl(fd, SET_CHANNEL, channel);

    int data = 0;
    int n = (int)::read(fd, &data, sizeof(data));
    ::close(fd);

    if (n == sizeof(data))
        return data & 0xFFF;
    return -1;
}

int MainWindow::motorIo(int cmd)
{
    /* GPIOC30 = GPIO94, 当前 D13=ON → 连电机.
     * /dev/dc_motor 和 /dev/relay 驱动都有问题, 直接用 GPIO sysfs */
    int val = (cmd == MOTOR_ON) ? 1 : 0;

    /* 导出 GPIO94 (如尚未导出) */
    int exp = ::open("/sys/class/gpio/export", O_WRONLY);
    if (exp >= 0) {
        char buf[8]; int n = snprintf(buf, sizeof(buf), "94");
        ::write(exp, buf, n); ::close(exp);
    }

    /* 设为输出 */
    int dir = ::open("/sys/class/gpio/gpio94/direction", O_WRONLY);
    if (dir >= 0) { ::write(dir, "out", 3); ::close(dir); }

    /* 写值: 1=ON 0=OFF */
    int vf = ::open("/sys/class/gpio/gpio94/value", O_WRONLY);
    if (vf >= 0) {
        char c = val ? '1' : '0';
        ::write(vf, &c, 1); ::close(vf);
        qDebug() << "[FAN] GPIO94 =" << val;
        return 0;
    }
    qDebug() << "[FAN] GPIO94 write failed, errno=" << errno;
    return -1;
}

int MainWindow::relayIo(int cmd)
{
    int fd = ::open(RELAY_PATH, O_RDWR);
    if (fd < 0) return -1;
    int r = ::ioctl(fd, cmd);
    ::close(fd);
    return r;
}

int MainWindow::servoIo(int angle)
{
    if (m_servoFd < 0) return -1;
    /* 角度映射: 0→0°, 1→45°, 2→90°, 3→135°, 4→180° */
    int idx = angle / 45;
    if (idx < 0) idx = 0;
    if (idx > 4) idx = 4;
    return ::ioctl(m_servoFd, SERVO(idx));
}

int MainWindow::readFileInt(const char *path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return -1;
    QByteArray data = f.readAll().trimmed();
    f.close();
    return data.toInt();
}

void MainWindow::writeFileStr(const char *path, const char *str)
{
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(str, qstrlen(str));
        f.close();
    }
}

/* ================================================================
 * 构造函数 / 析构函数
 * ================================================================ */

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , m_gestureTimer(nullptr)
{
    /* 状态初始化 */
    for (int i = 0; i < 3; i++) m_ledState[i] = 0;
    m_fanState    = 0;
    m_relayState  = 0;
    m_beepState   = 0;
    m_servoAngle  = 90;
    m_currentTab  = 0;
    m_lastTemp = m_lastHum = m_lastSmoke = m_lastLight = m_lastAlcohol = -1;
    m_servoFd = -1;
    m_darkTheme = true;

    /* ── 持久打开舵机设备 (避免反复开关导致 GPIO EBUSY) ── */
    m_servoFd = ::open(SERVO_PATH, O_RDWR);
    if (m_servoFd < 0)
        qDebug() << "[舵机] 打不开" << SERVO_PATH;

    setupUi();
    setupStyleSheet();

    /* ── 启动时确保所有 LED 关闭 ── */
    ledAllOff();

    /* ── 手势轮询 (QFileSystemWatcher在NFS上不可靠, 改定时器) ── */
    m_gestureTimer = new QTimer(this);
    connect(m_gestureTimer, &QTimer::timeout, this, &MainWindow::pollGesture);
    m_gestureTimer->start(500);  /* 每0.5秒检查一次 */
    m_lastGesture = "";

    /* ── 传感器轮询 (每2秒, 与 ctrl_dev 同步) ── */
    m_sensorTimer = new QTimer(this);
    connect(m_sensorTimer, &QTimer::timeout, this, &MainWindow::pollSensors);
    m_sensorTimer->start(2000);

    /* ── 语音日志轮询 (每1秒) ── */
    m_voiceTimer = new QTimer(this);
    connect(m_voiceTimer, &QTimer::timeout, this, &MainWindow::pollVoiceLog);
    m_voiceTimer->start(1000);

    /* 首次立即读取 */
    pollSensors();
    pollVoiceLog();

    qDebug() << "[smart_home] QT GUI 已启动, 监控" << GESTURE_FILE;
}

MainWindow::~MainWindow()
{
    /* 关闭所有设备 */
    for (int i = 1; i <= 3; i++) ledWrite(i, 0);
    buzzerWrite(0, 0);
    motorIo(MOTOR_OFF);
    relayIo(RELAY_OFF);
    if (m_servoFd >= 0) ::close(m_servoFd);
}

/* ================================================================
 * UI 构建
 * ================================================================ */

void MainWindow::setupUi()
{
    /* 窗口基本设置 */
    setWindowTitle(QString::fromUtf8("智能家居控制中心"));
    setMinimumSize(1024, 600);
    resize(1024, 600);

    QWidget *central = new QWidget(this);
    setCentralWidget(central);
    QVBoxLayout *mainLayout = new QVBoxLayout(central);
    mainLayout->setContentsMargins(2, 2, 2, 2);
    mainLayout->setSpacing(2);

    m_tabs = new QTabWidget(central);
    m_tabs->setTabPosition(QTabWidget::West);
    m_tabs->setIconSize(QSize(20, 20));
    m_tabs->setStyleSheet(
        "QTabBar::tab { min-width: 52px; max-width: 52px; min-height: 55px; font-size: 11px; }"
    );
    mainLayout->addWidget(m_tabs);

    /* 设置全局中文字体 */
    QFont cnFont("sans-serif", 10);
    cnFont.setPointSize(10);
    m_tabs->setFont(cnFont);

    /* ========== Page 0: 首页状态总览 ========== */
    QWidget *page0 = new QWidget();
    QGridLayout *g0 = new QGridLayout(page0);
    g0->setSpacing(10);

    QLabel *title0 = new QLabel(QString::fromUtf8("<h2>智能家居状态总览</h2>"));
    g0->addWidget(title0, 0, 0, 1, 2);

    /* 主题切换按钮 */
    QPushButton *themeBtn = new QPushButton(QString::fromUtf8("☀/🌙 主题"));
    themeBtn->setMinimumWidth(130);
    themeBtn->setMinimumHeight(50);
    themeBtn->setFont(QFont("sans-serif", 13));
    g0->addWidget(themeBtn, 0, 2, Qt::AlignRight);
    connect(themeBtn, &QPushButton::clicked, this, &MainWindow::toggleTheme);

    /* 手势状态 */
    QGroupBox *gbGesture = new QGroupBox(QString::fromUtf8("手势识别"));
    QVBoxLayout *vg = new QVBoxLayout(gbGesture);
    m_gestureLabel = new QLabel(QString::fromUtf8("等待手势..."));
    m_gestureLabel->setStyleSheet("font-size: 18px; color: #4CAF50;");
    vg->addWidget(m_gestureLabel);
    g0->addWidget(gbGesture, 1, 0);

    /* 语音状态 */
    QGroupBox *gbVoice = new QGroupBox(QString::fromUtf8("最近语音指令"));
    QVBoxLayout *vv = new QVBoxLayout(gbVoice);
    m_voiceLastLabel = new QLabel(QString::fromUtf8("等待语音..."));
    m_voiceLastLabel->setWordWrap(true);
    vv->addWidget(m_voiceLastLabel);
    g0->addWidget(gbVoice, 1, 1, 1, 2);

    /* 传感器 */
    QGroupBox *gbSensor = new QGroupBox(QString::fromUtf8("传感器数据"));
    QGridLayout *gs = new QGridLayout(gbSensor);

    gs->addWidget(new QLabel(QString::fromUtf8("温度:")), 0, 0);
    m_tempLabel = new QLabel("-- °C");
    m_tempLabel->setStyleSheet("font-size: 16px; font-weight: bold;");
    gs->addWidget(m_tempLabel, 0, 1);

    gs->addWidget(new QLabel(QString::fromUtf8("湿度:")), 0, 2);
    m_humLabel = new QLabel("-- %");
    m_humLabel->setStyleSheet("font-size: 16px; font-weight: bold;");
    gs->addWidget(m_humLabel, 0, 3);

    gs->addWidget(new QLabel(QString::fromUtf8("烟雾 ADC:")), 1, 0);
    m_adcSmokeLabel = new QLabel("--");
    gs->addWidget(m_adcSmokeLabel, 1, 1);

    gs->addWidget(new QLabel(QString::fromUtf8("光强 ADC:")), 1, 2);
    m_adcLightLabel = new QLabel("--");
    gs->addWidget(m_adcLightLabel, 1, 3);

    gs->addWidget(new QLabel(QString::fromUtf8("酒精 ADC:")), 2, 0);
    m_adcAlcoholLabel = new QLabel("--");
    gs->addWidget(m_adcAlcoholLabel, 2, 1);

    g0->addWidget(gbSensor, 2, 0, 1, 3);

    /* 设备状态 */
    QGroupBox *gbDev = new QGroupBox(QString::fromUtf8("设备状态"));
    QGridLayout *gd = new QGridLayout(gbDev);

    gd->addWidget(new QLabel(QString::fromUtf8("LED:")), 0, 0);
    m_ledStatusLabel = new QLabel(QString::fromUtf8("全部关闭"));
    gd->addWidget(m_ledStatusLabel, 0, 1);

    gd->addWidget(new QLabel(QString::fromUtf8("风扇:")), 1, 0);
    m_fanStatusLabel = new QLabel(QString::fromUtf8("关闭"));
    gd->addWidget(m_fanStatusLabel, 1, 1);

    gd->addWidget(new QLabel(QString::fromUtf8("继电器:")), 2, 0);
    m_relayStatusLabel = new QLabel(QString::fromUtf8("断开"));
    gd->addWidget(m_relayStatusLabel, 2, 1);

    g0->addWidget(gbDev, 3, 0, 1, 3);
    g0->setRowStretch(4, 1);

    m_tabs->addTab(page0, QString::fromUtf8("🏠 首页"));

    /* ========== Page 1: LED 控制 ========== */
    QWidget *page1 = new QWidget();
    QGridLayout *g1 = new QGridLayout(page1);
    g1->setSpacing(15);

    QLabel *t1 = new QLabel(QString::fromUtf8("<h2>LED 灯光控制</h2>"));
    g1->addWidget(t1, 0, 0, 1, 3);

    m_led1Btn = new QPushButton(QString::fromUtf8("LED1 (红)"));
    m_led2Btn = new QPushButton(QString::fromUtf8("LED2 (绿)"));
    m_led3Btn = new QPushButton(QString::fromUtf8("LED3 (蓝)"));
    m_ledAllOnBtn  = new QPushButton(QString::fromUtf8("全部打开"));
    m_ledAllOffBtn = new QPushButton(QString::fromUtf8("全部关闭"));

    QList<QPushButton*> ledBtns = { m_led1Btn, m_led2Btn, m_led3Btn,
                                     m_ledAllOnBtn, m_ledAllOffBtn };
    for (auto *b : ledBtns) {
        b->setMinimumHeight(52);
        b->setFont(QFont("sans-serif", 13));
    }

    g1->addWidget(m_led1Btn, 1, 0);
    g1->addWidget(m_led2Btn, 1, 1);
    g1->addWidget(m_led3Btn, 1, 2);
    g1->addWidget(m_ledAllOnBtn, 2, 0);
    g1->addWidget(m_ledAllOffBtn, 2, 1);
    g1->setRowStretch(3, 1);

    connect(m_led1Btn, &QPushButton::clicked, this, &MainWindow::led1Toggle);
    connect(m_led2Btn, &QPushButton::clicked, this, &MainWindow::led2Toggle);
    connect(m_led3Btn, &QPushButton::clicked, this, &MainWindow::led3Toggle);
    connect(m_ledAllOnBtn,  &QPushButton::clicked, this, &MainWindow::ledAllOn);
    connect(m_ledAllOffBtn, &QPushButton::clicked, this, &MainWindow::ledAllOff);

    m_tabs->addTab(page1, QString::fromUtf8("💡 LED"));

    /* ========== Page 2: 风扇+继电器+蜂鸣器+舵机 ========== */
    QWidget *page2 = new QWidget();
    QVBoxLayout *v2 = new QVBoxLayout(page2);
    v2->setSpacing(15);

    QLabel *t2 = new QLabel(QString::fromUtf8("<h2>设备控制</h2>"));
    v2->addWidget(t2);

    m_fanBtn   = new QPushButton(QString::fromUtf8("风扇: 关闭"));
    m_relayBtn = new QPushButton(QString::fromUtf8("继电器 (GPIOC30冲突-不可用)"));
    m_relayBtn->setEnabled(false);
    m_beepBtn  = new QPushButton(QString::fromUtf8("蜂鸣器: 关闭"));
    for (auto *b : { m_fanBtn, m_relayBtn, m_beepBtn }) {
        b->setMinimumHeight(52);
        b->setFont(QFont("sans-serif", 13));
    }
    v2->addWidget(m_fanBtn);
    v2->addWidget(m_relayBtn);
    v2->addWidget(m_beepBtn);

    /* GPIO冲突说明 */
    QLabel *gpioNote = new QLabel(QString::fromUtf8(
        "⚠ GPIO冲突: GPIOC30 同时连接风扇(D13)和继电器(D16)\n"
        "  当前拨码 D13=ON D16=OFF → 风扇优先, 继电器不可用"));
    gpioNote->setStyleSheet("color: #ff9800; font-size: 12px; padding: 8px; "
                            "background: #2a1a00; border-radius: 4px;");
    gpioNote->setWordWrap(true);
    v2->addWidget(gpioNote);

    /* 舵机滑块 — 松手触发, 屏幕可能微闪 */
    QLabel *svLabel = new QLabel(QString::fromUtf8("舵机角度 (松手生效, 屏幕微闪正常)"));
    svLabel->setStyleSheet("color: #ffb74d; font-size: 11px;");
    svLabel->setFont(QFont("sans-serif", 11));
    v2->addWidget(svLabel);

    QHBoxLayout *svRow = new QHBoxLayout();
    m_servoSlider = new QSlider(Qt::Horizontal);
    m_servoSlider->setRange(0, 180);
    m_servoSlider->setValue(90);
    m_servoSlider->setTickPosition(QSlider::TicksBelow);
    m_servoSlider->setTickInterval(45);
    m_servoSlider->setMinimumHeight(50);
    svRow->addWidget(m_servoSlider);

    m_servoValueLabel = new QLabel("90°");
    m_servoValueLabel->setMinimumWidth(50);
    m_servoValueLabel->setFont(QFont("sans-serif", 14));
    svRow->addWidget(m_servoValueLabel);
    v2->addLayout(svRow);

    /* +/- 步进按钮 */
    QHBoxLayout *stepRow = new QHBoxLayout();
    QPushButton *btnMinus = new QPushButton(QString::fromUtf8("− 10°"));
    QPushButton *btnPlus  = new QPushButton(QString::fromUtf8("+ 10°"));
    btnMinus->setMinimumHeight(46);
    btnPlus->setMinimumHeight(46);
    btnMinus->setFont(QFont("sans-serif", 13));
    btnPlus->setFont(QFont("sans-serif", 13));
    stepRow->addWidget(btnMinus);
    stepRow->addWidget(btnPlus);
    v2->addLayout(stepRow);
    connect(btnMinus, &QPushButton::clicked, [this](){
        m_servoSlider->setValue(qMax(0, m_servoSlider->value() - 10));
    });
    connect(btnPlus, &QPushButton::clicked, [this](){
        m_servoSlider->setValue(qMin(180, m_servoSlider->value() + 10));
    });

    v2->addStretch();

    connect(m_fanBtn,   &QPushButton::clicked, this, &MainWindow::fanToggle);
    connect(m_relayBtn, &QPushButton::clicked, this, &MainWindow::relayToggle);
    connect(m_beepBtn,  &QPushButton::clicked, this, &MainWindow::beepToggle);
    /* 防抖: 拖动中每150ms触发, 松手/点击立即触发 */
    QTimer *servoDebounce = new QTimer(this);
    servoDebounce->setSingleShot(true);
    servoDebounce->setInterval(150);
    connect(servoDebounce, &QTimer::timeout, [this](){
        int v = m_servoSlider->value();
        m_servoAngle = v;
        servoIo(v);
        m_servoValueLabel->setText(QString("%1°").arg(v));
        qDebug() << "[舵机] 角度:" << v;
    });
    connect(m_servoSlider, &QSlider::valueChanged, [this,servoDebounce](int v){
        m_servoValueLabel->setText(QString("%1°").arg(v));
        servoDebounce->start(); /* 拖动中持续重置定时器, 松手150ms后触发 */
    });

    m_tabs->addTab(page2, QString::fromUtf8("⚙ 设备"));

    /* ========== Page 3: 传感器详情 (LCD数字显示) ========== */
    QWidget *page3 = new QWidget();
    QGridLayout *g3 = new QGridLayout(page3);
    g3->setSpacing(15);

    QLabel *t3 = new QLabel(QString::fromUtf8("<h2>传感器实时数据</h2>"));
    g3->addWidget(t3, 0, 0, 1, 4);

    auto makeLcdGroup = [](const QString &title, QLCDNumber *&lcd) -> QGroupBox* {
        QGroupBox *gb = new QGroupBox(title);
        QVBoxLayout *vl = new QVBoxLayout(gb);
        lcd = new QLCDNumber();
        lcd->setDigitCount(5);
        lcd->setSegmentStyle(QLCDNumber::Flat);
        lcd->setMinimumHeight(60);
        lcd->setStyleSheet(
            "QLCDNumber { background-color: #1a1a2e; color: #00ff88;"
            " border: 2px solid #333; border-radius: 6px; padding: 5px; }");
        vl->addWidget(lcd);
        return gb;
    };

    g3->addWidget(makeLcdGroup(QString::fromUtf8("温度 (°C)"),  m_lcdTemp),     1, 0);
    g3->addWidget(makeLcdGroup(QString::fromUtf8("湿度 (%)"),   m_lcdHum),      1, 1);
    g3->addWidget(makeLcdGroup(QString::fromUtf8("烟雾 ADC"),   m_lcdSmoke),    2, 0);
    g3->addWidget(makeLcdGroup(QString::fromUtf8("光强 ADC"),   m_lcdLight),    2, 1);
    g3->addWidget(makeLcdGroup(QString::fromUtf8("酒精 ADC"),   m_lcdAlcohol),  3, 0);

    g3->setRowStretch(4, 1);
    m_lcdTemp->display("--");
    m_lcdHum->display("--");
    m_lcdSmoke->display("--");
    m_lcdLight->display("--");
    m_lcdAlcohol->display("--");

    m_tabs->addTab(page3, QString::fromUtf8("📊 传感器"));

    /* ========== Page 4: 语音/AI 日志 ========== */
    QWidget *page4 = new QWidget();
    QVBoxLayout *v4 = new QVBoxLayout(page4);

    QLabel *t4 = new QLabel(QString::fromUtf8("<h2>语音指令 & AI 对话日志</h2>"));
    v4->addWidget(t4);

    m_logView = new QTextEdit();
    m_logView->setReadOnly(true);
    m_logView->setStyleSheet(
        "QTextEdit { background-color: #0d1117; color: #c9d1d9;"
        " font-family: 'Noto Sans Mono CJK SC', monospace; font-size: 12px;"
        " border: 1px solid #30363d; border-radius: 4px; padding: 8px; }");
    v4->addWidget(m_logView);

    m_tabs->addTab(page4, QString::fromUtf8("📝 日志"));
}

/* ================================================================
 * 样式表
 * ================================================================ */

void MainWindow::setupStyleSheet()
{
    setStyleSheet(
        /* ── 全局 ── */
        "QMainWindow {"
        "  background: qlineargradient(x1:0,y1:0,x2:0,y2:1,"
        "    stop:0 #0f0c29, stop:0.5 #1a1a3e, stop:1 #24243e); }"

        "QWidget { font-size: 14px; color: #e0e0e0; }"

        /* ── TabWidget ── */
        "QTabWidget::pane {"
        "  border: 1px solid #3a3a5a; border-radius: 8px;"
        "  background: rgba(20,20,50,0.85); margin: 2px; }"

        "QTabBar::tab {"
        "  background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #2a2a4a, stop:1 #1a1a3a);"
        "  color: #aaa; padding: 12px 8px; margin: 2px 0;"
        "  border-radius: 4px; font-size: 14px; }"

        "QTabBar::tab:selected {"
        "  background: qlineargradient(x1:0,y1:0,x2:1,y2:0,"
        "    stop:0 #4a6cf7, stop:0.5 #6a8cf7, stop:1 #8aacf7);"
        "  color: white; font-weight: bold; }"

        "QTabBar::tab:hover:!selected { background: #3a3a5a; color: #ddd; }"

        /* ── 按钮 ── */
        "QPushButton {"
        "  background: qlineargradient(x1:0,y1:0,x2:0,y2:1,"
        "    stop:0 #4a6cf7, stop:1 #3a5ce5);"
        "  color: white; border: none; border-radius: 8px;"
        "  padding: 14px 16px; font-weight: bold;"
        "  min-height: 48px; }"

        "QPushButton:hover {"
        "  background: qlineargradient(x1:0,y1:0,x2:0,y2:1,"
        "    stop:0 #5a7cf7, stop:1 #4a6cf5); }"

        "QPushButton:pressed {"
        "  background: qlineargradient(x1:0,y1:0,x2:0,y2:1,"
        "    stop:0 #2a4cd7, stop:1 #1a3cc5); }"

        "QPushButton:disabled {"
        "  background: #3a3a3a; color: #666; }"

        /* ── GroupBox ── */
        "QGroupBox {"
        "  font-weight: bold; font-size: 16px; color: #8ab4f8;"
        "  border: 1px solid #3a3a5a; border-radius: 8px;"
        "  margin-top: 8px; padding: 12px 6px 6px 6px;"
        "  background: rgba(30,30,60,0.6); }"

        "QGroupBox::title {"
        "  subcontrol-origin: margin; left: 12px; padding: 0 6px; }"

        /* ── Slider ── */
        "QSlider::groove:horizontal {"
        "  height: 16px; background: #2a2a4a; border-radius: 8px; }"

        "QSlider::handle:horizontal {"
        "  background: qlineargradient(x1:0,y1:0,x2:0,y2:1,"
        "    stop:0 #6a8cf7, stop:1 #4a6cf7);"
        "  width: 36px; margin: -12px 0; border-radius: 18px;"
        "  border: 2px solid #8aacf7; }"

        "QSlider::sub-page:horizontal {"
        "  background: #4a6cf7; border-radius: 4px; }"

        /* ── LCD ── */
        "QLCDNumber {"
        "  background: #0a0a1e; color: #00ff88;"
        "  border: 2px solid #2a2a4a; border-radius: 8px;"
        "  padding: 6px; font-weight: bold; }"

        /* ── 标签 ── */
        "QLabel { color: #c0c0d0; }"

        /* ── QTextEdit (日志) ── */
        "QTextEdit {"
        "  background: #0a0a1e; color: #c0c0d0;"
        "  font-family: 'DejaVu Sans Mono', monospace; font-size: 13px;"
        "  border: 1px solid #2a2a4a; border-radius: 6px;"
        "  padding: 10px; }"
    );

    /* LED 按钮单独配色 */
    m_led1Btn->setStyleSheet(
        "QPushButton {"
        "  background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #e74c3c, stop:1 #c0392b);"
        "  color: white; padding: 14px; font-weight: bold; border-radius: 8px; }"
        "QPushButton:hover { background: qlineargradient(x1:0,y1:0,x2:0,y2:1,"
        "  stop:0 #f75c4c, stop:1 #d0493b); }");

    m_led2Btn->setStyleSheet(
        "QPushButton {"
        "  background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #27ae60, stop:1 #1e8449);"
        "  color: white; padding: 14px; font-weight: bold; border-radius: 8px; }"
        "QPushButton:hover { background: qlineargradient(x1:0,y1:0,x2:0,y2:1,"
        "  stop:0 #37be70, stop:1 #2e9459); }");

    m_led3Btn->setStyleSheet(
        "QPushButton {"
        "  background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #2980b9, stop:1 #1f6fa5);"
        "  color: white; padding: 14px; font-weight: bold; border-radius: 8px; }"
        "QPushButton:hover { background: qlineargradient(x1:0,y1:0,x2:0,y2:1,"
        "  stop:0 #3990c9, stop:1 #2f7fb5); }");

    /* 风扇按钮绿色 */
    m_fanBtn->setStyleSheet(
        "QPushButton {"
        "  background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #00897b, stop:1 #00695c);"
        "  color: white; padding: 14px; font-weight: bold; border-radius: 8px; }"
        "QPushButton:hover { background: qlineargradient(x1:0,y1:0,x2:0,y2:1,"
        "  stop:0 #10998b, stop:1 #00796c); }");

    /* 蜂鸣器按钮橙色 */
    m_beepBtn->setStyleSheet(
        "QPushButton {"
        "  background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #f57c00, stop:1 #e65100);"
        "  color: white; padding: 14px; font-weight: bold; border-radius: 8px; }"
        "QPushButton:hover { background: qlineargradient(x1:0,y1:0,x2:0,y2:1,"
        "  stop:0 #ff8c10, stop:1 #f66100); }");
}

/* ================================================================
 * 主题切换
 * ================================================================ */

void MainWindow::toggleTheme()
{
    m_darkTheme = !m_darkTheme;

    if (m_darkTheme) {
        setupStyleSheet();  /* 暗色 */
    } else {
        /* 亮色主题 */
        setStyleSheet(
            "QMainWindow { background: #f5f5f5; }"
            "QWidget { font-size: 14px; color: #333; }"
            "QTabWidget::pane { border: 1px solid #ccc; border-radius: 8px; background: #fff; }"
            "QTabBar::tab { background: #e0e0e0; color: #555; padding: 12px 8px; margin: 2px 0;"
            "  border-radius: 4px; font-size: 13px; }"
            "QTabBar::tab:selected { background: #4a6cf7; color: white; font-weight: bold; }"
            "QPushButton { background: #4a6cf7; color: white; border: none; border-radius: 8px;"
            "  padding: 14px 16px; font-weight: bold; min-height: 48px; }"
            "QPushButton:hover { background: #5a7cf7; }"
            "QPushButton:pressed { background: #3a5cd7; }"
            "QPushButton:disabled { background: #ccc; color: #999; }"
            "QGroupBox { font-weight: bold; font-size: 15px; color: #333;"
            "  border: 1px solid #ddd; border-radius: 8px; margin-top: 8px;"
            "  padding: 12px 6px 6px 6px; background: #fafafa; }"
            "QSlider::groove:horizontal { height: 16px; background: #ddd; border-radius: 8px; }"
            "QSlider::handle:horizontal { background: #4a6cf7; width: 36px; margin: -12px 0;"
            "  border-radius: 18px; border: 2px solid #6a8cf7; }"
            "QSlider::sub-page:horizontal { background: #4a6cf7; border-radius: 8px; }"
            "QLCDNumber { background: #fff; color: #333; border: 2px solid #ddd;"
            "  border-radius: 8px; padding: 6px; }"
            "QLabel { color: #555; }"
            "QTextEdit { background: #fff; color: #333; font-size: 12px;"
            "  border: 1px solid #ddd; border-radius: 6px; padding: 10px; }"
        );
    }

    qDebug() << "[主题]" << (m_darkTheme ? "暗色" : "亮色");
}

/* ================================================================
 * 手势处理 — 翻页
 * ================================================================ */

void MainWindow::pollGesture()
{
    QFile f(GESTURE_FILE);
    if (!f.open(QIODevice::ReadOnly)) return;
    QString gesture = QString::fromUtf8(f.readAll()).trimmed();
    f.close();

    if (gesture.isEmpty()) return;

    // 读完立即清空, 确保下次同方向也能触发
    QFile::resize(GESTURE_FILE, 0);

    int total = m_tabs->count();
    if (gesture == "swipe_right") {
        m_currentTab = (m_currentTab + 1) % total;
        m_tabs->setCurrentIndex(m_currentTab);
        m_gestureLabel->setText(QString::fromUtf8("→ 右挥 → 第%1页")
                                .arg(m_currentTab + 1));
        m_gestureLabel->setStyleSheet("font-size: 18px; color: #2196F3;");
        qDebug() << "[手势] 右挥 → 第" << m_currentTab << "页";
    }
    else if (gesture == "swipe_left") {
        m_currentTab = (m_currentTab - 1 + total) % total;
        m_tabs->setCurrentIndex(m_currentTab);
        m_gestureLabel->setText(QString::fromUtf8("← 左挥 ← 第%1页")
                                .arg(m_currentTab + 1));
        m_gestureLabel->setStyleSheet("font-size: 18px; color: #FF9800;");
        qDebug() << "[手势] 左挥 → 第" << m_currentTab << "页";
    }
}

/* ================================================================
 * 传感器轮询 — 读 sensor_data.txt (由 ctrl_dev 写入)
 * ================================================================ */

void MainWindow::pollSensors()
{
    QFile f(SENSOR_FILE);
    if (!f.open(QIODevice::ReadOnly)) {
        qDebug() << "[SENSOR] 无法打开" << SENSOR_FILE << ":" << f.errorString();
        return;
    }
    QString data = QString::fromUtf8(f.readAll());
    f.close();

    if (data.isEmpty()) {
        qDebug() << "[SENSOR] 文件为空";
        return;
    }

    /* 解析 sensor_data.txt (ctrl_dev 写入, 避免 ADC 冲突) */
    int temp = -1, hum = -1, smoke = -1, light = -1, alcohol = -1;
    for (const QString &line : data.split('\n')) {
        QString t = line.trimmed();
        if (t.startsWith("temp="))       temp    = (int)(t.mid(5).toDouble() * 10);
        else if (t.startsWith("hum="))   hum     = t.mid(4).toInt();
        else if (t.startsWith("smoke=")) smoke   = t.mid(6).toInt();
        else if (t.startsWith("light=")) light   = t.mid(6).toInt();
        else if (t.startsWith("alcohol=")) alcohol = t.mid(8).toInt();
    }

    qDebug() << "[SENSOR] 解析: temp=" << temp << "hum=" << hum
             << "smoke=" << smoke << "light=" << light << "alcohol=" << alcohol;

    /* ── 动画辅助: 值变化时闪烁 ── */
    auto pulseLabel = [](QLabel *lbl, const QString &text, const QString &color) {
        if (lbl->text() != text) {
            lbl->setText(text);
            lbl->setStyleSheet(QString("font-size: 18px; font-weight: bold; color: %1;"
                "background: rgba(255,255,255,0.08); border-radius: 4px; padding: 2px 8px;").arg(color));
        }
    };

    if (temp >= 0 && temp != m_lastTemp) {
        m_lastTemp = temp;
        QString txt = QString("%1.%2 °C").arg(temp/10).arg(temp%10);
        m_tempLabel->setText(txt);
        m_lcdTemp->display(QString("%1.%2").arg(temp/10).arg(temp%10));
        pulseLabel(m_tempLabel, txt, temp > 350 ? "#ff5252" : "#4fc3f7");
    }
    if (hum >= 0 && hum != m_lastHum) {
        m_lastHum = hum;
        QString txt = QString("%1 %").arg(hum);
        m_humLabel->setText(txt);
        m_lcdHum->display(hum);
        pulseLabel(m_humLabel, txt, "#81c784");
    }

    /* 烟雾 MQ-5: 洁净空气<100, 有烟>1000 */
    if (smoke >= 0 && smoke != m_lastSmoke) {
        m_lastSmoke = smoke;
        int mv = smoke * 1800 / 4096;
        QString level = smoke < 200 ? QString::fromUtf8("洁净")
                     : smoke < 800 ? QString::fromUtf8("注意")
                     : QString::fromUtf8("危险!");
        QString color = smoke < 200 ? "#81c784" : smoke < 800 ? "#ffb74d" : "#ff5252";
        pulseLabel(m_adcSmokeLabel, QString::fromUtf8("%1 mV  [%2]").arg(mv).arg(level), color);
        m_lcdSmoke->display(mv);
    }

    /* 光强: ADC越低越亮 */
    if (light >= 0 && light != m_lastLight) {
        m_lastLight = light;
        int mv = light * 1800 / 4096;
        QString lux = light > 2800 ? QString::fromUtf8("昏暗")
                    : light > 2400 ? QString::fromUtf8("正常")
                    : QString::fromUtf8("明亮");
        QString color = light > 2800 ? "#ffb74d" : light > 2400 ? "#81c784" : "#4fc3f7";
        pulseLabel(m_adcLightLabel, QString::fromUtf8("%1 mV [%2]").arg(mv).arg(lux), color);
        m_lcdLight->display(mv);
    }

    /* 酒精 MQ-3: 基线~1500, 超标>2500 */
    if (alcohol >= 0 && alcohol != m_lastAlcohol) {
        m_lastAlcohol = alcohol;
        int mv = alcohol * 1800 / 4096;
        QString level = alcohol < 1800 ? QString::fromUtf8("正常")
                     : alcohol < 2500 ? QString::fromUtf8("偏高")
                     : QString::fromUtf8("超标!");
        QString color = alcohol < 1800 ? "#81c784" : alcohol < 2500 ? "#ffb74d" : "#ff5252";
        pulseLabel(m_adcAlcoholLabel, QString::fromUtf8("%1 mV  [%2]").arg(mv).arg(level), color);
        m_lcdAlcohol->display(mv);
    }

    /* 更新首页设备状态 */
    QString ledText;
    int onCount = 0;
    for (int i = 0; i < 3; i++) if (m_ledState[i]) onCount++;
    ledText = (onCount == 0) ? QString::fromUtf8("全部关闭")
            : (onCount == 3) ? QString::fromUtf8("全部打开")
            : QString::fromUtf8("%1 盏亮").arg(onCount);
    m_ledStatusLabel->setText(ledText);
    m_fanStatusLabel->setText(m_fanState ? QString::fromUtf8("运行中") : QString::fromUtf8("关闭"));
    m_relayStatusLabel->setText(m_relayState ? QString::fromUtf8("吸合") : QString::fromUtf8("断开"));
}

/* ================================================================
 * 语音/AI 日志轮询
 * ================================================================ */

void MainWindow::pollVoiceLog()
{
    static QString lastResult, lastLlm;

    /* result.txt */
    QFile fr(RESULT_FILE);
    if (fr.open(QIODevice::ReadOnly)) {
        QString text = QString::fromUtf8(fr.readAll()).trimmed();
        fr.close();
        if (!text.isEmpty() && text != lastResult) {
            lastResult = text;
            m_logView->append(QString("<b style='color:#58a6ff'>[语音]</b> %1").arg(text));
            m_voiceLastLabel->setText(QString::fromUtf8("语音: %1").arg(text));
        }
    }

    /* llm_response.txt */
    QFile fl(LLM_RESPONSE_FILE);
    if (fl.open(QIODevice::ReadOnly)) {
        QString text = QString::fromUtf8(fl.readAll()).trimmed();
        fl.close();
        if (!text.isEmpty() && text != lastLlm) {
            lastLlm = text;
            m_logView->append(QString("<b style='color:#3fb950'>[AI]</b> %1").arg(text));
        }
    }
}

/* ================================================================
 * 设备控制槽函数
 * ================================================================ */

void MainWindow::led1Toggle()
{
    m_ledState[0] = !m_ledState[0];
    ledWrite(1, m_ledState[0]);
    m_led1Btn->setText(m_ledState[0] ? QString::fromUtf8("LED1 ● 亮")
                                     : QString::fromUtf8("LED1 ○ 灭"));
    m_logView->append(QString("<b style='color:#f0c040'>[设备]</b> LED1 %1")
                      .arg(m_ledState[0] ? "ON" : "OFF"));
}

void MainWindow::led2Toggle()
{
    m_ledState[1] = !m_ledState[1];
    ledWrite(2, m_ledState[1]);
    m_led2Btn->setText(m_ledState[1] ? QString::fromUtf8("LED2 ● 亮")
                                     : QString::fromUtf8("LED2 ○ 灭"));
}

void MainWindow::led3Toggle()
{
    m_ledState[2] = !m_ledState[2];
    ledWrite(3, m_ledState[2]);
    m_led3Btn->setText(m_ledState[2] ? QString::fromUtf8("LED3 ● 亮")
                                     : QString::fromUtf8("LED3 ○ 灭"));
}

void MainWindow::ledAllOn()
{
    for (int i = 0; i < 3; i++) { m_ledState[i] = 1; ledWrite(i+1, 1); }
    m_led1Btn->setText(QString::fromUtf8("LED1 ● 亮"));
    m_led2Btn->setText(QString::fromUtf8("LED2 ● 亮"));
    m_led3Btn->setText(QString::fromUtf8("LED3 ● 亮"));
    m_logView->append("<b style='color:#f0c040'>[设备]</b> LED 全部打开");
}

void MainWindow::ledAllOff()
{
    for (int i = 0; i < 3; i++) { m_ledState[i] = 0; ledWrite(i+1, 0); }
    m_led1Btn->setText(QString::fromUtf8("LED1 ○ 灭"));
    m_led2Btn->setText(QString::fromUtf8("LED2 ○ 灭"));
    m_led3Btn->setText(QString::fromUtf8("LED3 ○ 灭"));
    m_logView->append("<b style='color:#f0c040'>[设备]</b> LED 全部关闭");
}

void MainWindow::fanToggle()
{
    m_fanState = !m_fanState;
    motorIo(m_fanState ? MOTOR_ON : MOTOR_OFF);
    m_fanBtn->setText(m_fanState ? QString::fromUtf8("风扇: ● 运行中")
                                 : QString::fromUtf8("风扇: ○ 关闭"));
}

void MainWindow::relayToggle()
{
    /* GPIOC30 与风扇(D13)冲突, 当前 D16=OFF, 继电器不可用 */
    qDebug() << "[继电器] GPIOC30冲突, 操作已阻止";
}

void MainWindow::beepToggle()
{
    m_beepState = !m_beepState;
    buzzerWrite(m_beepState ? 2500 : 0, m_beepState ? 50 : 0);
    m_beepBtn->setText(m_beepState ? QString::fromUtf8("蜂鸣器: ● 响")
                                   : QString::fromUtf8("蜂鸣器: ○ 关"));
}

void MainWindow::servoChanged(int value)
{
    m_servoAngle = value;
    servoIo(value);
    m_servoValueLabel->setText(QString("%1°").arg(value));
    qDebug() << "[舵机] 角度:" << value;
}

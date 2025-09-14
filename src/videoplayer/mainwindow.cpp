#include "mainwindow.h"
#include "ui_mainwindow.h"

#include <QFileDialog>
#include <QDebug>

#include "videoplayer.h"


#define FLUSH_DATA "FLUSH"


MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
{
    ui->setupUi(this);

    avformat_network_init(); //支持打开网络文件

    if (SDL_Init(SDL_INIT_AUDIO)) {
        fprintf(stderr,"Could not initialize SDL - %s. \n", SDL_GetError());
        exit(1);
    }

    mPlayer = new videoplayer;
    connect(mPlayer,SIGNAL(sig_GetOneFrame(QImage)),this,SLOT(slotGetOneFrame(QImage)));
    connect(mPlayer,SIGNAL(sig_TotalTimeChanged(qint64)),this,SLOT(slotTotalTimeChanged(qint64)));
    connect(mPlayer,SIGNAL(sig_StateChanged(videoplayer::PlayerState)),this,SLOT(slotStateChanged(videoplayer::PlayerState)));


    mTimer = new QTimer; //定时器-获取当前视频时间
    connect(mTimer,SIGNAL(timeout()),this,SLOT(slotTimerTimeOut()));
    mTimer->setInterval(500);

    connect(ui->pushButton_open,SIGNAL(clicked()),this,SLOT(slotBtnClick()));
    connect(ui->pushButton_play,SIGNAL(clicked()),this,SLOT(slotBtnClick()));
    connect(ui->pushButton_pause,SIGNAL(clicked()),this,SLOT(slotBtnClick()));
    connect(ui->pushButton_stop,SIGNAL(clicked()),this,SLOT(slotBtnClick()));

    connect(ui->horizontalSlider,SIGNAL(sliderMoved(int)),this,SLOT(slotSliderMoved(int)));

}

MainWindow::~MainWindow()
{
    delete ui;
}


void MainWindow::paintEvent(QPaintEvent *event)
{
    // 创建一个 QPainter，用于在窗口上绘图
    QPainter painter(this);

    // 设置画刷颜色为黑色
    painter.setBrush(Qt::black);

    // 用黑色填满整个窗口（清屏）
    painter.drawRect(0, 0, this->width(), this->height());

    // 如果当前图像宽度 <= 0，说明没有图像，直接返回
    if (mImage.size().width() <= 0) return;

    // 将图像按比例缩放，保持宽高比，适应窗口大小
    QImage img = mImage.scaled(this->size(), Qt::KeepAspectRatio);

    // 计算图像显示位置，使其居中
    int x = this->width() - img.width();
    int y = this->height() - img.height();

    x /= 2;
    y /= 2;

    // 将图像绘制在窗口的指定位置（居中显示）
    painter.drawImage(QPoint(x, y), img);
}



void MainWindow::slotGetOneFrame(QImage img)
{
    mImage = img;
    update(); //调用update将执行 paintEvent函数
}


// 当总时长改变时触发的槽函数
void MainWindow::slotTotalTimeChanged(qint64 uSec)
{
    // 将微秒转换成秒
    qint64 Sec = uSec / 1000000;

    // 设置进度条的范围（0 到 总秒数）
    ui->horizontalSlider->setRange(0, Sec);

    // 计算分钟字符串（"00xx" 格式）
    QString mStr = QString("00%1").arg(Sec / 60);
    // 计算秒字符串（"00xx" 格式）
    QString sStr = QString("00%1").arg(Sec % 60);

    // 组合成 "mm:ss" 格式的总时长字符串
    QString str = QString("%1:%2").arg(mStr.right(2)).arg(sStr.right(2));
    // 显示到总时长标签上
    ui->label_totaltime->setText(str);
}

// 当进度条被用户拖动时触发的槽函数
void MainWindow::slotSliderMoved(int value)
{
    // 确认信号是来自进度条
    if (QObject::sender() == ui->horizontalSlider)
    {
        // 调用播放器的 seek 方法，跳转到对应的播放位置（秒转微秒）
        mPlayer->seek((qint64)value * 1000000);
    }
}

// 定时器超时触发的槽函数（用于实时更新播放进度和当前播放时间）
void MainWindow::slotTimerTimeOut()
{
    // 确认信号是来自定时器
    if (QObject::sender() == mTimer)
    {
        // 获取当前播放时间（单位：秒）
        qint64 Sec = mPlayer->getCurrentTime();

        // 更新进度条的位置
        ui->horizontalSlider->setValue(Sec);

        // 计算分钟字符串（"00xx" 格式）
        QString mStr = QString("00%1").arg(Sec / 60);
        // 计算秒字符串（"00xx" 格式）
        QString sStr = QString("00%1").arg(Sec % 60);

        // 组合成 "mm:ss" 格式的当前时间字符串
        QString str = QString("%1:%2").arg(mStr.right(2)).arg(sStr.right(2));
        // 显示到当前播放时间标签上
        ui->label_currenttime->setText(str);
    }
}


void MainWindow::slotBtnClick()
{
    if (QObject::sender() == ui->pushButton_play)
    {
        mPlayer->play();
    }
    else if (QObject::sender() == ui->pushButton_pause)
    {
        mPlayer->pause();
    }
    else if (QObject::sender() == ui->pushButton_stop)
    {
        mPlayer->stop(true);
    }
    else if (QObject::sender() == ui->pushButton_open)
    {
        QString s = QFileDialog::getOpenFileName(
                   this, "选择要播放的文件",
                    "/",//初始目录
                    "视频文件 (*.flv *.rmvb *.avi *.MP4);; 所有文件 (*.*);; ");
        if (!s.isEmpty())
        {
            qDebug()<<s;
            s.replace("/","\\");

            mPlayer->stop(true); //如果在播放则先停止

            mPlayer->setFileName(s);

            mTimer->start();

        }
    }
}

void MainWindow::slotStateChanged(videoplayer::PlayerState state)
{
    qDebug() << "Player state changed:" << state;
}

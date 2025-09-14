#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QPaintEvent>
#include<QImage>
#include <QPainter>
#include <QTimer>
#include"videoplayer.h"
QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

protected:
    void paintEvent(QPaintEvent *event);

private:
    Ui::MainWindow *ui;
    videoplayer *mPlayer;//播放线程
    QImage mImage;//记录当前播放的图像

    QTimer *mTimer; //定时器-获取当前视频时间

private slots:
    void slotGetOneFrame(QImage img);

    void slotTotalTimeChanged(qint64 uSec);

    void slotSliderMoved(int value);

    void slotTimerTimeOut();

    void slotBtnClick();

    // 新增的槽，参数要和信号的完全一致
    void slotStateChanged(videoplayer::PlayerState state);
};
#endif // MAINWINDOW_H

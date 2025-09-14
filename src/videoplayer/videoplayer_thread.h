#ifndef VIDEOPLAYER_THREAD_H
#define VIDEOPLAYER_THREAD_H

#include <QThread>
#include <QImage>

extern "C"
{
    #include "libavcodec/avcodec.h"
    #include "libavformat/avformat.h"
    #include <libavutil/time.h>
    #include "libavutil/pixfmt.h"
    #include "libswscale/swscale.h"
    #include "libswresample/swresample.h"

    #include <SDL.h>
}

#include "videoplayer/videoplayer_showvideowidget.h"

typedef struct PacketQueue {
    AVPacketList *first_pkt, *last_pkt;
    int nb_packets;
    int size;
    SDL_mutex *mutex;
    SDL_cond *cond;
} PacketQueue;

#define VIDEO_PICTURE_QUEUE_SIZE 1
#define AVCODEC_MAX_AUDIO_FRAME_SIZE 192000 // 1 second of 48khz 32bit audio

#define MAX_AUDIO_SIZE (25 * 16 * 1024)
#define MAX_VIDEO_SIZE (25 * 256 * 1024)

class VideoPlayer_Thread; //前置声明

typedef struct VideoState {
    AVFormatContext *ic;
    int videoStream, audioStream;
    AVFrame *audio_frame;
    PacketQueue audioq;
    AVStream *audio_st;


    //这两个参数用来标识放置解码出来的数据的缓冲区，数据在缓冲区里，如果audio_buf_index >= audio_buf_size
    //就说明缓冲为空，没有数据可供copy，这时候就要调用audio_decode_frame来解码数据
    unsigned int audio_buf_size;//缓冲区现在总的大小
    unsigned int audio_buf_index;//已经copy到的位置

    AVPacket audio_pkt;
    uint8_t *audio_pkt_data;
    int audio_pkt_size;
    uint8_t *audio_buf;
    DECLARE_ALIGNED(16,uint8_t,audio_buf2) [AVCODEC_MAX_AUDIO_FRAME_SIZE * 4];
    enum AVSampleFormat audio_src_fmt;//音频解码出来的原始格式（源格式）。
    enum AVSampleFormat audio_tgt_fmt;//播放时目标格式
    int audio_src_channels;
    int audio_tgt_channels;
    int64_t audio_src_channel_layout;
    int64_t audio_tgt_channel_layout;
    int audio_src_freq;//源音频采样率
    int audio_tgt_freq;//目标播放采样率
    struct SwrContext *swr_ctx; //用于解码后的音频格式转换
    int audio_hw_buf_size;//存 SDL 实际的音频缓冲区大小（字节数）决定了每次回调处理的音频数据量，影响延迟和流畅度。


    //解码一帧视频后，会更新 video_clock，表示“现在视频播放到了这里”。
    //下次播放时，播放器会根据 video_clock 判断是否需要延迟或者加快播放，让视频和音频保持一致。
    double video_clock;
    double audio_clock; //音频时钟

    AVStream *video_st;
    PacketQueue videoq;

    // 跳转相关的变量
    int             seek_req; //跳转标志
    int64_t         seek_pos; //跳转的位置 -- 微秒
    int             seek_flag_audio;//跳转标志 -- 用于音频线程中
    int             seek_flag_video;//跳转标志 -- 用于视频线程中
    double          seek_time; //跳转的时间(秒)  值和seek_pos是一样的


    //播放控制相关
    bool isPause;  //暂停标志
    bool quit;  //停止
    bool readFinished; //文件读取完毕
    bool readThreadFinished;
    bool videoThreadFinished;

    SDL_Thread *video_tid;  //视频线程id
    SDL_AudioDeviceID audioID;
    VideoPlayer_Thread *player; //记录下这个类的指针  主要用于在线程里面调用激发信号的函数
} VideoState;

class VideoPlayer_Thread : public QThread
{
    Q_OBJECT

public:

    enum PlayerState
    {
        Playing,
        Pause,
        Stop
    };

    explicit VideoPlayer_Thread();
    ~VideoPlayer_Thread();

    bool setFileName(QString path);

    bool play();
    bool pause();
    bool stop(bool isWait = false); //参数表示是否等待所有的线程执行完毕再返回

    void seek(int64_t pos); //单位是微秒

    int64_t getTotalTime(); //单位微秒
    double getCurrentTime(); //单位秒

    void disPlayVideo(QImage img);

    QWidget *getVideoWidget(){return mVideoWidget;}

signals:
    void sig_GetOneFrame(QImage); //每获取到一帧图像 就发送此信号

    void sig_StateChanged(VideoPlayer_Thread::PlayerState state);
    void sig_TotalTimeChanged(qint64 uSec); //获取到视频时长的时候激发此信号

protected:
    void run();

private:
    QString mFileName;

    VideoState mVideoState;

    PlayerState mPlayerState; //播放状态

    ///用自己的控件替代SDL 是因为SDL会导致QSS样式失效
    VideoPlayer_ShowVideoWidget *mVideoWidget; //显示视频用的控件

};

#endif // VIDEOPLAYER_THREAD_H

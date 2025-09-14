// videoplayer.h 包含了 VideoPlayer 类的声明以及相关的结构体定义
#include "videoplayer_thread.h"
// 引入 Windows API 头文件，用于特定于 Windows 的功能 (如 SetConsoleOutputCP)
#include<windows.h>
// 引入 Qt 的调试输出功能，方便在控制台打印信息
#include<QDebug>

// 使用 extern "C" 来告诉 C++ 编译器，以下头文件是 C 语言库，请使用 C 的方式来链接
extern "C"
{
#include "libavcodec/avcodec.h"     // FFmpeg 解码器库，负责音视频解码
#include "libavformat/avformat.h"   // FFmpeg 格式处理库，负责解复用（从mp4等容器中分离音视频流）
#include "libavutil/pixfmt.h"       // FFmpeg 像素格式定义
#include "libswscale/swscale.h"     // FFmpeg 图像转换库，负责视频尺寸缩放、YUV/RGB颜色空间转换
#include <SDL.h>                    // SDL 库，用于音频输出、多线程和时间控制
}



// 定义 SDL 音频缓冲区大小，SDL 会按照这个大小来请求音频数据
#define SDL_AUDIO_BUFFER_SIZE 1024
// 定义一个足够大的音频帧缓冲区，用于存放解码后的音频数据
#define AVCODEC_MAX_AUDIO_FRAME_SIZE 192000


#define FLUSH_DATA "FLUSH"



// 初始化数据包队列（PacketQueue）
void packet_queue_init(PacketQueue *q) {
    memset(q, 0, sizeof(PacketQueue));      // 将队列结构体内存清零
    q->mutex = SDL_CreateMutex();           // 创建互斥锁，用于保护队列在多线程环境下的安全访问
    q->cond = SDL_CreateCond();             // 创建条件变量，用于实现生产者-消费者模型的等待和通知
    q->size = 0;                            // 队列中所有数据包的总大小
    q->nb_packets = 0;                      // 队列中数据包的数量
    q->first_pkt = NULL;                    // 队头指针
    q->last_pkt = NULL;                     // 队尾指针
}

// 向队列中放入一个数据包（生产者）
int packet_queue_put(PacketQueue *q, AVPacket *pkt) {

    AVPacketList *pkt1;
    // 必须复制一个新的 AVPacket，因为传入的 pkt 在 av_read_frame 后会被覆盖
    if (av_dup_packet(pkt) < 0) {
        return -1;
    }
    // 创建一个链表节点
    pkt1 = (AVPacketList*)av_malloc(sizeof(AVPacketList));
    if (!pkt1)
        return -1;
    pkt1->pkt = *pkt;
    pkt1->next = NULL;

    SDL_LockMutex(q->mutex); // 加锁，保护队列

    // 将新节点添加到队列尾部
    if (!q->last_pkt)
        q->first_pkt = pkt1;
    else
        q->last_pkt->next = pkt1;
    q->last_pkt = pkt1;
    q->nb_packets++;
    q->size += pkt1->pkt.size;

    // 发送信号，唤醒一个可能因队列为空而正在等待的消费者线程 (packet_queue_get)
    SDL_CondSignal(q->cond);

    SDL_UnlockMutex(q->mutex); // 解锁
    return 0;
}

// 从队列中取出一个数据包（消费者）
static int packet_queue_get(PacketQueue *q, AVPacket *pkt, int block) {
    AVPacketList *pkt1;
    int ret;

    SDL_LockMutex(q->mutex); // 加锁

    for (;;) {
        pkt1 = q->first_pkt;
        if (pkt1) { // 队列不为空
            // 取出队头节点
            q->first_pkt = pkt1->next;
            if (!q->first_pkt)
                q->last_pkt = NULL;
            q->nb_packets--;
            q->size -= pkt1->pkt.size;
            *pkt = pkt1->pkt; // 将节点中的数据包内容复制给调用者
            av_free(pkt1);    // 释放节点本身
            ret = 1;
            break;
        } else if (!block) { // 如果是非阻塞模式，并且队列为空，则直接返回
            ret = 0;
            break;
        } else {
            // 如果是阻塞模式且队列为空，则在此等待
            // SDL_CondWait 会原子性地解锁互斥锁并进入等待状态。当被唤醒时，它会重新自动加锁。
            SDL_CondWait(q->cond, q->mutex);
        }
    }

    SDL_UnlockMutex(q->mutex); // 解锁
    return ret;
}

// 清空整个队列，通常在跳转(seek)操作后调用
static void packet_queue_flush(PacketQueue *q){
    AVPacketList *pkt, *pkt1;

    SDL_LockMutex(q->mutex); // 加锁
    // 遍历链表，释放每一个节点和节点中的 AVPacket 数据
    for(pkt = q->first_pkt; pkt != NULL; pkt = pkt1)
    {
        pkt1 = pkt->next;

        if(pkt1->pkt.data != (uint8_t *)"FLUSH")
        {

        }
        av_free_packet(&pkt->pkt); // 释放 AVPacket 内部的数据缓冲区
        av_freep(&pkt);          // 释放 AVPacketList 节点结构体
    }
    // 重置队列状态
    q->last_pkt = NULL;
    q->first_pkt = NULL;
    q->nb_packets = 0;
    q->size = 0;
    SDL_UnlockMutex(q->mutex); // 解锁
}




VideoPlayer_Thread::VideoPlayer_Thread()
{

    mVideoWidget = new VideoPlayer_ShowVideoWidget;
    connect(this,SIGNAL(sig_GetOneFrame(QImage)),mVideoWidget,SLOT(slotGetOneFrame(QImage)));

    mPlayerState = Stop;
}

VideoPlayer_Thread::~VideoPlayer_Thread()
{

}








// 用于存放解码后音频数据的全局帧
AVFrame *audioFrame = av_frame_alloc();
// 全局音频包队列指针
PacketQueue *audioq;


/**
 * @brief 从音频包队列中取数据，解码成PCM数据，并处理重采样
 * @param is VideoState 结构体，包含播放器的所有状态信息
 * @param pts_ptr 用于返回解码后音频帧的时间戳 (PTS)
 * @return 返回解码后并重采样的数据大小。如果失败或没有数据，返回负值。
 */
static int audio_decode_frame(VideoState *is, double *pts_ptr)
{
    int len1, len2, decoded_data_size;
    AVPacket *pkt = &is->audio_pkt; // 指向当前正在处理的音频包
    int got_frame = 0;              // 标志是否成功解码出一帧
    int64_t dec_channel_layout;
    int wanted_nb_samples, resampled_data_size, n;

    double pts;
    for (;;) {
        // --- 1. 循环解码一个 AVPacket ---
        // 一个 AVPacket 可能包含多个音频帧，所以用 while 循环处理
        while (is->audio_pkt_size > 0) {
            if (is->isPause == true) { // 如果暂停，则等待
                SDL_Delay(10);
                continue;
            }

            // 确保 is->audio_frame 已分配
            if (!is->audio_frame) {
                if (!(is->audio_frame = av_frame_alloc())) return AVERROR(ENOMEM);
            } else {
                av_frame_unref(is->audio_frame); // 复用前清空
            }

            // 调用 FFmpeg 解码函数
            len1 = avcodec_decode_audio4(is->audio_st->codec, is->audio_frame, &got_frame, pkt);
            if (len1 < 0) { // 解码出错，放弃这个包
                is->audio_pkt_size = 0;
                break;
            }
            // 更新包数据指针和剩余大小
            is->audio_pkt_data += len1;
            is->audio_pkt_size -= len1;

            if (!got_frame) continue; // 如果没解出完整一帧，继续

            // --- 2. 音频重采样 (Resampling) ---
            // 检查解码后的音频格式（采样率、声道、样本格式）是否与SDL打开的设备格式一致
            // 如果不一致，就需要使用 swr_convert 进行转换

            /* 计算解码出来的桢需要的缓冲大小 */
            decoded_data_size = av_samples_get_buffer_size(NULL,
                                                           is->audio_frame->channels, is->audio_frame->nb_samples,
                                                           (AVSampleFormat)is->audio_frame->format, 1);

            //确定声道局部,如果 audio_frame 里自带的声道布局合法，就用它；
            //否则按声道数（2声道=立体声，6声道=5.1环绕）来得到一个默认布局
            dec_channel_layout =
                    (is->audio_frame->channel_layout
                     && is->audio_frame->channels
                     == av_get_channel_layout_nb_channels(
                         is->audio_frame->channel_layout)) ?
                        is->audio_frame->channel_layout :
                        av_get_default_channel_layout(
                            is->audio_frame->channels);

            wanted_nb_samples = is->audio_frame->nb_samples;

            //如果下面这些条件有一个成立，就要重建 swr_ctx
            if (is->audio_frame->format != is->audio_src_fmt
                    || dec_channel_layout != is->audio_src_channel_layout
                    || is->audio_frame->sample_rate != is->audio_src_freq
                    || (wanted_nb_samples != is->audio_frame->nb_samples
                        && !is->swr_ctx)) {
                //                创建 / 初始化重采样器
                if (is->swr_ctx)
                    swr_free(&is->swr_ctx);

                is->swr_ctx = swr_alloc_set_opts(NULL,
                                                 is->audio_tgt_channel_layout, (AVSampleFormat)is->audio_tgt_fmt,
                                                 is->audio_tgt_freq, dec_channel_layout,
                                                 (AVSampleFormat)is->audio_frame->format, is->audio_frame->sample_rate,
                                                 0, NULL);
                if (!is->swr_ctx || swr_init(is->swr_ctx) < 0) {
                    //fprintf(stderr,"swr_init() failed\n");
                    break;
                }
                is->audio_src_channel_layout = dec_channel_layout;
                is->audio_src_channels = is->audio_st->codec->channels;
                is->audio_src_freq = is->audio_st->codec->sample_rate;
                is->audio_src_fmt = is->audio_st->codec->sample_fmt;
            }

            /* 这里我们可以对采样数进行调整，增加或者减少，一般可以用来做声画同步 */
            if (is->swr_ctx) {
                //in指向解码出来的音频数据
                const uint8_t **in =
                        (const uint8_t **) is->audio_frame->extended_data;
                //out用于接收
                uint8_t *out[] = { is->audio_buf2 };
                //如果采样数要调整，就设定补偿
                if (wanted_nb_samples != is->audio_frame->nb_samples) {
                    //swr_set_compensation 会让 libswresample 在转换过程中插入或丢弃一些采样点。
                    //想要 1024 个采样，实际只有 1000 个，就补 24 个；
                    //想要 1000 个，结果有 1024 个，就删掉 24 个。
                    if (swr_set_compensation(is->swr_ctx,
                                             (wanted_nb_samples - is->audio_frame->nb_samples)
                                             * is->audio_tgt_freq
                                             / is->audio_frame->sample_rate,
                                             wanted_nb_samples * is->audio_tgt_freq
                                             / is->audio_frame->sample_rate) < 0) {
                        break;
                    }
                }

                //做重采样（采样率 / 声道 / 格式转换）
                len2 = swr_convert(is->swr_ctx, out,
                                   sizeof(is->audio_buf2) / is->audio_tgt_channels
                                   / av_get_bytes_per_sample(is->audio_tgt_fmt),
                                   in, is->audio_frame->nb_samples);
                if (len2 < 0) {
                    //fprintf(stderr,"swr_convert() failed\n");
                    break;
                }
                //.检查缓冲区够不够大
                if (len2 == sizeof(is->audio_buf2) / is->audio_tgt_channels
                        / av_get_bytes_per_sample(is->audio_tgt_fmt)) {
                    //fprintf(stderr,"warning: audio buffer is probably too small\n");
                    swr_init(is->swr_ctx);
                }

                is->audio_buf = is->audio_buf2;// 播放用转换后的数据
                // 转换成字节数
                resampled_data_size = len2 * is->audio_tgt_channels
                        * av_get_bytes_per_sample(is->audio_tgt_fmt);
            }
            //            如果没用 swr_ctx（不需要重采样）
            else {
                // 直接用原来的大小
                resampled_data_size = decoded_data_size;
                // 直接播放解码出来的数据
                is->audio_buf = is->audio_frame->data[0];
            }

            pts = is->audio_clock;
            *pts_ptr = pts;
            // 每个采样点的字节数（假设16位：2字节 * 声道数）
            n = 2 * is->audio_st->codec->channels;
            //时钟增加的秒数 = 播放的字节数 / (每秒字节数)
            is->audio_clock += (double) resampled_data_size
                    / (double) (n * is->audio_st->codec->sample_rate);


            if (is->seek_flag_audio)
            {
                //发生了跳转 则跳过关键帧到目的时间的这几帧
                if (is->audio_clock < is->seek_time)
                {
                    break;
                }
                else
                {
                    is->seek_flag_audio = 0;
                }
            }

            //返回播放数据大小
            return resampled_data_size;
        }

        if (is->isPause == true) //判断暂停
        {
            SDL_Delay(10);
            continue;
        }

        if (pkt->data)
            av_free_packet(pkt);
        memset(pkt, 0, sizeof(*pkt));

        if (is->quit)
            return -1;
        //从队列取下一份音频数据
        if (packet_queue_get(&is->audioq, pkt, 0) <= 0)
        {
            return -1;
        }

        //收到这个数据 说明刚刚执行过跳转 现在需要把解码器的数据 清除一下
        if(strcmp((char*)pkt->data,FLUSH_DATA) == 0)
        {
            avcodec_flush_buffers(is->audio_st->codec);
            av_free_packet(pkt);
            continue;
        }

        is->audio_pkt_data = pkt->data;
        is->audio_pkt_size = pkt->size;

        //如果有 PTS，则更新 audio_clock
        if (pkt->pts != AV_NOPTS_VALUE) {
            is->audio_clock = av_q2d(is->audio_st->time_base) * pkt->pts;
        }
    }

    return 0;
}


/**
 * @brief SDL 音频回调函数。
 * @param userdata  用户传入的指针 (这里是 VideoState*)
 * @param stream    SDL 需要填充音频数据的缓冲区
 * @param len       SDL 需要的数据长度（字节）
 *
 * 这个函数由 SDL 在独立的音频线程中定时调用。
 * 我们的任务是把解码好的 PCM 数据填充到 stream 中。
 */
static void audio_callback(void *userdata, Uint8 *stream, int len) {
    VideoState *is = (VideoState *) userdata;
    int len1, audio_data_size;
    double pts;

    // 循环直到填满 SDL 请求的长度 (len)
    while (len > 0) {
        // 如果我们自己缓冲区的数据已经全部拷贝给 SDL (audio_buf_index >= audio_buf_size)，
        // 就需要调用 audio_decode_frame() 解码新的数据。
        if (is->audio_buf_index >= is->audio_buf_size) {
            audio_data_size = audio_decode_frame(is, &pts);
            if (audio_data_size < 0) { // 解码失败或文件结束
                // 生成静音数据来填充，避免爆音
                is->audio_buf_size = 1024;
                if(is->audio_buf == NULL){
                    return;
                }
                memset(is->audio_buf, 0, is->audio_buf_size);
            } else {
                is->audio_buf_size = audio_data_size;
            }
            is->audio_buf_index = 0; // 重置缓冲区索引
        }

        // 计算本次可以拷贝多少数据
        len1 = is->audio_buf_size - is->audio_buf_index;
        if (len1 > len) len1 = len;

        if (is->audio_buf == NULL) return;
        // 从我们的缓冲区 (is->audio_buf) 拷贝数据到 SDL 的缓冲区 (stream)
        memcpy(stream, (uint8_t *)is->audio_buf + is->audio_buf_index, len1);

        // 更新计数器
        len -= len1;
        stream += len1;
        is->audio_buf_index += len1;
    }
}


/**
 * @brief 视频同步函数，用于计算并校正视频帧的显示时间戳
 * @param is        VideoState 状态
 * @param src_frame 当前解码的视频帧
 * @param pts       从包中获取的原始 pts (秒)
 * @return 返回这一帧应该的显示时间戳（秒）
 */
static double synchronize_video(VideoState *is, AVFrame *src_frame, double pts) {
    double frame_delay;

    // 如果解码出的帧没有 pts (例如某些B帧)，就以上一帧的 video_clock 为基础来估算
    if (pts != 0) {
        is->video_clock = pts; // 更新视频时钟为当前帧的 pts
    } else {
        pts = is->video_clock; // 把pts保存下来给没有pts的帧使用
    }

    // 计算一帧的理论持续时间，即 1/帧率
    frame_delay = av_q2d(is->video_st->codec->time_base);
    // 考虑 `repeat_pict` 字段，它表示此帧需要额外显示的时间，用于处理变帧率视频
    frame_delay += src_frame->repeat_pict * (frame_delay * 0.5);
    // 更新视频时钟，为下一帧做准备
    is->video_clock += frame_delay;
    return pts; // 返回当前帧的校正后 pts
}


/**
 * @brief 打开音频流，配置并启动 SDL 音频设备
 * @param is           VideoState 状态
 * @param stream_index 音频流在文件中的索引
 * @return 成功返回 0，失败返回 -1
 */
int audio_stream_component_open(VideoState *is, int stream_index)
{
    AVFormatContext *ic = is->ic;
    AVCodecContext *codecCtx;
    AVCodec *codec;
    SDL_AudioSpec wanted_spec, spec;
    int64_t wanted_channel_layout = 0;
    int wanted_nb_channels;
    /*  SDL支持的声道数为 1, 2, 4, 6 */
    /*  后面我们会使用这个数组来纠正不支持的声道数目 */
    const int next_nb_channels[] = { 0, 0, 1, 6, 2, 6, 4, 6 };

    if (stream_index < 0 || stream_index >= ic->nb_streams) {
        return -1;
    }

    codecCtx = ic->streams[stream_index]->codec;
    wanted_nb_channels = codecCtx->channels;
    if (!wanted_channel_layout
            || wanted_nb_channels
            != av_get_channel_layout_nb_channels(
                wanted_channel_layout)) {
        wanted_channel_layout = av_get_default_channel_layout(
                    wanted_nb_channels);
        wanted_channel_layout &= ~AV_CH_LAYOUT_STEREO_DOWNMIX;
    }

    wanted_spec.channels = av_get_channel_layout_nb_channels(
                wanted_channel_layout);
    wanted_spec.freq = codecCtx->sample_rate;
    if (wanted_spec.freq <= 0 || wanted_spec.channels <= 0) {
        //fprintf(stderr,"Invalid sample rate or channel count!\n");
        return -1;
    }
    wanted_spec.format = AUDIO_S16SYS; // 具体含义请查看“SDL宏定义”部分
    wanted_spec.silence = 0;            // 0指示静音
    wanted_spec.samples = SDL_AUDIO_BUFFER_SIZE;  // 自定义SDL缓冲区大小
    wanted_spec.callback = audio_callback;        // 音频解码的关键回调函数
    wanted_spec.userdata = is;                    // 传给上面回调函数的外带数据

    /*  打开音频设备，这里使用一个while来循环尝试打开不同的声道数(由上面 */
    /*  next_nb_channels数组指定）直到成功打开，或者全部失败 */
    //    while (SDL_OpenAudio(&wanted_spec, &spec) < 0) {
    do {

        //就是“用第一个播放设备，按我给的 wanted_spec 参数试着开音频，
        //如果硬件不支持，返回一个实际可用的通道数，0就是没有可以用的。”
        //在这个方法里面就是开始进行音频播放的线程，spec里面又有个audio_callback,
        //会进行音频帧的解析
        is->audioID = SDL_OpenAudioDevice(SDL_GetAudioDeviceName(0,0),0,&wanted_spec, &spec,0);

        //        qDebug()<<"audioID"<<audioID;

        //        if (audioID >= 1) break;

        fprintf(stderr,"SDL_OpenAudioDevice (%d channels): %s\n",wanted_spec.channels, SDL_GetError());
        qDebug()<<QString("SDL_OpenAudioDevice (%1 channels): %2").arg(wanted_spec.channels).arg(SDL_GetError());
        wanted_spec.channels = next_nb_channels[FFMIN(7, wanted_spec.channels)];
        if (!wanted_spec.channels) {
            fprintf(stderr,"No more channel combinations to tyu, audio open failed\n");
            //            return -1;
            break;
        }
        wanted_channel_layout = av_get_default_channel_layout(
                    wanted_spec.channels);
    }while(is->audioID == 0);

    /* 检查实际使用的配置（保存在spec,SDL_OpenAudioDevice()填充） */
    //    spec.format 是 SDL 打开设备后实际用的采样格式。
    //    这里强制要求必须是 AUDIO_S16SYS（系统字节序的16位有符号整数采样）。
    //    如果不一样，说明设备不支持我们指定的采样格式，函数返回失败。
    //    AUDIO_S16SYS 是最常见、最标准的 PCM 格式，几乎所有硬件都支持
    if (spec.format != AUDIO_S16SYS) {
        fprintf(stderr,"SDL advised audio format %d is not supported!\n",spec.format);
        return -1;
    }

    //如果硬件降级了，那就重新获得布局
    if (spec.channels != wanted_spec.channels) {
        wanted_channel_layout = av_get_default_channel_layout(spec.channels);
        if (!wanted_channel_layout) {
            fprintf(stderr,"SDL advised channel count %d is not supported!\n",spec.channels);
            return -1;
        }
    }

    is->audio_hw_buf_size = spec.size;

    /* 把设置好的参数保存到大结构中 */
    is->audio_src_fmt = is->audio_tgt_fmt = AV_SAMPLE_FMT_S16;
    is->audio_src_freq = is->audio_tgt_freq = spec.freq;
    is->audio_src_channel_layout = is->audio_tgt_channel_layout =
            wanted_channel_layout;
    is->audio_src_channels = is->audio_tgt_channels = spec.channels;

    codec = avcodec_find_decoder(codecCtx->codec_id);
    if (!codec || (avcodec_open2(codecCtx, codec, NULL) < 0)) {
        fprintf(stderr,"Unsupported codec!\n");
        return -1;
    }
    /*

        FFmpeg 允许你标记某些流为“丢弃”，比如不播放的音轨、字幕等，可以节省解码资源。
        这里调用时，显式把这个音频流设置为“正常解码”，
        避免之前可能有丢弃标记（AVDISCARD_ALL）导致音频没解码出来。
    */
    ic->streams[stream_index]->discard = AVDISCARD_DEFAULT;

    //如果是音频流，就初始化一系列东西，开始播放，准备解码吧
    switch (codecCtx->codec_type) {
    case AVMEDIA_TYPE_AUDIO:
        //        is->audioStream = stream_index;
        is->audio_st = ic->streams[stream_index];
        //        清空音频缓冲区索引，准备从头开始读音频数据
        is->audio_buf_size = 0;
        is->audio_buf_index = 0;
        //        初始化音频数据包结构体
        memset(&is->audio_pkt, 0, sizeof(is->audio_pkt));
        //        初始化音频数据包队列，为解码线程准备缓冲区
        packet_queue_init(&is->audioq);
        //        SDL_PauseAudio(0); // 开始播放静音
        SDL_PauseAudioDevice(is->audioID,0);
        break;
    default:
        break;
    }

    return 0;
}

int video_thread(void *arg)
{
    VideoState *is = (VideoState *) arg;
    AVPacket pkt1, *packet = &pkt1;

    int ret, got_picture, numBytes;

    double video_pts = 0; //当前视频的pts
    double audio_pts = 0; //音频pts


    ///解码视频相关
    AVFrame *pFrame, *pFrameRGB;
    uint8_t *out_buffer_rgb; //解码后的rgb数据
    struct SwsContext *img_convert_ctx;  //用于解码后的视频格式转换

    AVCodecContext *pCodecCtx = is->video_st->codec; //视频解码器
//
    pFrame = av_frame_alloc();
    pFrameRGB = av_frame_alloc();

    //为了解码后的YUV数据转换成RGB32，提前设置好
    img_convert_ctx = sws_getContext(pCodecCtx->width, pCodecCtx->height,
                                     pCodecCtx->pix_fmt, pCodecCtx->width, pCodecCtx->height,
                                     AV_PIX_FMT_RGB32, SWS_BICUBIC, NULL, NULL, NULL);

    numBytes = avpicture_get_size(AV_PIX_FMT_RGB32, pCodecCtx->width,pCodecCtx->height);

    out_buffer_rgb = (uint8_t *) av_malloc(numBytes * sizeof(uint8_t));
    //    pFrameRGB 里“数据指针”指向了 out_buffer_rgb 这块实际用来存放图像像素数据的内存。
    //AVFrame 是结构体，包含了很多成员，里面有几组指针（data[] 和 linesize[]）用来指向图像的每一行数据。
    //    avpicture_fill 这个函数帮你根据格式和分辨率计算好这些指针和步长，
    //    指向 out_buffer_rgb，方便你后续直接往 pFrameRGB->data 写入图像数据。
    avpicture_fill((AVPicture *) pFrameRGB, out_buffer_rgb, AV_PIX_FMT_RGB32,
                   pCodecCtx->width, pCodecCtx->height);

    while(1)
    {
        if (is->quit)
        {
            break;
        }

        if (is->isPause == true) //判断暂停
        {
            SDL_Delay(10);
            continue;
        }

        if (packet_queue_get(&is->videoq, packet, 0) <= 0)
        {
            if (is->readFinished)
            {//队列里面没有数据了且读取完毕了
                break;
            }
            else
            {
                SDL_Delay(1); //队列只是暂时没有数据而已
                continue;
            }
        }

        //收到这个数据 说明刚刚执行过跳转 现在需要把解码器的数据 清除一下
        if(strcmp((char*)packet->data,FLUSH_DATA) == 0)
        {
            avcodec_flush_buffers(is->video_st->codec);
            av_free_packet(packet);
            continue;
        }

        //pFrame：输出参数，解码后的视频帧数据写到这里（AVFrame 结构体）。
        //&got_picture：指针，函数解码成功后会写入1，表示拿到了完整一帧图像；否则为0。
        //packet：输入参数，待解码的压缩数据包（AVPacket）。
        ret = avcodec_decode_video2(pCodecCtx, pFrame, &got_picture,packet);

        if (ret < 0) {
            qDebug()<<"decode error.\n";
            av_free_packet(packet);
            continue;
        }

        if (packet->dts == AV_NOPTS_VALUE && pFrame->opaque && *(uint64_t*) pFrame->opaque != AV_NOPTS_VALUE)
        {
            video_pts = *(uint64_t *) pFrame->opaque;// 用帧的 opaque 字段里的时间戳（如果包的dts无效）
        }
        else if (packet->dts != AV_NOPTS_VALUE)
        {
            video_pts = packet->dts;// 用包的dts（解码时间戳）
        }
        else
        {
            video_pts = 0;
        }

        video_pts *= av_q2d(is->video_st->time_base);// 将时间戳转为秒（单位换算）
        video_pts = synchronize_video(is, pFrame, video_pts);// 视频同步处理，调整时间戳

        if (is->seek_flag_video)
        {
            //发生了跳转 则跳过关键帧到目的时间的这几帧
            if (video_pts < is->seek_time)
            {
                av_free_packet(packet);
                continue;
            }
            else
            {
                is->seek_flag_video = 0;
            }
        }

        while(1)
        {
            if (is->quit)
            {
                break;
            }

            audio_pts = is->audio_clock;

            //主要是 跳转的时候 我们把video_clock设置成0了
            //因此这里需要更新video_pts
            //否则当从后面跳转到前面的时候 会卡在这里
            video_pts = is->video_clock;


            if (video_pts <= audio_pts) break;

            int delayTime = (video_pts - audio_pts) * 1000;

            delayTime = delayTime > 5 ? 5:delayTime;

            SDL_Delay(delayTime);
        }

        if (got_picture) {
            sws_scale(img_convert_ctx,
                      (uint8_t const * const *) pFrame->data,
                      pFrame->linesize, 0, pCodecCtx->height, pFrameRGB->data,
                      pFrameRGB->linesize);

            //把这个RGB数据 用QImage加载
            QImage tmpImg((uchar *)out_buffer_rgb,pCodecCtx->width,pCodecCtx->height,QImage::Format_RGB32);
            QImage image = tmpImg.copy(); //把图像复制一份 传递给界面显示
            is->player->disPlayVideo(image); //调用激发信号的函数
        }
        av_free_packet(packet);
    }

    av_free(pFrame);
    av_free(pFrameRGB);
    av_free(out_buffer_rgb);

    if (!is->quit)
    {
        is->quit = true;
    }

    is->videoThreadFinished = true;

    return 0;
}


// 设置要播放的文件路径，并启动播放线程
bool VideoPlayer_Thread::setFileName(QString path)
{
    // 如果播放器当前不是“停止”状态（例如正在播放或暂停），则不允许设置新文件
    if (mPlayerState != Stop)
    {
        return false;
    }

    // 保存文件路径
    mFileName = path;
    qDebug() << "准备启动线程...";
    // 启动线程，开始执行 run() 函数中的解码流程
    this->start();
    qDebug() << "线程已启动，当前状态: " << this->isRunning();

    // 更新播放器状态为“播放中”
    mPlayerState = Playing;
    emit sig_StateChanged(Playing);
    return true;

}

// 公共接口：从暂停状态恢复播放
bool VideoPlayer_Thread::play()
{
    // 将内部的暂停标志设为 false，让解码循环继续进行
    mVideoState.isPause = false;

    // 如果当前状态不是“暂停”，说明已经在播放或已停止，此时调用 play() 是无效的
    if (mPlayerState != Pause)
    {
        return false;
    }

    // 更新播放器状态为“播放中”
    mPlayerState = Playing;
    // 发出状态改变信号，通知 UI 更新按钮状态等
    emit sig_StateChanged(Playing);
    return true;
}

// 公共接口：暂停播放
bool VideoPlayer_Thread::pause()
{
    // 将内部的暂停标志设为 true，让解码循环等待
    mVideoState.isPause = true;

    // 如果当前状态不是“播放中”，说明已经暂停或已停止，此时调用 pause() 是无效的
    if (mPlayerState != Playing)
    {
        return false;
    }

    // 更新播放器状态为“暂停”
    mPlayerState = Pause;
    // 发出状态改变信号，通知 UI
    emit sig_StateChanged(Pause);
    return true;
}

// 公共接口：停止播放
bool VideoPlayer_Thread::stop(bool isWait)
{
    // 如果播放器已经是“停止”状态，则无需操作
    if (mPlayerState == Stop)
    {
        return false;
    }

    // 设置退出标志，通知所有内部循环（如 run() 中的读帧循环）准备退出
    mVideoState.quit = 1;

    // 如果 isWait 为 true，则阻塞等待，直到所有子线程都确认执行完毕
    if (isWait)
    {
        while(!mVideoState.readThreadFinished || !mVideoState.videoThreadFinished)
        {
            SDL_Delay(10); // 短暂等待，避免 CPU 占用过高
        }
    }

    // 关闭 SDL 音频播放设备
    if (mVideoState.audioID != 0)
    {
        SDL_LockAudio(); // 锁定音频设备，防止在关闭时与回调函数冲突
        SDL_PauseAudioDevice(mVideoState.audioID, 1); // 暂停音频设备
        SDL_UnlockAudio(); // 解锁

        mVideoState.audioID = 0; // 重置音频设备 ID
    }

    // 更新播放器状态为“停止”
    mPlayerState = Stop;
    // 发出状态改变信号
    emit sig_StateChanged(Stop);

    return true;
}

// 公共接口：跳转到指定时间位置
void VideoPlayer_Thread::seek(int64_t pos)
{
    // 如果当前没有正在处理的跳转请求，才设置新的请求
    if(!mVideoState.seek_req)
    {
        mVideoState.seek_pos = pos; // 设置目标位置（单位通常是微秒）
        mVideoState.seek_req = 1;   // 设置跳转请求标志。run() 函数中的主循环会检测到这个标志并执行跳转操作。
    }
}

// 获取当前播放时间
double VideoPlayer_Thread::getCurrentTime()
{
    // 返回音频时钟。通常以音频的播放时间作为基准，因为它比视频播放更连续、更稳定。
    return mVideoState.audio_clock;
}

// 获取视频总时长
int64_t VideoPlayer_Thread::getTotalTime()
{
    return mVideoState.ic->duration;
}

// 在子线程中调用此函数，以信号的方式将解码后的图像发送到主线程
void VideoPlayer_Thread::disPlayVideo(QImage img)
{
    // emit 是 Qt 的关键字，用于发出一个信号。
    // sig_GetOneFrame 是在 videoplayer.h 中定义的信号。
    // UI 界面可以连接(connect)这个信号，当信号发出时，UI 线程的槽函数会被调用来更新界面上的图像。
    emit sig_GetOneFrame(img);
}



// QThread 的核心函数，在子线程中执行
void VideoPlayer_Thread::run()
{
    char file_path[1280] = {0};

    strcpy(file_path,mFileName.toUtf8().data());

    memset(&mVideoState,0,sizeof(VideoState)); //为了安全起见  先将结构体的数据初始化成0了

    VideoState *is = &mVideoState;

    AVFormatContext *pFormatCtx;
    AVCodecContext *pCodecCtx;
    AVCodec *pCodec;

    AVCodecContext *aCodecCtx;
    AVCodec *aCodec;

    int audioStream ,videoStream, i;


    //Allocate an AVFormatContext.
    pFormatCtx = avformat_alloc_context();

    if (avformat_open_input(&pFormatCtx, file_path, NULL, NULL) != 0) {
        printf("can't open the file. \n");
        return;
    }

    if (avformat_find_stream_info(pFormatCtx, NULL) < 0) {
        printf("Could't find stream infomation.\n");
        return;
    }

    videoStream = -1;
    audioStream = -1;

    ///循环查找视频中包含的流信息，
    for (i = 0; i < pFormatCtx->nb_streams; i++) {
        if (pFormatCtx->streams[i]->codec->codec_type == AVMEDIA_TYPE_VIDEO)
        {
            videoStream = i;
        }
        if (pFormatCtx->streams[i]->codec->codec_type == AVMEDIA_TYPE_AUDIO  && audioStream < 0)
        {
            audioStream = i;
        }
    }

    ///如果videoStream为-1 说明没有找到视频流
    if (videoStream == -1) {
        printf("Didn't find a video stream.\n");
        return;
    }

    if (audioStream == -1) {
        printf("Didn't find a audio stream.\n");
        return;
    }

    is->ic = pFormatCtx;
    is->videoStream = videoStream;
    is->audioStream = audioStream;

    emit sig_TotalTimeChanged(getTotalTime());

    if (audioStream >= 0) {
        /* 所有设置SDL音频流信息的步骤都在这个函数里完成 */
        audio_stream_component_open(&mVideoState, audioStream);
    }

    ///查找音频解码器
    aCodecCtx = pFormatCtx->streams[audioStream]->codec;
    aCodec = avcodec_find_decoder(aCodecCtx->codec_id);

    if (aCodec == NULL) {
        printf("ACodec not found.\n");
        return;
    }

    ///打开音频解码器
    if (avcodec_open2(aCodecCtx, aCodec, NULL) < 0) {
        printf("Could not open audio codec.\n");
        return;
    }

    is->audio_st = pFormatCtx->streams[audioStream];

    ///查找视频解码器
    pCodecCtx = pFormatCtx->streams[videoStream]->codec;
    pCodec = avcodec_find_decoder(pCodecCtx->codec_id);

    if (pCodec == NULL) {
        printf("PCodec not found.\n");
        return;
    }

    ///打开视频解码器
    if (avcodec_open2(pCodecCtx, pCodec, NULL) < 0) {
        printf("Could not open video codec.\n");
        return;
    }

    is->video_st = pFormatCtx->streams[videoStream];
    packet_queue_init(&is->videoq);

    //创建一个线程专门用来解码视频
    //video_thread：线程入口函数，线程启动后执行这个函数里的代码。
    //"video_thread"：线程名字，方便调试。
    //&mVideoState：传递给线程函数的参数，通常是整个视频播放状态结构体指针。
    is->video_tid = SDL_CreateThread(video_thread, "video_thread", &mVideoState);

    is->player = this;

    //    int y_size = pCodecCtx->width * pCodecCtx->height;

    AVPacket *packet = (AVPacket *) malloc(sizeof(AVPacket)); //分配一个packet 用来存放读取的视频
    //    av_new_packet(packet, y_size); //av_read_frame 会给它分配空间 因此这里不需要了

    av_dump_format(pFormatCtx, 0, file_path, 0); //输出视频信息

    while (1)
    {



        if (is->quit) { //停止播放了
            break;
        }

        //        开始进行跳转播放的逻辑
        if (is->seek_req)
        {
            int stream_index = -1;
            int64_t seek_target = is->seek_pos;

            //跳转时只给av_seek_frame一个流索引，FFmpeg 会基于这个流进行关键帧定位，保证跳转点准确且效率高。
            if (is->videoStream >= 0)
                stream_index = is->videoStream;
            else if (is->audioStream >= 0)
                stream_index = is->audioStream;

            AVRational aVRational = {1, AV_TIME_BASE};
            if (stream_index >= 0) {
                //把 seek_target 这个时间值从一个时间基（单位）转换到另一个时间基。
                //pFormatCtx->streams[stream_index]->time_base,目标时间基
                seek_target = av_rescale_q(seek_target, aVRational,
                                           pFormatCtx->streams[stream_index]->time_base);
            }
            //调用av_seek_frame进行跳转定位。跳转后位置信息保存在 AVFormatContext 里面,记录当前读取位置。
            //之后从这个位置开始调用 av_read_frame
            //stream_index指定基于哪个流（视频或音频）的时间基来做跳转定位。
            //跳转的目标时间，单位是 stream_index 流的时间基。
            //AVSEEK_FLAG_BACKWARD,跳转标志，表示跳转到目标时间之前的关键帧。保证解码从关键帧开始，不会出错。
            if (av_seek_frame(is->ic, stream_index, seek_target, AVSEEK_FLAG_BACKWARD) < 0) {
                fprintf(stderr, "%s: error while seeking\n",is->ic->filename);
            }
            //跳转成功后：
            else {
                //给音频队列和视频队列分别加入特殊的“清空包”（包内容是FLUSH_DATA），
                //告诉解码器之前缓存的数据丢弃。
                if (is->audioStream >= 0) {
                    AVPacket *packet = (AVPacket *) malloc(sizeof(AVPacket)); //分配一个packet
                    av_new_packet(packet, 10);
                    strcpy((char*)packet->data,FLUSH_DATA);
                    packet_queue_flush(&is->audioq); //清除队列
                    packet_queue_put(&is->audioq, packet); //往队列中存入用来清除的包
                }
                if (is->videoStream >= 0) {
                    AVPacket *packet = (AVPacket *) malloc(sizeof(AVPacket)); //分配一个packet
                    av_new_packet(packet, 10);
                    strcpy((char*)packet->data,FLUSH_DATA);
                    packet_queue_flush(&is->videoq); //清除队列
                    packet_queue_put(&is->videoq, packet); //往队列中存入用来清除的包
                    is->video_clock = 0;
                }
            }
            //清除跳转请求标志，更新跳转时间和标志，准备重新解码播放。
            is->seek_req = 0;
            is->seek_time = is->seek_pos / 1000000.0;
            is->seek_flag_audio = 1;
            is->seek_flag_video = 1;
        }

        //这里做了个限制  当队列里面的数据超过某个大小的时候 就暂停读取  防止一下子就把视频读完了，导致的空间分配不足
        /* 这里audioq.size是指队列中的所有数据包带的音频数据的总量或者视频数据总量，并不是包的数量 */
        //这个值可以稍微写大一些
        if (is->audioq.size > MAX_AUDIO_SIZE || is->videoq.size > MAX_VIDEO_SIZE) {
            SDL_Delay(10);
            continue;
        }

        if (is->isPause == true)
        {
            SDL_Delay(10);
            continue;
        }

        if (av_read_frame(pFormatCtx, packet) < 0)
        {
            is->readFinished = true;

            if (is->quit)
            {
                break; //解码线程也执行完了 可以退出了
            }

            SDL_Delay(10);
            continue;
        }

        if (packet->stream_index == videoStream)
        {
            packet_queue_put(&is->videoq, packet);
            //这里我们将数据存入队列 因此不调用 av_free_packet 释放
        }
        else if( packet->stream_index == audioStream )
        {
            packet_queue_put(&is->audioq, packet);
            //这里我们将数据存入队列 因此不调用 av_free_packet 释放
        }
        else
        {
            // Free the packet that was allocated by av_read_frame
            av_free_packet(packet);
        }
    }

    ///文件读取结束 跳出循环的情况
    ///等待播放完毕
    while (!is->quit) {
        SDL_Delay(100);
    }

    stop();

    avcodec_close(pCodecCtx);
    avformat_close_input(&pFormatCtx);

    is->readThreadFinished = true;

}

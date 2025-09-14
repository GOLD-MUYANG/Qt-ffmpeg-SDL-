#include <QApplication>
#include <QTextCodec>
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include "videoplayer/videoplayer.h"
int main(int argc, char *argv[])
{
    QApplication a(argc, argv);

    QTextCodec *codec = QTextCodec::codecForName("UTF-8");
    QTextCodec::setCodecForLocale(codec);


    VideoPlayer w;
    w.show();
    return a.exec();
}

QT       += core gui

greaterThan(QT_MAJOR_VERSION, 4): QT += widgets

CONFIG += c++11

# The following define makes your compiler emit warnings if you use
# any Qt feature that has been marked deprecated (the exact warnings
# depend on your compiler). Please consult the documentation of the
# deprecated API in order to know how to port your code away from it.
DEFINES += QT_DEPRECATED_WARNINGS

# You can also make your code fail to compile if it uses deprecated APIs.
# In order to do so, uncomment the following line.
# You can also select to disable deprecated APIs only up to a certain version of Qt.
#DEFINES += QT_DISABLE_DEPRECATED_BEFORE=0x060000    # disables all the APIs deprecated before Qt 6.0.0
include(src/CustomTitleWidget/CustomTitleWidget.pri)
SOURCES += \
    src/main.cpp \
    src/videoplayer/videoplayer.cpp \
    src/videoplayer/videoplayer_showvideowidget.cpp \
    src/videoplayer/videoplayer_thread.cpp \
    src/videoplayer/widget/VideoSlider.cpp

HEADERS += \
    src/videoplayer/videoplayer.h \
    src/videoplayer/videoplayer_showvideowidget.h \
    src/videoplayer/videoplayer_thread.h \
    src/videoplayer/widget/VideoSlider.h

FORMS += \
    src/videoplayer/videoplayer.ui \
    src/videoplayer/videoplayer_showvideowidget.ui

# Default rules for deployment.
qnx: target.path = /tmp/$${TARGET}/bin
else: unix:!android: target.path = /opt/$${TARGET}/bin
!isEmpty(target.path): INSTALLS += target


UI_DIR = obj/Gui
MOC_DIR = obj/Moc
OBJECTS_DIR = obj/obj
#将输出文件直接放到源码目录下的bin目录下，将dll都放在了次目录中，用以解决运行后找不到dll的问#DESTDIR=$$PWD/bin/
DESTDIR = $$PWD/bin

INCLUDEPATH += $$PWD/ffmpeg/include \
               $$PWD/SDL2/include \
               $$PWD/src

LIBS += $$PWD/ffmpeg/lib/avcodec.lib \
        $$PWD/ffmpeg/lib/avdevice.lib \
        $$PWD/ffmpeg/lib/avfilter.lib \
        $$PWD/ffmpeg/lib/avformat.lib \
        $$PWD/ffmpeg/lib/avutil.lib \
        $$PWD/ffmpeg/lib/postproc.lib \
        $$PWD/ffmpeg/lib/swresample.lib \
        $$PWD/ffmpeg/lib/swscale.lib \
        $$PWD/SDL2/lib/x64/SDL2.lib \

RESOURCES += \
    Resources.qrc


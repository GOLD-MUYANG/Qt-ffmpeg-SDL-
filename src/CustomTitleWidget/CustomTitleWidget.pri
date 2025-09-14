
INCLUDEPATH += $$PWD
DEPENDPATH += $$PWD

SOURCES += \
    $$PWD/iconhelper.cpp \
    src/CustomTitleWidget/customtitle.cpp

HEADERS  += \
    $$PWD/iconhelper.h \
    $$PWD/myhelper.h \
    src/CustomTitleWidget/customtitle.h

FORMS    += \
    src/CustomTitleWidget/customtitle.ui


RESOURCES += \
    $$PWD/rc.qrc

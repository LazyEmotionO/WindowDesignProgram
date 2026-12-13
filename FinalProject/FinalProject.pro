QT += core gui widgets network concurrent

CONFIG += c++17

# You can make your code fail to compile if it uses deprecated APIs.
# In order to do so, uncomment the following line.
#DEFINES += QT_DISABLE_DEPRECATED_BEFORE=0x060000    # disables all the APIs deprecated before Qt 6.0.0

include(core/core.pri)
include(platform/platform.pri)

SOURCES += \
    appoptions.cpp \
    dragmonitor.cpp \
    edgestrip.cpp \
    main.cpp \
    mainwindow.cpp \
    selftest.cpp \
    testlog.cpp

HEADERS += \
    appoptions.h \
    dragmonitor.h \
    edgestrip.h \
    mainwindow.h \
    selftest.h \
    testlog.h

# Default rules for deployment.
qnx: target.path = /tmp/$${TARGET}/bin
else: unix:!android: target.path = /opt/$${TARGET}/bin
!isEmpty(target.path): INSTALLS += target

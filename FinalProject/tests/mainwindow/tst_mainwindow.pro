# Widget-level tests of the pocket window (selection, batch delete).
# Run with QT_QPA_PLATFORM=offscreen: events are sent straight to the widgets,
# so no real mouse or keyboard input is used.
QT += core gui widgets network concurrent testlib
CONFIG += c++17 console testcase
CONFIG -= app_bundle
TEMPLATE = app
TARGET = tst_mainwindow

APP = $$PWD/../..
INCLUDEPATH += $$APP

include($$APP/core/core.pri)
include($$APP/platform/platform.pri)

HEADERS += \
    $$APP/appoptions.h \
    $$APP/dragmonitor.h \
    $$APP/edgestrip.h \
    $$APP/mainwindow.h \
    $$APP/testlog.h

SOURCES += \
    tst_mainwindow.cpp \
    $$APP/dragmonitor.cpp \
    $$APP/edgestrip.cpp \
    $$APP/mainwindow.cpp \
    $$APP/testlog.cpp

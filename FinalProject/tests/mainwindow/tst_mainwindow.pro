# ============================================================================
# tst_mainwindow.pro：口袋主視窗的視窗層測試
# ----------------------------------------------------------------------------
# 測試多選、刪除、右鍵選單、兩個視窗互傳並保留出處、檔案內容保存等流程。
# 請以 QT_QPA_PLATFORM=offscreen 執行：事件直接送進元件，
# 不會用到真實的滑鼠與鍵盤，也不會動到系統剪貼簿。
# 這個測試需要主程式的介面檔案，所以引入核心層、平台層，以及下面列出的檔案。
# ============================================================================
QT += core gui widgets network concurrent testlib
CONFIG += c++17 console testcase
CONFIG -= app_bundle
TEMPLATE = app
TARGET = tst_mainwindow

# APP 指向主程式所在的資料夾（往上兩層）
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

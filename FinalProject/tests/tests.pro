# ============================================================================
# tests.pro：核心層單元測試（tst_core）的專案檔
# ----------------------------------------------------------------------------
# 只引入 core/core.pri，所以測試不需要 Windows 介面就能建置與執行。
# 建置後執行 tst_core.exe；建議設定環境變數 QT_QPA_PLATFORM=offscreen。
# ============================================================================
# testlib 是 Qt 的測試框架；testcase 讓 make check 可以直接執行測試
QT += core gui network testlib
CONFIG += c++17 console testcase
CONFIG -= app_bundle
TEMPLATE = app
TARGET = tst_core

include(../core/core.pri)

SOURCES += tst_core.cpp

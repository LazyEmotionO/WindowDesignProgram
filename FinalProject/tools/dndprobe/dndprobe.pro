# ============================================================================
# dndprobe.pro：端對端測試工具 dndprobe 的專案檔
# ----------------------------------------------------------------------------
# 用模擬的滑鼠動作執行真實的 Windows 拖放，驗證感應條。
# 只需要核心層的 edgegeometry（計算目標邊緣），另外連結 user32（SendInput 等滑鼠 API）。
# ============================================================================
QT += widgets
CONFIG += c++17
TARGET = dndprobe

INCLUDEPATH += ../../core
HEADERS += ../../core/edgegeometry.h
SOURCES += main.cpp ../../core/edgegeometry.cpp

LIBS += -luser32

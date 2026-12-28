# ============================================================================
# FinalProject.pro：EdgeFlow 主程式的 qmake 專案檔
# ----------------------------------------------------------------------------
# 用 Qt Creator 開啟這個檔案即可建置。原始碼分成三部分：
#   core/core.pri          核心層（純 Qt，可單元測試）
#   platform/platform.pri  平台層（Windows API）
#   本檔列出的檔案          介面層與程式進入點
# 需要 Qt 6.7 以上，模組：widgets、network、concurrent。
# ============================================================================
# 使用的 Qt 模組：介面（widgets）、網路（network）、背景執行緒（concurrent）
QT += core gui widgets network concurrent

# 使用 C++17 標準
CONFIG += c++17

# 如果想讓使用了「已淘汰 API」的程式碼無法編譯，可以取消下一行的註解：
# DEFINES += QT_DISABLE_DEPRECATED_BEFORE=0x060000    # 停用 Qt 6.0.0 以前就淘汰的所有 API

# 引入核心層與平台層的檔案清單
include(core/core.pri)
include(platform/platform.pri)

# 介面層與程式進入點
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

# 安裝位置的預設規則（Qt Creator 產生，Windows 上不會用到）
qnx: target.path = /tmp/$${TARGET}/bin
else: unix:!android: target.path = /opt/$${TARGET}/bin
!isEmpty(target.path): INSTALLS += target

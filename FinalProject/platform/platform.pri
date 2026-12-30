# ============================================================================
# platform.pri：平台層的檔案清單
# ----------------------------------------------------------------------------
# 平台層：前景視窗、UI Automation、螢幕實體像素位置、全域快捷鍵、PDF 預覽（都需要 Windows）
# ============================================================================

# 不是 Windows 時直接停止建置並顯示原因
!win32: error("EdgeFlow 目前只支援 Windows")

INCLUDEPATH += $$PWD

HEADERS += \
    $$PWD/foregroundinfo.h \
    $$PWD/globalhotkey.h \
    $$PWD/pdfpreview.h \
    $$PWD/screenedges.h \
    $$PWD/uiaurl.h

SOURCES += \
    $$PWD/foregroundinfo.cpp \
    $$PWD/globalhotkey.cpp \
    $$PWD/pdfpreview.cpp \
    $$PWD/screenedges.cpp \
    $$PWD/uiaurl.cpp

# 連結的 Windows 函式庫：ole32 / oleaut32（COM 與 UI Automation）、user32（視窗、滑鼠、快捷鍵）
LIBS += -lole32 -loleaut32 -luser32

# ============================================================================
# core.pri：核心層的檔案清單
# ----------------------------------------------------------------------------
# 核心層：資料解析、邊緣計算、口袋資料模型、檔案複本、區網傳輸。
# 只依賴 Qt、不呼叫 Windows API，主程式與單元測試（tests/tests.pro）都會引入這個檔案。
# ============================================================================

# $$PWD 是這個 .pri 檔所在的資料夾，加入 include 路徑後可以直接 #include "pocketstore.h"
INCLUDEPATH += $$PWD

HEADERS += \
    $$PWD/cfhtml.h \
    $$PWD/edgegeometry.h \
    $$PWD/filestore.h \
    $$PWD/mimeextract.h \
    $$PWD/peerservice.h \
    $$PWD/pocketstore.h \
    $$PWD/transferprotocol.h

SOURCES += \
    $$PWD/cfhtml.cpp \
    $$PWD/edgegeometry.cpp \
    $$PWD/filestore.cpp \
    $$PWD/mimeextract.cpp \
    $$PWD/peerservice.cpp \
    $$PWD/pocketstore.cpp \
    $$PWD/transferprotocol.cpp

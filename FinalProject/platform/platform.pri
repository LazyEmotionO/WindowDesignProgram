# Windows-specific pieces: foreground window, UI Automation, native monitor layout, global hotkey.
!win32: error("EdgeFlow currently supports Windows only")

INCLUDEPATH += $$PWD

HEADERS += \
    $$PWD/foregroundinfo.h \
    $$PWD/globalhotkey.h \
    $$PWD/screenedges.h \
    $$PWD/uiaurl.h

SOURCES += \
    $$PWD/foregroundinfo.cpp \
    $$PWD/globalhotkey.cpp \
    $$PWD/screenedges.cpp \
    $$PWD/uiaurl.cpp

LIBS += -lole32 -loleaut32 -luser32

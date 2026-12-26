# Platform-independent core of EdgeFlow: parsing, geometry, data model, LAN transfer.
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

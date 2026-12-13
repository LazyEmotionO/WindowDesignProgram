# End-to-end probe: drives real Windows drag-and-drop with synthetic mouse input.
QT += widgets
CONFIG += c++17
TARGET = dndprobe

INCLUDEPATH += ../../core
HEADERS += ../../core/edgegeometry.h
SOURCES += main.cpp ../../core/edgegeometry.cpp

LIBS += -luser32

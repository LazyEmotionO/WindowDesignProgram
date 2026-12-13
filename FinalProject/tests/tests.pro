QT += core gui network testlib
CONFIG += c++17 console testcase
CONFIG -= app_bundle
TEMPLATE = app
TARGET = tst_core

include(../core/core.pri)

SOURCES += tst_core.cpp

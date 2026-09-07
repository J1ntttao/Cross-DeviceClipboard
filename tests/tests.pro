QT += core gui widgets network testlib
CONFIG += c++11 testcase console
CONFIG -= app_bundle
TARGET = clipboard_tests
INCLUDEPATH += ..
SOURCES += tst_clipboardmanager.cpp \
           ../clipboardmanager.cpp
HEADERS += ../clipboardmanager.h


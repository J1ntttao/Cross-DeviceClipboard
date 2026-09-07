QT += core network testlib
CONFIG += c++11 testcase console
CONFIG -= app_bundle
TARGET = network_tests
INCLUDEPATH += ..
SOURCES += tst_lansync.cpp ../lansync.cpp
HEADERS += ../lansync.h


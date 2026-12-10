QT += core gui widgets testlib
CONFIG += console testcase c++20
CONFIG -= app_bundle
TEMPLATE = app
TARGET = test_package_manager
INCLUDEPATH += ../../src
unix:QMAKE_CXXFLAGS += $$system(pkg-config --cflags r_core)
win32:INCLUDEPATH += ../../radare2/include/libr
SOURCES += test_package_manager.cpp ../../src/dialogs/PackageManagerDialog.cpp \
    ../../src/common/FilePaths.cpp
HEADERS += ../../src/dialogs/PackageManagerDialog.h

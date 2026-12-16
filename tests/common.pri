QT += core gui widgets network svg testlib
greaterThan(QT_MAJOR_VERSION, 5): QT += svgwidgets
CONFIG += console testcase c++20 link_pkgconfig
CONFIG -= app_bundle
TEMPLATE = app
TARGET = test_$${SUITE}
PKGCONFIG += r_core
INCLUDEPATH += ../../build ../../src ../../src/core ../../src/common ../../src/widgets
SOURCES += test_$${SUITE}.cpp
IAITO_BUILD = $$clean_path($$_PRO_FILE_PWD_/../../build)
!include($$IAITO_BUILD/iaito-objects.pri): error(Build iaito first)
IAITO_OBJECTS -= Main.o main.o
for(object, IAITO_OBJECTS) {
    LIBS += $$IAITO_BUILD/$$object
    PRE_TARGETDEPS += $$IAITO_BUILD/$$object
}
QMAKE_CXXFLAGS += $$(CXXFLAGS)
QMAKE_LFLAGS += $$(LDFLAGS)

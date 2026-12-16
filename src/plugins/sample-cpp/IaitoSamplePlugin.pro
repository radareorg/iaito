HEADERS        += IaitoSamplePlugin.h ../IaitoPlugin.h
INCLUDEPATH    += $$PWD/.. $$PWD/../.. $$PWD/../../core $$PWD/../../common $$PWD/../../widgets
SOURCES        += IaitoSamplePlugin.cpp

QMAKE_CXXFLAGS += $$system("pkg-config --cflags r_core")

TEMPLATE        = lib
CONFIG         += plugin c++20
macx: QMAKE_LFLAGS += -undefined dynamic_lookup
QT             += widgets
TARGET          = PluginSample

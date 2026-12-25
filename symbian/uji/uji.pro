# PC test of everything except udp_symbian.cpp and the UI: symbian\uji\uji.bat
TEMPLATE = app
TARGET = uji
QT = core network testlib
CONFIG += console release
CONFIG -= app_bundle
S = ../../src
INCLUDEPATH += .. $$S ../mbedtls/include ../mbedtls/library
DEFINES += "MBEDTLS_CONFIG_FILE=\"\\\"mbedtls_oqs.h\\\"\""
HEADERS += ../udp.h ../mdns.h ../engine.h $$S/session.h $$S/inbound.h $$S/outbound.h
SOURCES += uji.cpp udp_qt.cpp ../mdns.cpp ../engine.cpp ../crypto_mbed.cpp \
    $$S/proto.cpp $$S/session.cpp $$S/inbound.cpp $$S/outbound.cpp $$files(../mbedtls/library/*.c)
QMAKE_CFLAGS += -std=gnu99
LIBS += -ladvapi32

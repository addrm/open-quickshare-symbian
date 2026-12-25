# Open QuickShare untuk Symbian Anna/Belle (Qt 4.7). Build: build.bat. Protokolnya dipakai bersama versi BB10 di ../src.
TEMPLATE = app
TARGET = openquickshare
VERSION = 0.4.1
QT = core gui network
# ROM Anna berisi Qt 4.7.3, bukan 4.7.4 dari SDK; lihat build.bat
QT_PATCH_VERSION = 3
S = ../src
INCLUDEPATH += . $$S mbedtls/include mbedtls/library
HEADERS += udp.h mdns.h engine.h avkonui.h $$S/session.h $$S/inbound.h $$S/outbound.h
SOURCES += main.cpp avkonui.cpp engine.cpp log.cpp mdns.cpp crypto_mbed.cpp udp_symbian.cpp \
    $$S/proto.cpp $$S/session.cpp $$S/inbound.cpp $$S/outbound.cpp $$files(mbedtls/library/*.c)
ICON = ikon.svg

symbian {
    TARGET.UID3 = 0xE0A15E01
    # Semua boleh ditandatangani sendiri (disetujui pengguna saat memasang)
    TARGET.CAPABILITY = NetworkServices ReadUserData WriteUserData
    TARGET.EPOCHEAPSIZE = 0x20000 0x2000000
    TARGET.EPOCSTACKSIZE = 0x14000
    INCLUDEPATH += $$MW_LAYER_SYSTEMINCLUDE
    LIBS += -lesock -linsock -lcommdb -lrandom -lcone -lapparc -lapgrfx -lws32 -leikcore -leikcoctl -leikctl -leikdlg -lbafl -lefsrv -letext -lCommonDialogs -lavkon -laknskins -lfbscli -leuser
    # mbedTLS butuh C99
    MMP_RULES += "OPTION GCCE -std=gnu99 '-DMBEDTLS_CONFIG_FILE=<mbedtls_oqs.h>' '-DAPP_VERSI=\"$$VERSION\"'"
    DEPLOYMENT.display_name = Open QuickShare
    vendor.pkg_prerules = "%{\"Open QuickShare\"}" ":\"Open QuickShare\""
    # Entri menu Kirim sistem (menu_kirim), ikut di dalam .sis ini. Butuh HP yang di-hack.
    menu.pkg_postrules = "@\"out/menu_kirim.sis\",(0xE0A15E02)"
    # Resource Avkon tampilan
    resUi = "SOURCEPATH ." "START RESOURCE oqs_ui.rss" "HEADER" "TARGETPATH /resource/apps" "END"
    MMP_RULES += resUi
    ui.sources = $${EPOCROOT}epoc32/data/z/resource/apps/oqs_ui.rsc
    ui.path = /resource/apps
    DEPLOYMENT += vendor menu ui
}

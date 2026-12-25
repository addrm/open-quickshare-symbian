#include <QApplication>
#include <QTimer>
#include "avkonui.h"
#include "engine.h"
#include "crypto.h"
#include "applog.h"

int main(int argc, char **argv)
{
    QApplication app(newAvkonApplication, argc, argv);
    QCoreApplication::setOrganizationName("OpenQuickShare");
    QCoreApplication::setApplicationName("OpenQuickShare");
    qRegisterMetaType<QHostAddress>("QHostAddress");
    mlogPasang();
    mlog("==== Open QuickShare Symbian " APP_VERSI " dimulai ====");
    Engine engine;
    UiBridge bridge(&engine);
    if (crypto::selfTest()) {
        mlog("uji kriptografi OK");
        QTimer::singleShot(0, &engine, SLOT(connectWifi()));
    } else { // no transfer would be safe: stay offline and say so
        mlog("uji kriptografi GAGAL");
        engine.status = "Uji kriptografi gagal\nAplikasi tidak bisa dipakai di HP ini";
    }
    QTimer::singleShot(0, &engine, SLOT(takeRequest())); // started from the Send menu
    int code = app.exec();
    mlog("ditutup");
    return code;
}

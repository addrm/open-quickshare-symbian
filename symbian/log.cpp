// mlog() for Symbian: C:\data\oqs_log.txt, readable with the file manager or over Bluetooth.
#include "applog.h"

#include <QFile>
#include <QTime>
#include <cstdio>
#include <cstdlib>
#include "paths.h"

// Opened per line: a file kept open is locked, and then it cannot be sent while the app runs.
void mlog(const QString &teks)
{
    QFile f(LOG_PATH);
    if (!f.open(QIODevice::Append)) return;
    f.write((QTime::currentTime().toString("HH:mm:ss") + " " + teks + "\r\n").toUtf8());
}

static void pesanQt(QtMsgType type, const char *msg)
{
    if (type != QtDebugMsg) mlog(QString("Qt: ") + msg);
    if (type == QtFatalMsg) std::abort();
}

void mlogPasang()
{
    if (QFile(LOG_PATH).size() > 256 * 1024) {
        QFile::remove(LOG_PATH + ".lama");
        QFile::rename(LOG_PATH, LOG_PATH + ".lama");
    }
    qInstallMsgHandler(pesanQt);
}

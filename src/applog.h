#ifndef APPLOG_H
#define APPLOG_H

#include <QObject>
#include <QString>

/*
 * Log Open QuickShare:
 * stdout/stderr dan qDebug/qWarning (termasuk galat QML) dialihkan ke SATU berkas
 * di folder data aplikasi, dan bisa dibaca dari layar Log tanpa laptop.
 * mlog() menulis lewat stdout yang sama, jadi baris tidak saling memotong.
 * Kunci kriptografi TIDAK pernah dicetak; nama file dan nama perangkat dicetak.
 */

/* Pasang pengalihan. Panggil SEKALI, paling awal di main(). */
void mlogPasang();

/* Satu baris log, berstempel waktu. */
void mlog(const QString &teks);

/* Jembatan ke QML (layar Log). */
class AppLog : public QObject
{
    Q_OBJECT
public:
    explicit AppLog(QObject *parent = 0) : QObject(parent) {}

    Q_INVOKABLE int ukuran() const;
    /* Paling banyak `baris` baris TERAKHIR, TERBARU DI ATAS. */
    Q_INVOKABLE QString isi(int baris) const;
    /* Salin ke shared/downloads/OpenQuickShare_log.txt. Mengembalikan jalur, atau "" bila gagal. */
    Q_INVOKABLE QString salinKeDownloads() const;
    Q_INVOKABLE void tulis(const QString &teks);
    /* Kosongkan log (yang lama disimpan sebagai .lama). */
    Q_INVOKABLE void kosongkan();

    static QString jalur();
};

#endif

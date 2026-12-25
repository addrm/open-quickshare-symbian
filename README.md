# Open QuickShare untuk Symbian Anna/Belle

Kirim dan terima file, teks, dan tautan lewat **Quick Share** (Android / Windows) di HP Symbian Anna/Belle,
lewat jaringan Wi-Fi yang sama. Tampilannya Avkon, komponen bawaan Symbian.

*Quick Share for Symbian Anna/Belle phones, over the same Wi-Fi network. Unofficial; the interface is in Indonesian.
Download it under Releases. It installs on hacked phones only.*

Versi BlackBerry 10: [open-quickshare-bb10](https://github.com/addrm/open-quickshare-bb10)

| Versi 0.4.1 | |
|---|---|
| Terima dari Quick Share Windows | berhasil di HP |
| Menu Kirim di sistem (Pengelola file dll.) | berhasil di HP |
| Kirim ke Quick Share Windows | belum dipastikan |

"Berhasil di HP" dicoba pada versi sebelumnya. 0.4.1 memperbaiki file besar yang terputus setelah 30 detik;
perbaikan itu lulus uji di PC, tetapi belum dipastikan di HP.

## Pasang

Unduh berkas `.sis` di Releases. Paket ini ditandatangani sendiri dan memuat plug-in menu Kirim dengan hak akses
sistem, jadi **hanya bisa dipasang di HP yang sudah di-hack**. Restart HP setelah memasang.

HP dan perangkat lawan harus tersambung ke Wi-Fi yang sama. Cocokkan PIN sebelum menerima.
Bluetooth dan Wi-Fi Direct tidak didukung. Log ada di `C:\data\oqs_log.txt`.

## Build

- Qt SDK dengan Symbian^3 Qt 4.7.4, lalu `symbian\build.bat`. Kunci tanda tangan dibuat otomatis di
  `symbian\kunci` dan tidak ikut di repo ini. Skrip menambal `QtNetwork.dso` di SDK (aslinya disimpan).
- Uji di PC: `symbian\uji\uji.bat`.

Lokasi SDK ditulis langsung di skrip `.bat`; sesuaikan dengan komputermu.

## Lisensi

[GPL-3.0](LICENSE). Protokol dan ikon berasal dari
[open-quickshare](https://github.com/ignotusbucius/open-quickshare), yang berbasis
[rquickshare](https://github.com/Martichou/rquickshare). Memuat
[mbedTLS](https://github.com/Mbed-TLS/mbedtls). Tidak terkait dengan Google atau Nokia.

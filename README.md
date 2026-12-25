# Open QuickShare for Symbian Anna/Belle

Send and receive files, text and links with **Quick Share** (Android / Windows) on Symbian Anna/Belle phones,
over the same Wi-Fi network. The interface uses Avkon, Symbian's native UI. Unofficial. The app's interface is in
Indonesian.

BlackBerry 10 version: [open-quickshare-bb10](https://github.com/addrm/open-quickshare-bb10)

| Version 0.4.1 | |
|---|---|
| Receive from Quick Share for Windows | works on a phone |
| System Send menu (File manager etc.) | works on a phone |
| Send to Quick Share for Windows | not confirmed yet |

"Works on a phone" was tested with an earlier version. 0.4.1 fixes large files being cut off after 30 seconds;
the fix passes the PC tests but is not confirmed on a phone yet.

## Install

Download the `.sis` file from Releases. The package is self-signed and contains a Send menu plug-in with system
capabilities, so **it installs on hacked phones only**. Restart the phone after installing.

The phone and the other device must be on the same Wi-Fi network. Compare the PIN before you accept.
Bluetooth and Wi-Fi Direct are not supported. The log is at `C:\data\oqs_log.txt`.

## Build

- Qt SDK with Symbian^3 Qt 4.7.4, then `symbian\build.bat`. A signing key is created automatically in
  `symbian\kunci` and is not part of this repository. The script patches `QtNetwork.dso` in the SDK (the original
  is kept).
- PC tests: `symbian\uji\uji.bat`.

The SDK paths are hard-coded in the `.bat` scripts; adjust them to your computer.

## License

[GPL-3.0](LICENSE). The protocol and the icon come from
[open-quickshare](https://github.com/ignotusbucius/open-quickshare), which is based on
[rquickshare](https://github.com/Martichou/rquickshare). This is a modified version:
the Wi-Fi part of the protocol was rewritten in C++ for Symbian in December 2026.
Contains
[mbedTLS](https://github.com/Mbed-TLS/mbedtls). Not affiliated with Google or Nokia.

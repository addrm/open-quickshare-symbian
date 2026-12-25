@echo off
rem Build Open QuickShare Symbian (qmake -> sbs GCCE armv5 urel -> .sis) -> out\OpenQuickShare_<versi>.sis.
setlocal
rem Alat Symbian tidak tahan spasi di path, dan SDK harus satu drive dengan proyek (E:)
cd /d "%~sdp0"
set EPOCROOT=\QtSDK\Symbian\SDKs\Symbian3Qt474\
set SBS_GCCE441BIN=E:\QtSDK\Symbian\tools\gcce4\bin
set QTDIR=E:\QtSDK\Symbian\SDKs\Symbian3Qt474
set PATH=%QTDIR%\bin;%QTDIR%\epoc32\tools;E:\QtSDK\Symbian\tools\sbs\bin;E:\QtSDK\Symbian\tools\perl\bin;%SBS_GCCE441BIN%;%PATH%
for /f "tokens=3" %%a in ('findstr /b "VERSION" quickshare.pro') do set VERSI=%%a

rem Sertifikat buatan sendiri untuk aplikasi ini. JANGAN dihapus/dibagikan: pembaruan harus memakai kunci yang sama.
if not exist kunci mkdir kunci
if not exist kunci\oqs.cer echo n| makekeys -cert -expdays 3650 -len 1024 -dname "CN=Open QuickShare OU=Dev O=Open QuickShare C=ID" kunci\oqs.key kunci\oqs.cer || exit /b 1

rem ROM Anna berisi Qt 4.7.3: tautkan sebagai 4.7.3 (salinan asli SDK: *.dso.asli)
set QTLIB=%QTDIR%\epoc32\release\armv5\lib
for %%m in (QtCore QtGui QtNetwork) do if not exist %QTLIB%\%%m.dso.asli (
    copy /b %QTLIB%\%%m.dso %QTLIB%\%%m.dso.asli >nul
    perl -e "my $f=shift; local $/; open my $i,'<:raw',$f or die; my $d=<$i>; close $i; $d=~s/%%m\{00040704\}/%%m{00040703}/g or die 'pola tidak ada'; open my $o,'>:raw',$f or die; print $o $d" %QTLIB%\%%m.dso || exit /b 1
    copy /b %QTLIB%\%%m.dso "%QTLIB%\%%m{00040703}.dso" >nul
)

if not exist out mkdir out
call menu_kirim\build.bat || exit /b 1
cd /d "%~sdp0"
call qmake -spec symbian-sbsv2 quickshare.pro || exit /b 1
rem Symbian meng-cache ikon per nama berkas: naikkan IKON bila ikon.svg berubah.
set IKON=oqs_ikon2
perl -pi.bak -e "s/openquickshare\.mif/$ENV{IKON}.mif/g" bld.inf openquickshare.rss openquickshare_template.pkg || exit /b 1
del bld.inf.bak openquickshare.rss.bak openquickshare_template.pkg.bak
call sbs -j %NUMBER_OF_PROCESSORS% -c armv5_urel_gcce4_4_1 || exit /b 1
if not exist out mkdir out
call createpackage -n out\OpenQuickShare_%VERSI%.sis openquickshare_template.pkg release-armv5 kunci\oqs.cer kunci\oqs.key || exit /b 1
echo OK out\OpenQuickShare_%VERSI%.sis

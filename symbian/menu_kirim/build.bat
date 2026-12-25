@echo off
rem Dipanggil ..\build.bat (memakai lingkungan dan kuncinya).
cd /d "%~sdp0"
call sbs -c armv5_urel_gcce4_4_1 || exit /b 1
makesis menu_kirim.pkg ..\out\menu_unsigned.sis || exit /b 1
signsis -s ..\out\menu_unsigned.sis ..\out\menu_kirim.sis ..\kunci\oqs.cer ..\kunci\oqs.key || exit /b 1
del ..\out\menu_unsigned.sis
echo OK out\menu_kirim.sis

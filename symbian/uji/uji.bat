@echo off
rem Uji inti versi Symbian di PC (Qt 4.7.4 desktop). "uji.bat lan" juga mencari perangkat Quick Share di jaringan.
setlocal
cd /d "%~sdp0"
set PATH=E:\QtSDK\Desktop\Qt\4.7.4\mingw\bin;E:\QtSDK\mingw\bin;%PATH%
if not exist build mkdir build
cd build
qmake -spec win32-g++ ..\uji.pro || exit /b 1
mingw32-make -j%NUMBER_OF_PROCESSORS% release >make.log 2>&1 || (type make.log & exit /b 1)
release\uji.exe %*

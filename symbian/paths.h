#ifndef PATHS_H
#define PATHS_H
#include <QDir>
#ifdef Q_OS_SYMBIAN
#define DATA_DIR QString("C:/data")
// received files: mass storage when there is one
#define SAVE_DIR (QDir("E:/").exists() ? QString("E:/Quick Share") : DATA_DIR + "/Quick Share")
#else // PC tests (uji)
#define DATA_DIR (QDir::tempPath() + "/oqs_uji_data")
#define SAVE_DIR (DATA_DIR + "/Quick Share")
#endif
#define LOG_PATH (DATA_DIR + "/oqs_log.txt")
#define REQUEST_PATH (DATA_DIR + "/oqs_kirim.txt") // written by menu_kirim/kirim.cpp
#endif

#ifndef AVKONUI_H
#define AVKONUI_H

#include <QObject>
class Engine;
class CApaApplication;

// The factory for QApplication: a plain Avkon application, Qt draws nothing.
CApaApplication *newAvkonApplication();

// Carries the engine's signals to the Avkon app UI, which cannot be a QObject.
class UiBridge : public QObject {
    Q_OBJECT
public:
    explicit UiBridge(Engine *engine); // once QApplication exists
    ~UiBridge();                       // before the engine goes away
private slots:
    void onChanged();
    void onConsentAsked();
    void onRequestTaken();
};

#endif

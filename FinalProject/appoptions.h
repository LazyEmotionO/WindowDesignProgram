#ifndef APPOPTIONS_H
#define APPOPTIONS_H

#include <QHostAddress>
#include <QList>
#include <QPair>
#include <QString>

class QCoreApplication;

// Command-line switches. Defaults are what a normal user gets; the rest let the
// feasibility tests run the app without touching real user data.
struct AppOptions
{
    QString selfTest;    // "screens", "uia" or "net"; empty for a normal run
    QString testLogPath; // append one JSON line per capture/transfer event
    QString dataDir;     // pocket, images and received files; empty = standard locations
    QString deviceName;
    bool enableStrips = true;
    bool enableNetwork = true;
    bool loopbackOnly = false; // bind 127.0.0.1 only (no firewall prompt)
    bool touchClipboard = true;
    bool startHidden = false;
    bool enableHotkey = true;
    QString hotkey = QStringLiteral("Ctrl+Alt+S");       // global "send clipboard" hotkey
    QString pocketHotkey = QStringLiteral("Ctrl+Alt+X"); // global "clipboard into pocket" hotkey
    quint16 discoveryPort = 45454;
    quint16 tcpPort = 0;
    QList<QPair<QHostAddress, quint16>> discoveryTargets;
    int portalDwellMs = 300;
    int exitAfterMs = 0;
};

AppOptions parseAppOptions(const QCoreApplication &app);

#endif // APPOPTIONS_H

#ifndef GLOBALHOTKEY_H
#define GLOBALHOTKEY_H

#include <QKeySequence>
#include <QObject>

// A system-wide hotkey that fires while any application is in front.
// Backed by RegisterHotKey and a hidden message-only window, so it keeps working
// inside modal loops (menus, dialogs, drag and drop).
class GlobalHotkey : public QObject
{
    Q_OBJECT

public:
    explicit GlobalHotkey(QObject *parent = nullptr);
    ~GlobalHotkey() override;

    // Supports one combination of Ctrl/Alt/Shift/Win with a letter, digit or F-key.
    // Returns false if the key is unsupported or another program already owns it.
    bool setShortcut(const QKeySequence &sequence);
    QKeySequence shortcut() const { return m_sequence; }
    bool isRegistered() const { return m_registered; }
    QString errorString() const { return m_error; }

signals:
    void activated();

private:
    void unregister();

    quintptr m_hwnd = 0;
    bool m_registered = false;
    QKeySequence m_sequence;
    QString m_error;
};

#endif // GLOBALHOTKEY_H

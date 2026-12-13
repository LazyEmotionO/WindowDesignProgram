#ifndef TESTLOG_H
#define TESTLOG_H

#include <QJsonObject>
#include <QString>

// Appends one JSON object per line to the file given with --test-log, so the
// automated feasibility checks can see what the app observed. No-op otherwise.
class TestLog
{
public:
    static void setPath(const QString &path);
    static bool enabled();
    static void write(const QString &event, QJsonObject fields = {});
};

#endif // TESTLOG_H

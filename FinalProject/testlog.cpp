#include "testlog.h"

#include <QDateTime>
#include <QFile>
#include <QJsonDocument>

namespace {
QString &logPath()
{
    static QString path;
    return path;
}
} // namespace

void TestLog::setPath(const QString &path)
{
    logPath() = path;
}

bool TestLog::enabled()
{
    return !logPath().isEmpty();
}

void TestLog::write(const QString &event, QJsonObject fields)
{
    if (!enabled())
        return;
    fields.insert(QStringLiteral("event"), event);
    fields.insert(QStringLiteral("t"), QDateTime::currentDateTime().toString(Qt::ISODateWithMs));
    QFile file(logPath());
    if (!file.open(QIODevice::Append | QIODevice::Text))
        return;
    file.write(QJsonDocument(fields).toJson(QJsonDocument::Compact) + '\n');
}

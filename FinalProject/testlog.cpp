// ============================================================================
// testlog.cpp：事件紀錄的實作（JSON Lines 格式：一行一個 JSON 物件）
// ============================================================================
#include "testlog.h"

#include <QDateTime>
#include <QFile>
#include <QJsonDocument>

namespace {
// 紀錄檔路徑。用函式內的 static 變數保存，第一次使用時才建立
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
    // 加上事件名稱與時間（ISO 8601，含毫秒）
    fields.insert(QStringLiteral("event"), event);
    fields.insert(QStringLiteral("t"), QDateTime::currentDateTime().toString(Qt::ISODateWithMs));
    // 每次以「附加」模式開啟、寫一行就關閉，程式中途結束也不會遺失已寫入的紀錄
    QFile file(logPath());
    if (!file.open(QIODevice::Append | QIODevice::Text))
        return;
    file.write(QJsonDocument(fields).toJson(QJsonDocument::Compact) + '\n');
}

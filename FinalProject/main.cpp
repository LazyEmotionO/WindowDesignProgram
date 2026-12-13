#include "appoptions.h"
#include "mainwindow.h"
#include "selftest.h"
#include "testlog.h"

#include <QApplication>
#include <QTimer>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("EdgeFlow"));
    QApplication::setOrganizationName(QStringLiteral("EdgeFlow"));

    const AppOptions options = parseAppOptions(app);
    TestLog::setPath(options.testLogPath);
    if (!options.selfTest.isEmpty())
        return runSelfTest(options);

    MainWindow window(options);
    if (!options.startHidden)
        window.show();
    if (options.exitAfterMs > 0)
        QTimer::singleShot(options.exitAfterMs, &app, &QApplication::quit);
    return QApplication::exec();
}

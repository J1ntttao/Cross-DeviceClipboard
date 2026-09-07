#include "autostart.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>

namespace {
#ifdef Q_OS_WIN
const char StartupName[] = "CrossDeviceClipboard";
#endif

#if !defined(Q_OS_WIN)
QString startupPath()
{
#ifdef Q_OS_MACOS
    return QDir::homePath() + QStringLiteral("/Library/LaunchAgents/com.crossdeviceclipboard.app.plist");
#else
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
            + QStringLiteral("/autostart/cross-device-clipboard.desktop");
#endif
}

#ifdef Q_OS_MACOS
QString xmlEscape(QString value)
{
    return value.replace(QLatin1Char('&'), QStringLiteral("&amp;"))
            .replace(QLatin1Char('<'), QStringLiteral("&lt;"))
            .replace(QLatin1Char('>'), QStringLiteral("&gt;"))
            .replace(QLatin1Char('"'), QStringLiteral("&quot;"));
}
#else
QString desktopExecutable()
{
    QString executable = QCoreApplication::applicationFilePath();
    // Desktop Entry string escaping is applied before Exec argument unquoting.
    executable.replace(QLatin1Char('\\'), QStringLiteral("\\\\\\\\"));
    executable.replace(QLatin1Char('"'), QStringLiteral("\\\\\""));
    executable.replace(QLatin1Char('`'), QStringLiteral("\\\\`"));
    executable.replace(QLatin1Char('$'), QStringLiteral("\\\\$"));
    executable.replace(QLatin1Char('%'), QStringLiteral("%%"));
    executable.replace(QLatin1Char('\n'), QStringLiteral("\\n"));
    executable.replace(QLatin1Char('\r'), QStringLiteral("\\r"));
    executable.replace(QLatin1Char('\t'), QStringLiteral("\\t"));
    return executable;
}
#endif
#endif
}

bool AutoStart::isEnabled()
{
#ifdef Q_OS_WIN
    QSettings settings(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
                       QSettings::NativeFormat);
    const QString command = settings.value(QLatin1String(StartupName)).toString();
    const QString executable = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    return settings.status() == QSettings::NoError
            && command == QStringLiteral("\"%1\" --background").arg(executable);
#else
    QFile file(startupPath());
    if (!file.open(QIODevice::ReadOnly) || file.size() > 64 * 1024)
        return false;
    const QByteArray content = file.readAll();
#ifdef Q_OS_MACOS
    return content.contains(xmlEscape(QCoreApplication::applicationFilePath()).toUtf8())
            && content.contains("<key>RunAtLoad</key><true/>");
#else
    return content.contains("X-GNOME-Autostart-enabled=true") && !content.contains("Hidden=true")
            && content.contains(QStringLiteral("Exec=\"%1\" --background\n")
                                .arg(desktopExecutable()).toUtf8());
#endif
#endif
}

bool AutoStart::setEnabled(bool enabled, QString *error)
{
    if (error)
        error->clear();
#ifdef Q_OS_WIN
    QSettings settings(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
                       QSettings::NativeFormat);
    if (enabled) {
        const QString executable = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
        settings.setValue(QLatin1String(StartupName), QStringLiteral("\"%1\" --background").arg(executable));
    } else {
        settings.remove(QLatin1String(StartupName));
    }
    settings.sync();
    if (settings.status() != QSettings::NoError || isEnabled() != enabled) {
        if (error)
            *error = QCoreApplication::translate("AutoStart", "无法更新当前用户的开机自启设置。");
        return false;
    }
    return true;
#else
    const QString path = startupPath();
    if (!enabled) {
        const bool ok = !QFile::exists(path) || QFile::remove(path);
        if (!ok && error)
            *error = QCoreApplication::translate("AutoStart", "无法删除开机自启配置。");
        return ok;
    }
    const QString parent = path.left(path.lastIndexOf(QLatin1Char('/')));
    if (!QDir().mkpath(parent)) {
        if (error)
            *error = QCoreApplication::translate("AutoStart", "无法创建开机自启目录。");
        return false;
    }
    QString content;
#ifdef Q_OS_MACOS
    content = QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\"><dict>\n<key>Label</key><string>com.crossdeviceclipboard.app</string>\n"
        "<key>ProgramArguments</key><array><string>%1</string><string>--background</string></array>\n"
        "<key>RunAtLoad</key><true/>\n</dict></plist>\n")
        .arg(xmlEscape(QCoreApplication::applicationFilePath()));
#else
    if (QCoreApplication::applicationFilePath().contains(QLatin1Char('='))) {
        if (error)
            *error = QCoreApplication::translate("AutoStart", "程序路径含有自启配置不支持的等号，请移至其他目录。");
        return false;
    }
    content = QStringLiteral("[Desktop Entry]\nType=Application\nName=Cross-Device Clipboard\n"
        "Exec=\"%1\" --background\nTerminal=false\nX-GNOME-Autostart-enabled=true\n")
        .arg(desktopExecutable());
#endif
    QSaveFile file(path);
    const QByteArray bytes = content.toUtf8();
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        if (error)
            *error = QCoreApplication::translate("AutoStart", "无法写入开机自启配置：%1").arg(file.errorString());
        return false;
    }
    return true;
#endif
}

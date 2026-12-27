#pragma once

#include "config.h"

#include <QByteArray>
#include <QFileSystemWatcher>
#include <QObject>
#include <QTimer>

#include <optional>

/// Where the running configuration came from: the file, plus the command line
/// options that win over it. Kept so a reload gives the same result as a start.
struct ConfigSource {
    QString path;           // -c; empty = the default location
    QString fontFamily;     // --font; empty = not given
    int fontSize = 0;       // --font-size; 0 = not given
    bool nativeUi = false;  // --native-ui

    /// Absolute path of the config file.
    QString filePath() const;
    void applyOverrides(Config &cfg) const;
};

/// Read the config file again. Returns nothing when it cannot be used: the
/// file does not parse (issues then holds an Error), or it does not exist,
/// which is normal for a moment while an editor replaces it. Never writes the
/// default file, unlike Config::load().
std::optional<Config> rereadConfig(const ConfigSource &source, QList<ConfigIssue> *issues);

struct ConfigChanges {
    Config config;          // the running config with the live options updated
    QStringList nextStart;  // changed options that only apply to a new start
};

/// Take over what can change in a running window. The other options keep their
/// running value in `config`: the widgets were built from it, so half of the
/// app seeing the new value would break it.
ConfigChanges takeLiveOptions(const Config &running, const Config &loaded);

/// Every option takeLiveOptions() knows, as "[section] key". A test compares
/// it with the options the config file accepts.
QStringList reloadableOptionNames();

/// Reports when the content of the config file changed on disk.
class ConfigWatcher : public QObject
{
    Q_OBJECT

public:
    explicit ConfigWatcher(const QString &filePath, QObject *parent = nullptr);

signals:
    void changed();

private:
    void watch();
    void check();
    std::optional<QByteArray> read() const;

    QString m_path;
    QByteArray m_content;
    QFileSystemWatcher m_watcher;
    QTimer m_settle;
};

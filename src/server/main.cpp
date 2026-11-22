#include <QCommandLineParser>
#include <QCoreApplication>
#include <QStandardPaths>

#include "ai/AiFactory.h"
#include "core/Version.h"
#include "core/content/ContentRegistry.h"
#include "core/data/DataDir.h"
#include "core/util/Log.h"
#include "net/Protocol.h"
#include "server/GameServer.h"
#include "server/ServerConfig.h"
#include "server/Tls.h"

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("kot_server"));
    QCoreApplication::setApplicationVersion(QString::fromLatin1(kot::core::versionText()));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Killers of Time - game server"));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption configOption(QStringList{QStringLiteral("c"), QStringLiteral("config")},
                                    QStringLiteral("Config file (default: %1 when it exists). The options below override it.")
                                        .arg(kot::server::ServerConfig::defaultPath()),
                                    QStringLiteral("file"));
    QCommandLineOption portOption(QStringList{QStringLiteral("p"), QStringLiteral("port")},
                                  QStringLiteral("TCP port to listen on (default %1).").arg(kot::net::kDefaultPort),
                                  QStringLiteral("port"));
    QCommandLineOption dataOption(QStringList{QStringLiteral("d"), QStringLiteral("data")},
                                  QStringLiteral("Game data directory (default: found automatically)."),
                                  QStringLiteral("dir"));
    QCommandLineOption savesOption(QStringList{QStringLiteral("s"), QStringLiteral("saves")},
                                   QStringLiteral("Folder for saved games (default: the user's app data folder)."),
                                   QStringLiteral("dir"));
    QCommandLineOption savesMaxOption(QStringLiteral("saves-max-mb"),
                                      QStringLiteral("Most space the save folder may use, in MB; the oldest saves are removed to make room (0 = no limit)."),
                                      QStringLiteral("mb"));
    QCommandLineOption resumeOption(QStringLiteral("resume"),
                                    QStringLiteral("Go on with the newest saved game (after a restart): it waits for the players, "
                                                   "who get their seats back when they connect."));
    QCommandLineOption autosavesOption(QStringLiteral("autosaves"),
                                       QStringLiteral("Initial lobby setting: autosaves kept per day, 0-100 (default 5). "
                                                      "Useful for playtests that inspect saves later."),
                                       QStringLiteral("count"));
    QCommandLineOption tlsOption(QStringLiteral("tls"),
                                 QStringLiteral("Encrypt connections with TLS. A self-signed certificate is made in the app data "
                                                "folder when there is none (needs openssl once). Clients must pick TLS too."));
    QCommandLineOption tlsCertOption(QStringLiteral("tls-cert"),
                                     QStringLiteral("The TLS certificate (PEM file; default: made in the app data folder)."),
                                     QStringLiteral("file"));
    QCommandLineOption tlsKeyOption(QStringLiteral("tls-key"),
                                    QStringLiteral("The TLS private key (PEM file; default: made in the app data folder)."),
                                    QStringLiteral("file"));
    QCommandLineOption allowTokenOption(QStringLiteral("allow-token"),
                                        QStringLiteral("Only let in clients with this game token (repeatable). Without any "
                                                       "allowed tokens, anyone may connect. A client's token is in its Game menu."),
                                        QStringLiteral("token"));
    parser.addOption(resumeOption);
    parser.addOption(autosavesOption);
    parser.addOption(tlsOption);
    parser.addOption(tlsCertOption);
    parser.addOption(tlsKeyOption);
    parser.addOption(allowTokenOption);
    parser.addOption(configOption);
    parser.addOption(savesMaxOption);
    parser.addOption(portOption);
    parser.addOption(dataOption);
    parser.addOption(savesOption);
    parser.process(app);

    // The config file, then the command line on top.
    kot::server::ServerConfig config;
    {
        QStringList problems;
        const bool asked = parser.isSet(configOption);
        const QString path = asked ? parser.value(configOption) : kot::server::ServerConfig::defaultPath();
        if (!config.load(path, asked, &problems)) {
            qCritical("Bad config file:\n%s", qPrintable(problems.join(QLatin1Char('\n'))));
            return 2;
        }
    }
    bool ok = true;
    if (parser.isSet(portOption)) config.port = parser.value(portOption).toInt(&ok);
    if (!ok || config.port < 0 || config.port > 65535) {
        qCritical("Invalid port: %s", qPrintable(parser.value(portOption)));
        return 2;
    }
    const quint16 port = config.port > 0 ? static_cast<quint16>(config.port) : kot::net::kDefaultPort;
    if (parser.isSet(dataOption)) config.dataDir = parser.value(dataOption);
    if (parser.isSet(savesOption)) config.saveDir = parser.value(savesOption);
    if (parser.isSet(resumeOption)) config.resume = true;
    if (parser.isSet(tlsOption)) config.tls = true;
    if (parser.isSet(tlsCertOption)) config.tlsCert = parser.value(tlsCertOption);
    if (parser.isSet(tlsKeyOption)) config.tlsKey = parser.value(tlsKeyOption);
    config.allowedGameTokens << parser.values(allowTokenOption);  // they add to the config's list
    if (parser.isSet(savesMaxOption)) config.savesMaxMB = parser.value(savesMaxOption).toInt(&ok);
    if (!ok || config.savesMaxMB < 0) {
        qCritical("Invalid --saves-max-mb: %s", qPrintable(parser.value(savesMaxOption)));
        return 2;
    }
    if (parser.isSet(autosavesOption)) config.autosaves = parser.value(autosavesOption).toInt(&ok);
    if (!ok || config.autosaves < 0 || config.autosaves > 100) {
        qCritical("Invalid --autosaves: %s (0 to 100)", qPrintable(parser.value(autosavesOption)));
        return 2;
    }

    const QString dataDir = kot::core::findDataDirectory(config.dataDir);
    if (dataDir.isEmpty()) {
        qCritical("Cannot find the data directory. Use --data <dir> or set KOT_DATA_DIR.");
        return 2;
    }
    kot::core::ContentRegistry content;
    QStringList errors;
    if (!content.loadFromDirectory(dataDir, &errors)) {
        qCritical("The game data in %s is invalid:\n%s", qPrintable(dataDir),
                  qPrintable(errors.join(QLatin1Char('\n'))));
        return 2;
    }
    qCInfo(lcKotServer) << "Loaded game data from" << dataDir;

    kot::server::GameServer server(content.playableRaceKeys(), kot::ai::aiProfileNames());
    server.setContent(&content);
    const QString saves = !config.saveDir.isEmpty()
        ? config.saveDir
        : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/saves");
    server.setSaveDir(saves);
    server.setSaveLimitBytes(qint64(config.savesMaxMB) * 1024 * 1024);
    server.setDefaultAutosaves(config.autosaves);
    qCInfo(lcKotServer) << "Saved games go to" << saves
                        << (config.savesMaxMB > 0 ? QStringLiteral("(at most %1 MB)").arg(config.savesMaxMB) : QStringLiteral("(no size limit)"));
    if (!config.allowedGameTokens.isEmpty()) {
        QString error;
        if (!server.setAllowedGameTokens(config.allowedGameTokens, &error)) {
            qCritical("Game tokens: %s", qPrintable(error));
            return 2;
        }
        qCInfo(lcKotServer) << "Only players with one of" << config.allowedGameTokens.size() << "known game tokens may connect";
    }
    if (config.tls) {
        QString cert = config.tlsCert;
        QString key = config.tlsKey;
        QString error;
        if (cert.isEmpty() || key.isEmpty()) {
            const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/tls");
            if (!kot::server::ensureTlsCertificate(dir, &cert, &key, &error)) {
                qCritical("TLS: %s", qPrintable(error));
                return 3;
            }
            config.tlsCert = cert;
            config.tlsKey = key;
        }
        if (!server.setTls(cert, key, &error)) {
            qCritical("TLS: %s", qPrintable(error));
            return 3;
        }
        qCInfo(lcKotServer) << "TLS is on; certificate:" << cert;
    }
    if (!server.start(port)) return 1;
    if (config.resume) {
        QString error;
        if (server.resumeNewestSave(&error)) qCInfo(lcKotServer) << "Resumed the newest saved game; waiting for the players";
        else qCWarning(lcKotServer) << "Nothing to resume:" << error;
    }
    return app.exec();
}

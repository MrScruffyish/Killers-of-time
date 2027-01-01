#include "server/GameServer.h"
#include "net/ActionTiming.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSslCertificate>
#include <QSslKey>
#include <QSslServer>
#include <algorithm>

#include "core/Version.h"
#include "core/rules/ScenarioGen.h"
#include "core/rules/Scenario.h"
#include "core/content/ContentRegistry.h"
#include "core/rules/Campaign.h"
#include "core/rules/Scenario.h"
#include "core/util/Log.h"
#include "net/GameToken.h"
#include "net/Protocol.h"

namespace kot::server {

using net::Message;

GameServer::GameServer(QStringList races, QStringList aiProfiles, QObject* parent)
    : QObject(parent), m_races(races), m_aiProfiles(aiProfiles), m_lobby(races, aiProfiles) {
    connect(&m_server, &QTcpServer::newConnection, this, &GameServer::onNewConnection);
}

GameServer::~GameServer() = default;

void GameServer::setContent(const core::ContentRegistry* content) {
    m_content = content;
    refreshContentLists();
}

QStringList GameServer::contentDirs(const QString& kind) const {
    QStringList dirs;
    if (m_content && !m_content->dataDir().isEmpty()) dirs << QDir(m_content->dataDir()).filePath(kind);
    if (!m_saveDir.isEmpty()) dirs << QDir(m_saveDir).filePath(kind);  // generated in the lobby
    return dirs;
}

void GameServer::refreshContentLists() {
    m_scenarios = QJsonArray();
    QStringList ids;
    if (m_content)
        for (const QString& dir : contentDirs("scenarios"))
            for (const core::ScenarioInfo& s : core::listScenarios(dir, *m_content)) {
                if (ids.contains(s.id)) continue;
                m_scenarios.append(QJsonObject{{"id", s.id}, {"name", s.name}, {"description", s.description},
                                               {"width", s.width}, {"height", s.height},
                                               {"races", QJsonArray::fromStringList(s.races)}});
                ids << s.id;
            }
    m_lobby.setScenarioIds(ids);
    QStringList campaigns;
    for (const QString& dir : contentDirs("campaigns"))
        for (const core::CampaignDef& c : core::listCampaigns(dir))
            if (!campaigns.contains(c.id)) campaigns << c.id;
    m_lobby.setCampaignIds(campaigns);
}

int GameServer::scenarioSeats(const QString& id) const {
    if (!m_content || id.isEmpty()) return 0;
    for (const QString& dir : contentDirs("scenarios"))
        for (const core::ScenarioInfo& s : core::listScenarios(dir, *m_content))
            if (s.id == id) return s.races.size();
    return 0;
}

int GameServer::campaignSeats(const QString& id) const {
    if (id.isEmpty()) return 0;
    for (const QString& dir : contentDirs("campaigns")) {
        core::CampaignDef def;
        if (!core::loadCampaign(QDir(dir).filePath(id + QStringLiteral(".json")), &def, nullptr)) continue;
        core::CampaignProgress p;
        if (!m_saveDir.isEmpty()) core::loadProgress(QDir(m_saveDir).filePath("campaign_" + id + ".json"), &p);
        if (p.finished(def)) p = core::CampaignProgress();
        if (p.next >= def.scenarios.size()) return 0;
        return scenarioSeats(def.scenarios[p.next]);
    }
    return 0;
}

QJsonArray GameServer::campaignsJson() const {
    QJsonArray list;
    if (!m_content) return list;
    QList<core::CampaignDef> all;
    QStringList seen;
    for (const QString& dir : contentDirs("campaigns"))
        for (const core::CampaignDef& c : core::listCampaigns(dir))
            if (!seen.contains(c.id)) {
                seen << c.id;
                all << c;
            }
    const auto scenarioSize = [this](const QString& id, int* width, int* height) {
        for (const QJsonValue& v : m_scenarios) {
            const QJsonObject s = v.toObject();
            if (s["id"].toString() != id) continue;
            *width = s["width"].toInt();
            *height = s["height"].toInt();
            return true;
        }
        return false;
    };
    for (const core::CampaignDef& c : all) {
        core::CampaignProgress p;
        if (!m_saveDir.isEmpty()) core::loadProgress(QDir(m_saveDir).filePath("campaign_" + c.id + ".json"), &p);
        QJsonArray chapters, seats;
        int totalWidth = 0, totalHeight = 0, knownSizes = 0;
        for (const QString& s : c.scenarios) {
            QString name = s;
            for (const QJsonValue& v : m_scenarios)
                if (v.toObject()["id"].toString() == s) name = v.toObject()["name"].toString();
            chapters.append(name);
            seats.append(scenarioSeats(s));
            int width = 0, height = 0;
            if (scenarioSize(s, &width, &height)) {
                totalWidth += width;
                totalHeight += height;
                ++knownSizes;
            }
        }
        const int averageWidth = knownSizes ? (totalWidth + knownSizes / 2) / knownSizes : 0;
        const int averageHeight = knownSizes ? (totalHeight + knownSizes / 2) / knownSizes : 0;
        QJsonObject obj{{"id", c.id}, {"name", c.name}, {"description", c.description},
                        {"chapters", chapters}, {"chapterIds", QJsonArray::fromStringList(c.scenarios)},
                        {"seats", seats}, {"next", p.next},
                        {"averageWidth", averageWidth}, {"averageHeight", averageHeight}};
        obj.insert("playerRace", c.playerRace);
        obj.insert("carryHeroes", c.carryHeroes);
        list.append(obj);
    }
    return list;
}

bool GameServer::setTls(const QString& certPath, const QString& keyPath, QString* error) {
    QFile certFile(certPath);
    QFile keyFile(keyPath);
    if (!certFile.open(QIODevice::ReadOnly) || !keyFile.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("cannot read the TLS certificate or key (%1 / %2)").arg(certPath, keyPath);
        return false;
    }
    const QSslCertificate cert(&certFile, QSsl::Pem);
    QSslKey key(&keyFile, QSsl::Rsa, QSsl::Pem);
    if (key.isNull()) {  // our own certificates use a faster EC key; RSA ones are fine too
        keyFile.seek(0);
        key = QSslKey(&keyFile, QSsl::Ec, QSsl::Pem);
    }
    if (cert.isNull() || key.isNull()) {
        if (error) *error = QStringLiteral("the TLS certificate or key is not valid PEM");
        return false;
    }
    QSslConfiguration config = QSslConfiguration::defaultConfiguration();
    config.setLocalCertificate(cert);
    config.setPrivateKey(key);
    config.setPeerVerifyMode(QSslSocket::VerifyNone);  // clients are players, not certificates
    config.setProtocol(QSsl::TlsV1_2OrLater);
    m_tlsConfig = config;
    m_tls = true;
    return true;
}

bool GameServer::setAllowedGameTokens(const QStringList& tokens, QString* error) {
    QSet<QString> hashes;
    for (const QString& typed : tokens) {
        const QString token = net::normalizeGameToken(typed);
        if (token.isEmpty()) {
            if (error) *error = QStringLiteral("an allowed game token is empty");
            return false;
        }
        if (!net::looksLikeGameToken(token)) {
            if (error) *error = QStringLiteral("'%1' is not a game token (64 hex digits)").arg(typed);
            return false;
        }
        hashes.insert(net::hashGameToken(token));
    }
    m_allowedTokenHashes = hashes;
    return true;
}

bool GameServer::start(quint16 port) {
    QTcpServer* listener = &m_server;
    if (m_tls) {
        m_sslServer = std::make_unique<QSslServer>(this);
        m_sslServer->setSslConfiguration(m_tlsConfig);
        // QSslServer puts a socket in the pending queue only when its handshake is done,
        // and says so with pendingConnectionAvailable (not newConnection).
        connect(m_sslServer.get(), &QTcpServer::pendingConnectionAvailable, this, &GameServer::onNewConnection);
        listener = m_sslServer.get();
    }
    if (!listener->listen(QHostAddress::Any, port)) {
        qCCritical(lcKotServer) << "Cannot listen on port" << port << ":" << listener->errorString();
        return false;
    }
    qCInfo(lcKotServer) << "Listening on port" << listener->serverPort() << (m_tls ? "(TLS)" : "(plain)");
    return true;
}

quint16 GameServer::port() const {
    return m_sslServer ? m_sslServer->serverPort() : m_server.serverPort();
}

void GameServer::onNewConnection() {
    QTcpServer* listener = m_sslServer ? m_sslServer.get() : &m_server;
    while (listener->hasPendingConnections()) {
        auto* connection = new net::Connection(listener->nextPendingConnection(), this);
        Client client;
        client.id = m_nextClientId++;
        client.connection = connection;
        m_clients.insert(client.id, client);
        const int id = client.id;
        qCInfo(lcKotServer) << "Connection" << id << "from" << connection->peerDescription();

        connect(connection, &net::Connection::messageReceived, this,
                [this, id](const Message& m) { onMessage(id, m); });
        connect(connection, &net::Connection::protocolError, this, [this, id](const QString& why) {
            qCWarning(lcKotServer) << "Client" << id << "broke the protocol:" << why;
            if (m_clients.contains(id)) sendError(m_clients[id], "protocol_error", why, 0);
        });
        connect(connection, &net::Connection::disconnected, this, [this, id]() { removeClient(id); });
    }
}

void GameServer::removeClient(int clientId) {
    const auto it = m_clients.find(clientId);
    if (it == m_clients.end()) return;
    net::Connection* connection = it->connection;
    const bool wasMember = m_lobby.hasMember(clientId);
    m_clients.erase(it);
    connection->deleteLater();
    qCInfo(lcKotServer) << "Client" << clientId << "left - clients:" << m_clients.size();
    if (m_session && m_session->active()) {
        m_session->clientLeft(clientId);  // his player is played by the passive AI from now on
        m_lobby.removeMember(clientId);
        sendGameStates();
    } else if (wasMember) {
        m_lobby.removeMember(clientId);
        broadcastLobby();
    }
    emit clientCountChanged(clientCount());
}

void GameServer::sendError(Client& client, const QString& code, const QString& text, int replyTo) {
    Message m;
    m.type = net::msg::error;
    m.body.insert("code", code);
    m.body.insert("message", text);
    if (replyTo > 0) m.body.insert("replyTo", replyTo);
    client.connection->send(m);
}

void GameServer::broadcastLobby() {
    Message m;
    m.type = net::msg::lobbyState;
    m.body = m_lobby.state().toJson();
    for (Client& c : m_clients) {
        if (c.greeted) c.connection->send(m);
    }
}

void GameServer::onMessage(int clientId, const Message& message) {
    const auto it = m_clients.find(clientId);
    if (it == m_clients.end()) return;
    Client& client = it.value();
    if (!client.greeted) {
        if (message.type != net::msg::hello) {
            sendError(client, "expected_hello", "the first message must be hello", message.seq);
            client.connection->close();
            return;
        }
        handleHello(client, message);
        return;
    }
    handleLobbyMessage(client, message);
}

void GameServer::handleHello(Client& client, const Message& message) {
    const int protocol = message.body.value("protocol").toInt(-1);
    if (protocol != net::kProtocolVersion) {
        sendError(client, "protocol_mismatch",
                  QStringLiteral("this server speaks protocol %1, you sent %2")
                      .arg(net::kProtocolVersion).arg(protocol),
                  message.seq);
        client.connection->close();
        return;
    }
    // Game messages carry content ids as numbers: the client needs the same game data.
    if (m_content && message.body.value("content").toString() != m_content->checksum()) {
        sendError(client, "content_mismatch",
                  QStringLiteral("the server has other game data (content %1, yours %2): use the same game version and data")
                      .arg(m_content->checksum(), message.body.value("content").toString()),
                  message.seq);
        client.connection->close();
        return;
    }
    QString name = message.body.value("name").toString().trimmed();
    if (name.isEmpty()) name = QStringLiteral("Player %1").arg(client.id);
    name = name.left(24);
    client.greeted = true;
    m_lobby.addMember(client.id, name);

    Message welcome;
    welcome.type = net::msg::welcome;
    welcome.seq = message.seq;
    welcome.body.insert("protocol", net::kProtocolVersion);
    welcome.body.insert("serverVersion", QString::fromLatin1(core::versionText()));
    welcome.body.insert("clientId", client.id);
    welcome.body.insert("races", QJsonArray::fromStringList(m_races));
    welcome.body.insert("aiProfiles", QJsonArray::fromStringList(m_aiProfiles));
    welcome.body.insert("scenarios", m_scenarios);
    welcome.body.insert("campaigns", campaignsJson());
    // Coming back to a running game: the seats whose game token his client kept are
    // his again (games played at different times); else he chooses a free one.
    QList<core::PlayerId> own;
    // Only the hash of his token is kept (with his seats, in the game and its saves).
    client.tokenHash = net::hashGameToken(message.body.value("gameToken").toString());
    if (!m_allowedTokenHashes.isEmpty() && !m_allowedTokenHashes.contains(client.tokenHash)) {
        sendError(client, "not_allowed", "this server only lets in players with a known game token", message.seq);
        client.connection->close();
        return;
    }
    if (m_session && m_session->active()) {
        own = m_session->seatsFor(client.tokenHash, true);
        if (own.isEmpty()) welcome.body.insert("freePlayers", freePlayersJson(client));
    }
    client.connection->send(welcome);
    broadcastLobby();
    emit clientCountChanged(clientCount());
    if (!own.isEmpty()) {
        QString error;
        for (const core::PlayerId p : own)
            if (m_session->joinPlayer(client.id, p, client.tokenHash, &error)) qCInfo(lcKotServer) << name << "is back as player" << p.value();
        sendGameStarted(client);
        sendGameStates();
    }
}

void GameServer::handleLobbyMessage(Client& client, const Message& message) {
    const int id = client.id;
    LobbyResult result = LobbyResult::success();
    bool startRequested = false;

    if (message.type == net::msg::ping) {
        Message pong;
        pong.type = net::msg::pong;
        pong.seq = message.seq;
        client.connection->send(pong);
        return;
    } else if (message.type == net::msg::claimSlot) {
        result = m_lobby.claimSlot(id, message.body.value("slot").toInt(-1));
    } else if (message.type == net::msg::releaseSlot) {
        result = m_lobby.releaseSlot(id);
    } else if (message.type == net::msg::setSlot) {
        QJsonObject patch = message.body;
        const int slot = patch.take("slot").toInt(-1);
        result = m_lobby.editSlot(id, slot, patch);
    } else if (message.type == net::msg::setReady) {
        result = m_lobby.setReady(id, message.body.value("ready").toBool(false));
    } else if (message.type == net::msg::setSettings) {
        result = m_lobby.setSettings(id, message.body);
        // A campaign is a one-human game: size the seats for its current chapter and
        // let the AI fill the rest. Going back to a map restores ordinary open slots.
        if (result.ok && message.body.contains("campaign")) {
            const QString campaign = message.body.value("campaign").toString();
            result = campaign.isEmpty() ? m_lobby.setMapSlots()
                                        : m_lobby.setCampaignSeats(campaignSeats(campaign));
        }
    } else if (handleSaveOrJoin(client, message)) {
        return;
    } else if (message.type == net::msg::startGame) {
        if (m_session && m_session->active())
            result = LobbyResult::failure("game_running", "a game is already running");
        else
            result = m_lobby.start(id);
        startRequested = result.ok;
    } else if (message.type == net::msg::abandonGame) {
        if (!m_session || !m_session->active())
            sendError(client, "no_game", "there is no game to leave", message.seq);
        else if (id != m_lobby.hostId())
            sendError(client, "not_host", "only the host can leave the game and reset the lobby", message.seq);
        else
            abandonGame(message.seq);
        return;  // abandonGame() tells every client to go back to setup
    } else if (message.type == net::msg::continueCampaign) {
        continueCampaign(id, message);
        return;
    } else if (message.type == net::msg::restartCampaign) {
        restartCampaign(id, message);
        return;
    } else if (m_session && m_session->active()) {
        const qint64 started = net::timing::now();
        const CommandResult command = m_session->handle(id, message);
        if (!command.ok) {
            sendError(client, command.code, command.message, message.seq);
            return;
        }
        Message reply;
        reply.type = net::msg::commandResult;
        reply.body.insert("replyTo", message.seq);
        reply.body.insert("info", command.info);
        {
            const net::timing::Scope t("send");
            client.connection->send(reply);
        }
        sendGameStates();
        {
            const net::timing::Scope t("autosave");
            autosave();
        }
        net::timing::serverDone(message.type, net::timing::now() - started);
        return;
    } else {
        result = LobbyResult::failure("unknown_message", "unknown message type '" + message.type + "'");
    }

    if (!result.ok) {
        sendError(client, result.code, result.message, message.seq);
        return;
    }
    if (startRequested) {
        startGame();
        return;
    }
    if (message.type == net::msg::setSettings && message.body.contains("campaign")) sendContentLists();
    broadcastLobby();
}

void GameServer::sendContentLists() {
    Message lists;
    lists.type = net::msg::contentLists;
    lists.body.insert("scenarios", m_scenarios);
    lists.body.insert("campaigns", campaignsJson());
    for (Client& c : m_clients)
        if (c.greeted) c.connection->send(lists);
}

void GameServer::startGame() {
    if (m_content) {
        auto session = std::make_unique<GameSession>(*m_content);
        session->setCampaignDir(m_saveDir);
        QString error;
        if (!session->start(m_lobby.state(), &error)) {
            m_lobby.cancelStart();
            const auto host = m_clients.find(m_lobby.hostId());
            if (host != m_clients.end()) sendError(host.value(), "cannot_start", error, 0);
            broadcastLobby();
            return;
        }
        m_session = std::move(session);
    }
    broadcastLobby();
    Message starting;
    starting.type = net::msg::gameStarting;
    starting.body = m_lobby.state().toJson();
    for (Client& c : m_clients) {
        if (c.greeted) c.connection->send(starting);
    }
    if (m_session) {
        for (Client& c : m_clients) {
            if (!c.greeted || !m_session->playerOfClient(c.id).isValid()) continue;
            m_session->bindSeats(c.id, c.tokenHash);  // his seats are his from now on
            sendGameStarted(c);
        }
        m_lastAutosaveDay = m_session->state().day();  // day 1 is the start itself
        m_gameStamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
        saveCampaignStart();
    }
    emit gameStartRequested(m_lobby.state());
}

void GameServer::abandonGame(int replyTo) {
    // No save: the game is gone. Campaign progress saved at its start stays as it is.
    m_session.reset();
    m_lastAutosaveDay = 0;
    m_gameStamp.clear();
    m_lobby.reset();

    const auto host = m_clients.find(m_lobby.hostId());
    if (host != m_clients.end()) {
        Message reply;
        reply.type = net::msg::commandResult;
        reply.body.insert("replyTo", replyTo);
        QJsonObject info;
        info.insert("abandoned", true);
        reply.body.insert("info", info);
        host->connection->send(reply);
    }
    broadcastLobby();
    Message gone;
    gone.type = net::msg::gameAbandoned;
    for (Client& c : m_clients) {
        if (c.greeted) c.connection->send(gone);
    }
    qCInfo(lcKotServer) << "The host abandoned the game; everyone is back in the lobby";
}

void GameServer::continueCampaign(int clientId, const net::Message& request) {
    Client& client = m_clients[clientId];
    if (!m_session || !m_session->active()) {
        sendError(client, "no_game", "there is no game to continue", request.seq);
        return;
    }
    if (clientId != m_lobby.hostId()) {
        sendError(client, "not_host", "only the host can start the next chapter", request.seq);
        return;
    }
    const QString campaign = m_session->campaignId();
    if (campaign.isEmpty()) {
        sendError(client, "no_campaign", "this game is not a campaign", request.seq);
        return;
    }
    if (!m_session->gameOver()) {
        sendError(client, "game_not_over", "finish this chapter first", request.seq);
        return;
    }
    m_session->recordCampaignResult();  // safe to call again: it remembers having saved
    if (!m_session->campaignWon()) {
        sendError(client, "chapter_not_won", "a lost chapter must be tried again", request.seq);
        return;
    }

    core::CampaignDef def;
    if (!core::loadCampaign(m_session->contentFile("campaigns", campaign), &def, nullptr)) {
        sendError(client, "failed", "the campaign cannot be loaded", request.seq);
        return;
    }
    core::CampaignProgress progress;
    const QString path = QDir(m_saveDir).filePath("campaign_" + campaign + ".json");
    if (!core::loadProgress(path, &progress) || progress.campaign != campaign ||
        progress.next <= m_session->campaignChapter()) {
        sendError(client, "chapter_not_won", "there is no saved progress for this chapter", request.seq);
        return;
    }
    if (progress.next >= def.scenarios.size()) {
        sendError(client, "campaign_complete", "the campaign is already won", request.seq);
        return;
    }

    // The lobby keeps the campaign choice: just widen it for the next chapter's seats
    // and start again. Everyone gets a fresh game_started with the same seats they hold.
    m_lobby.cancelStart();
    LobbyResult result = m_lobby.setSettings(clientId, {{"campaign", campaign}});
    if (result.ok) result = m_lobby.setCampaignSeats(campaignSeats(campaign));
    if (result.ok) result = m_lobby.start(clientId);
    if (!result.ok) {
        sendError(client, result.code, result.message, request.seq);
        return;
    }

    reply(client, request, {{"campaign", campaign}, {"chapter", progress.next + 1}});
    qCInfo(lcKotServer) << "Continuing" << campaign << "at chapter" << progress.next + 1;
    startGame();
}

void GameServer::restartCampaign(int clientId, const net::Message& request) {
    Client& client = m_clients[clientId];
    if (m_lobby.state().started && (!m_session || !m_session->active())) {
        m_lobby.reset();
        broadcastLobby();
    }
    if (m_session && m_session->active()) {
        sendError(client, "game_running", "finish or leave this game first", request.seq);
        return;
    }
    if (clientId != m_lobby.hostId()) {
        sendError(client, "not_host", "only the host can start a campaign", request.seq);
        return;
    }
    const QString campaign = request.body.value("campaign").toString();
    if (campaign.isEmpty() || !m_lobby.hasCampaign(campaign)) {
        sendError(client, "unknown_campaign", "there is no such campaign", request.seq);
        return;
    }
    if (!m_saveDir.isEmpty()) {
        const QString path = QDir(m_saveDir).filePath("campaign_" + campaign + ".json");
        if (QFile::exists(path) && !QFile::remove(path)) {
            sendError(client, "failed", "the saved campaign progress could not be cleared", request.seq);
            return;
        }
    }
    LobbyResult result = m_lobby.setSettings(clientId, {{"campaign", campaign}});
    if (result.ok) result = m_lobby.setCampaignSeats(campaignSeats(campaign));
    if (!result.ok) {
        sendError(client, result.code, result.message, request.seq);
        return;
    }
    reply(client, request, {{"campaign", campaign}, {"chapter", 1}});
    sendContentLists();
    broadcastLobby();
    qCInfo(lcKotServer) << "Restarting" << campaign << "at chapter 1";
}

void GameServer::autosave() {
    if (!m_session || !m_session->active() || m_session->battleRunning() || m_saveDir.isEmpty()) return;
    const int day = m_session->state().day();
    const int keep = m_lobby.state().settings.autosaves;
    if (day <= m_lastAutosaveDay || keep <= 0) return;
    m_lastAutosaveDay = day;
    QString error;
    // The game's start time in the name: autosaves of different games never mix.
    if (m_gameStamp.isEmpty()) m_gameStamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    const QString name = QStringLiteral("autosave_%1_day%2").arg(m_gameStamp).arg(day, 4, 10, QLatin1Char('0'));
    const QString path = savePath(name, &error);
    if (path.isEmpty() || !writeSave(path, &error)) {
        qCWarning(lcKotServer) << "Autosave failed:" << error;
        return;
    }
    // Keep the `keep` most recently written autosaves (of any game); older ones go.
    QFileInfoList all = QDir(m_saveDir).entryInfoList({QStringLiteral("autosave_*.json")}, QDir::Files);
    std::sort(all.begin(), all.end(), [](const QFileInfo& a, const QFileInfo& b) {
        if (a.lastModified() != b.lastModified()) return a.lastModified() < b.lastModified();
        return a.fileName() < b.fileName();
    });
    while (all.size() > keep) QFile::remove(all.takeFirst().filePath());
}

void GameServer::saveCampaignStart() {
    if (!m_session || m_session->campaignId().isEmpty() || m_saveDir.isEmpty()) return;
    QString error;
    const QString name = QStringLiteral("campaign_%1_chapter%2_start").arg(m_session->campaignId()).arg(m_session->campaignChapter() + 1);
    const QString path = savePath(name.left(40), &error);
    if (path.isEmpty() || !writeSave(path, &error)) qCWarning(lcKotServer) << "Campaign save failed:" << error;
}

bool GameServer::loadSaveFile(const QString& path, QString* error) {
    core::GameState state;
    QStringList errors;
    if (!m_content || !core::GameState::loadFromFile(path, *m_content, &state, &errors)) {
        if (error) *error = QStringLiteral("this saved game cannot be loaded: ") + errors.join("; ");
        return false;
    }
    m_session = std::make_unique<GameSession>(*m_content);
    m_session->setCampaignDir(m_saveDir);
    m_session->startFromState(std::move(state));
    m_lastAutosaveDay = m_session->state().day();
    m_gameStamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    qCInfo(lcKotServer) << "Loaded the game" << path;
    // Who has a code for a seat gets it back; the others choose a free one.
    QList<int> back;
    for (Client& c : m_clients) {
        if (!c.greeted) continue;
        QString why;
        for (const core::PlayerId p : m_session->seatsFor(c.tokenHash, true))
            if (m_session->joinPlayer(c.id, p, c.tokenHash, &why)) back << c.id;
    }
    for (Client& c : m_clients) {
        if (!c.greeted) continue;
        if (back.contains(c.id)) {
            sendGameStarted(c);
            continue;
        }
        Message loaded;
        loaded.type = net::msg::gameLoaded;
        loaded.body.insert("freePlayers", freePlayersJson(c));
        c.connection->send(loaded);
    }
    if (!back.isEmpty()) sendGameStates();
    return true;
}

bool GameServer::resumeNewestSave(QString* error) {
    if (m_saveDir.isEmpty()) {
        if (error) *error = QStringLiteral("no save folder");
        return false;
    }
    for (const QFileInfo& f : QDir(m_saveDir).entryInfoList({QStringLiteral("*.json")}, QDir::Files, QDir::Time)) {
        if (f.completeBaseName().startsWith("campaign_") && !f.completeBaseName().contains("_chapter")) continue;  // progress
        QString why;
        if (loadSaveFile(f.filePath(), &why)) return true;
        qCWarning(lcKotServer) << "Cannot resume" << f.fileName() << why;
    }
    if (error) *error = QStringLiteral("no saved game here loads");
    return false;
}

bool GameServer::writeSave(const QString& path, QString* error) {
    const QByteArray bytes = m_session->state().saveBytes(*m_content);
    if (m_saveLimitBytes > 0) {
        if (bytes.size() > m_saveLimitBytes) {
            if (error) *error = QStringLiteral("the save (%1 KB) is bigger than the server's whole save space (%2 KB)")
                                    .arg(bytes.size() / 1024).arg(m_saveLimitBytes / 1024);
            return false;
        }
        // Everything in the save folder counts (generated maps too); only saved games
        // are removed, oldest first.
        qint64 used = 0;
        QFileInfoList games;
        for (QDirIterator it(m_saveDir, QDir::Files, QDirIterator::Subdirectories); it.hasNext();) {
            const QFileInfo f(it.next());
            if (f.absoluteFilePath() == QFileInfo(path).absoluteFilePath()) continue;  // replaced by the new one
            used += f.size();
            const bool progress = f.completeBaseName().startsWith("campaign_") && !f.completeBaseName().contains("_chapter");
            if (f.absolutePath() == QDir(m_saveDir).absolutePath() && f.suffix() == QLatin1String("json") && !progress) games << f;
        }
        std::sort(games.begin(), games.end(), [](const QFileInfo& a, const QFileInfo& b) {
            if (a.lastModified() != b.lastModified()) return a.lastModified() < b.lastModified();
            return a.fileName() < b.fileName();
        });
        while (used + bytes.size() > m_saveLimitBytes && !games.isEmpty()) {
            const QFileInfo oldest = games.takeFirst();
            if (QFile::remove(oldest.filePath())) {
                used -= oldest.size();
                qCInfo(lcKotServer) << "Save space full: removed the oldest save" << oldest.fileName();
            }
        }
        if (used + bytes.size() > m_saveLimitBytes) {
            if (error) *error = QStringLiteral("the server's save space is full (%1 of %2 KB)").arg(used / 1024).arg(m_saveLimitBytes / 1024);
            return false;
        }
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        if (error) *error = file.errorString();
        return false;
    }
    return true;
}

void GameServer::sendGameStates() {
    if (!m_session) return;
    for (Client& c : m_clients) {
        const core::PlayerId p = m_session->playerOfClient(c.id);
        if (!c.greeted || !p.isValid()) continue;
        Message state;
        state.type = net::msg::gameState;
        {
            const net::timing::Scope t("view");
            state.body = m_session->viewFor(p);
        }
        const net::timing::Scope t("send");
        c.connection->send(state);
    }
}

void GameServer::sendGameStarted(Client& c) {
    const core::PlayerId p = m_session->playerOfClient(c.id);
    Message started;
    started.type = net::msg::gameStarted;
    started.body.insert("you", m_session->youInfo(p));
    started.body.insert("view", m_session->viewFor(p));
    c.connection->send(started);
}

void GameServer::reply(Client& client, const Message& request, const QJsonObject& info) {
    Message m;
    m.type = net::msg::commandResult;
    m.body.insert("replyTo", request.seq);
    m.body.insert("info", info);
    client.connection->send(m);
}

QJsonArray GameServer::freePlayersJson(const Client& client) const {
    QJsonArray list;
    if (!m_session) return list;
    for (const core::PlayerId p : m_session->seatsFor(client.tokenHash, false)) {
        const core::Player* player = m_session->state().player(p);
        list.append(QJsonObject{{"id", static_cast<int>(p.value())}, {"name", player ? player->name : QString()}});
    }
    return list;
}

QString GameServer::savePath(const QString& name, QString* error) const {
    static const QRegularExpression valid(QStringLiteral("^[A-Za-z0-9_-]{1,40}$"));
    if (!valid.match(name).hasMatch()) {
        *error = QStringLiteral("a save name has 1-40 letters, digits, '_' or '-'");
        return {};
    }
    if (m_saveDir.isEmpty() || !QDir().mkpath(m_saveDir)) {
        *error = QStringLiteral("the server has no folder for saved games");
        return {};
    }
    return QDir(m_saveDir).filePath(name + QStringLiteral(".json"));
}

void GameServer::generateContent(Client& client, const Message& message) {
    const QJsonObject b = message.body;
    QString error;
    const QString kind = b.value("kind").toString("scenario");
    const QString id = b.value("id").toString();
    if (!m_content || m_saveDir.isEmpty()) {
        sendError(client, "failed", "this server cannot make maps", message.seq);
        return;
    }
    if (!core::validGeneratedId(id)) {
        sendError(client, "failed", "a name has 1-40 letters, digits, '_' or '-'", message.seq);
        return;
    }
    const QString scenarioDir = QDir(m_saveDir).filePath("scenarios"), campaignDir = QDir(m_saveDir).filePath("campaigns");
    if (kind == "campaign") {
        core::CampaignGenParams p;
        p.id = id;
        p.name = b.value("name").toString(id);
        p.chapters = b.value("chapters").toInt(3);
        p.playerRace = b.value("race").toString("random");
        p.startSize = b.value("size").toInt(48);
        p.seed = static_cast<quint64>(b.value("seed").toDouble(1));
        p.carryHeroes = b.value("carryHeroes").toInt(1);
        p.maxLevel = b.value("carryMaxLevel").toInt(0);
        p.islands = b.value("islands").toBool(false);
        if (!core::generateCampaign(*m_content, p, scenarioDir, campaignDir, &error)) {
            sendError(client, "failed", error, message.seq);
            return;
        }
    } else {
        core::ScenarioGenParams p;
        p.id = id;
        p.width = b.value("width").toInt(64);
        p.height = b.value("height").toInt(p.width);
        p.seed = static_cast<quint64>(b.value("seed").toDouble(1));
        for (const QJsonValue& r : b.value("races").toArray()) p.races << r.toString();
        p.islands = b.value("islands").toBool(false);
        p.seaLevel = b.value("seaLevel").toDouble(p.seaLevel);
        p.mountains = b.value("mountains").toDouble(p.mountains);
        p.rivers = b.value("rivers").toInt(-1);
        p.roads = b.value("roads").toBool(true);
        p.monsterPercent = b.value("monsterPercent").toInt(100);
        p.victory = b.value("victory").toString("conquest");
        p.victoryAmount = b.value("victoryAmount").toInt(0);
        p.monster = b.value("monster").toString(p.monster);
        p.artifact = b.value("artifact").toString(p.artifact);
        core::GameState gs;
        if (!core::generateScenario(*m_content, p, &gs, &error) || !QDir().mkpath(scenarioDir) ||
            !core::saveScenario(QDir(scenarioDir).filePath(id + ".json"), id, b.value("name").toString(id),
                                b.value("description").toString(QStringLiteral("A random map, %1x%2, %3 players.")
                                                                    .arg(p.width).arg(p.height).arg(p.races.size())),
                                gs, *m_content, &error)) {
            sendError(client, "failed", error.isEmpty() ? QStringLiteral("cannot write the scenario") : error, message.seq);
            return;
        }
    }
    refreshContentLists();
    reply(client, message, {{"id", id}, {"kind", kind}});
    sendContentLists();
}

bool GameServer::handleSaveOrJoin(Client& client, const Message& message) {
    const bool running = m_session && m_session->active();
    QString error;
    if (message.type == net::msg::saveGame) {
        if (!running || !m_session->playerOfClient(client.id).isValid()) {
            sendError(client, "no_game", "you are not playing a game", message.seq);
            return true;
        }
        if (m_session->battleRunning()) {
            sendError(client, "battle_in_progress", "finish the battle before saving", message.seq);
            return true;
        }
        const QString name = message.body.value("name").toString();
        const QString path = savePath(name, &error);
        // Any player may save (with players coming at different times the host may be
        // away; the save space limit keeps the disk safe), but only the host may replace
        // an existing save.
        if (!path.isEmpty() && QFile::exists(path) && m_lobby.hostId() != client.id) {
            sendError(client, "save_exists", QStringLiteral("there is already a save called '%1'; only the host can replace it").arg(name), message.seq);
            return true;
        }
        if (path.isEmpty() || !writeSave(path, &error)) {
            sendError(client, "failed", error, message.seq);
            return true;
        }
        qCInfo(lcKotServer) << "Saved the game to" << path;
        reply(client, message, {{"name", name}});
        return true;
    }
    if (message.type == net::msg::listSaves) {
        // Newest first, with what the load list shows and whether each one loads.
        QStringList names;
        QJsonArray games;
        if (!m_saveDir.isEmpty()) {
            for (const QFileInfo& f : QDir(m_saveDir).entryInfoList({"*.json"}, QDir::Files, QDir::Time)) {
                // campaign_<id>.json holds campaign progress, not a game.
                if (f.completeBaseName().startsWith("campaign_") && !f.completeBaseName().contains("_chapter")) continue;
                names << f.completeBaseName();
                if (!m_content) continue;
                const core::SaveInfo s = core::inspectSave(f.filePath(), *m_content);
                static const char* status[] = {"ok", "incompatible"};
                games.append(QJsonObject{{"name", s.name}, {"gameVersion", s.gameVersion}, {"savedAt", s.savedAt},
                                         {"formatVersion", s.formatVersion}, {"day", s.day},
                                         {"players", QJsonArray::fromStringList(s.players)},
                                         {"mapWidth", s.mapWidth}, {"mapHeight", s.mapHeight},
                                         {"status", status[int(s.status)]},
                                         {"problems", QJsonArray::fromStringList(s.problems)}});
            }
        }
        reply(client, message, {{"saves", QJsonArray::fromStringList(names)}, {"games", games}});
        return true;
    }
    if (message.type == net::msg::generateMap) {
        if (running) {
            sendError(client, "game_running", "a game is already running", message.seq);
            return true;
        }
        if (m_lobby.hostId() != client.id) {
            sendError(client, "not_host", "only the host can make maps", message.seq);
            return true;
        }
        generateContent(client, message);
        return true;
    }
    if (message.type == net::msg::loadGame) {
        // The host may replace a running game (the in-game Game menu, Ctrl+L):
        // loadSaveFile() swaps the session and sends everyone their new seats.
        if (m_lobby.hostId() != client.id) {
            sendError(client, "not_host", "only the host can load a game", message.seq);
            return true;
        }
        if (!m_content) {
            sendError(client, "failed", "this server cannot run games", message.seq);
            return true;
        }
        const QString path = savePath(message.body.value("name").toString(), &error);
        if (path.isEmpty() || !loadSaveFile(path, &error)) {
            sendError(client, "incompatible_save", error, message.seq);
            return true;
        }
        reply(client, message, {{"name", message.body.value("name").toString()}});
        return true;
    }
    if (message.type == net::msg::joinGame) {
        if (!running) {
            sendError(client, "no_game", "no game is running", message.seq);
            return true;
        }
        const core::PlayerId player(static_cast<quint32>(message.body.value("player").toInt()));
        if (!m_session->joinPlayer(client.id, player, client.tokenHash, &error)) {
            sendError(client, "failed", error, message.seq);
            return true;
        }
        reply(client, message, {{"player", static_cast<int>(player.value())}});
        sendGameStarted(client);
        sendGameStates();
        return true;
    }
    return false;
}

}  // namespace kot::server

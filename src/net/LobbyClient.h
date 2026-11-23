#pragma once

#include <QJsonArray>
#include <QObject>
#include <QStringList>

#include "net/Connection.h"
#include "net/LobbyTypes.h"
#include "net/Protocol.h"

namespace kot::net {

// Client side of the lobby: connects, says hello, keeps the latest lobby state and
// offers one function per request. Results arrive as signals.
class LobbyClient : public QObject {
    Q_OBJECT
public:
    explicit LobbyClient(QObject* parent = nullptr);
    // The checksum of this program's game data (ContentRegistry::checksum), sent in the
    // hello: game messages carry content ids as numbers, so both sides need the same data.
    void setContentChecksum(const QString& checksum) { m_contentChecksum = checksum; }
    // This client's game token for this server: a long random secret (made once per
    // server and kept by the window, or typed in on another computer). Sent in the
    // hello; the server keeps only its hash with the seats you play, so you get them
    // back when you come again (and nobody else does).
    void setGameToken(const QString& token) { m_gameToken = token; }
    const QString& gameToken() const { return m_gameToken; }

    // `tls` encrypts the connection (the server must have been started with --tls).
    void connectToServer(const QString& host, quint16 port, const QString& playerName, bool tls = false);
    void disconnectFromServer();
    bool isConnected() const { return m_welcomed; }

    int clientId() const { return m_clientId; }
    bool isHost() const;
    const LobbyState& lobby() const { return m_lobby; }
    const QStringList& races() const { return m_races; }
    const QString& serverVersion() const { return m_serverVersion; }  // from the welcome
    const QStringList& aiProfiles() const { return m_aiProfiles; }
    // Scenarios the server offers: [{id, name, description, width, height, races}].
    const QJsonArray& scenarios() const { return m_scenarios; }
    // Campaigns: [{id, name, description, chapters (names), chapterIds, next}].
    const QJsonArray& campaigns() const { return m_campaigns; }

    // Each returns the sequence number of the request (an error reply names it).
    int claimSlot(int slot);
    int releaseSlot();
    int setSlot(int slot, const QJsonObject& patch);  // e.g. {"race": "humans", "team": 2}
    int setReady(bool ready);
    int setSettings(const QJsonObject& patch);
    int startGame();
    int ping();
    // Any game command, e.g. sendCommand(msg::moveHero, {{"hero", 5}, {"x", 3}, {"y", 4}}).
    int sendCommand(const QString& type, const QJsonObject& body = {});
    // Saved games and taking over a player of a running game (results: commandResult / errorReceived).
    int saveGame(const QString& name) { return send(msg::saveGame, {{"name", name}}); }
    int listSaves() { return send(msg::listSaves); }
    // Host: a random scenario or campaign (generate_map); the lists come back as content_lists.
    int generateMap(const QJsonObject& params) { return send(msg::generateMap, params); }
    int loadGame(const QString& name) { return send(msg::loadGame, {{"name", name}}); }
    int joinGame(int playerId) { return send(msg::joinGame, {{"player", playerId}}); }
    // Host only: end the running game without saving and return everyone to setup.
    int abandonGame() { return send(msg::abandonGame); }
    // Host only: after winning a campaign chapter, start the next one for everyone.
    int continueCampaign() { return send(msg::continueCampaign); }
    // Host only, in the lobby: clear this campaign's saved progress and select chapter 1.
    int restartCampaign(const QString& campaign) { return send(msg::restartCampaign, {{"campaign", campaign}}); }
    // Players of a running game nobody plays now: [{id, name}] (from welcome or game_loaded).
    const QJsonArray& freePlayers() const { return m_freePlayers; }
    // The latest view the server sent (empty before the game starts) and who we are.
    const QJsonObject& view() const { return m_view; }
    const QJsonObject& you() const { return m_you; }

signals:
    void connected();                     // handshake done
    void lobbyChanged();
    void errorReceived(const QString& code, const QString& message, int replyTo);
    void gameStarting();
    void gameStarted();                                  // first view received
    void gameStateChanged();                             // a new view received
    void gameAbandoned();                                // the host ended it: go back to setup
    void commandResult(int replyTo, const QJsonObject& info);
    // A game is running (we joined late) or was loaded: pick one of freePlayers() with joinGame().
    void playerChoiceOffered();
    void connectionFailed(const QString& reason);  // could not connect or lost the server
    void disconnected();

private:
    int send(const QString& type, const QJsonObject& body = {});
    void onMessage(const Message& message);
    void reportFailure(const QString& why);  // connectionFailed once per connection

    Connection* m_connection = nullptr;
    QString m_contentChecksum;
    QString m_gameToken;
    QString m_name;
    bool m_welcomed = false;
    bool m_failureReported = false;
    int m_clientId = 0;
    int m_nextSeq = 1;
    LobbyState m_lobby;
    QStringList m_races;
    QString m_serverVersion;
    QStringList m_aiProfiles;
    QJsonObject m_view;
    QJsonObject m_you;
    QJsonArray m_freePlayers;
    QJsonArray m_scenarios;
    QJsonArray m_campaigns;
};

}  // namespace kot::net

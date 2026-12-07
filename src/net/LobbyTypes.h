#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace kot::net {

// HotSeat: another human playing on the host's computer (same connection; the
// client hands the game over between turns).
enum class SlotKind { Open, Human, Ai, Closed, HotSeat };

QString slotKindName(SlotKind kind);
bool parseSlotKind(const QString& name, SlotKind* out);

inline constexpr int kMaxSlots = 8;
inline constexpr int kMaxTeams = 8;

// The eight default player colours, in slot order.
const QStringList& defaultPlayerColors();

// One player position in a game being set up.
struct SlotInfo {
    int index = 0;
    SlotKind kind = SlotKind::Open;
    int clientId = 0;        // the human in this slot (kind Human)
    QString name;            // player name, or AI name
    QString race;
    int team = 1;            // 1..8; slots with the same team play together
    QString color;           // "#RRGGBB", unique among occupied slots
    bool ready = false;      // AI slots are always ready
    QString aiProfile;       // kind Ai
    QString difficulty;      // kind Ai: easy / normal / hard

    bool occupied() const { return kind == SlotKind::Human || kind == SlotKind::Ai || kind == SlotKind::HotSeat; }
    bool human() const { return kind == SlotKind::Human || kind == SlotKind::HotSeat; }
    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& json, const QString& context, SlotInfo* out,
                         QStringList* errors);
};

struct LobbyMember {
    int clientId = 0;
    QString name;
    bool isHost = false;
};

struct LobbySettings {
    int mapWidth = 64;
    int mapHeight = 64;
    quint64 seed = 1;
    QString difficulty = QStringLiteral("normal");  // novice, easy, normal, hard, expert, legendary (balance.json)
    QString scenario;  // scenario id (data/scenarios), empty = a random map
    QString campaign;  // campaign id (data/campaigns): its next chapter is played
    QString mapType = QStringLiteral("continent");  // random maps: continent or islands
    int autosaves = 5;  // autosaves kept (one at the start of each day), 0 = none
    bool fogOfWar = false;  // off (the default): what you explored stays in full sight (armies too)
    bool hiddenMap = true;  // off: the whole map (land, towns, mines) is known from the start
    QString defeat = QStringLiteral("week");  // when a player is out: week, town or all (GameState::defeatRule)
    // Random maps: how many generated objects, as a percentage of the default (100).
    int neutralTownPercent = 100;
    int mapDwellingPercent = 100;
    int minePercent = 100;
    int wanderingMonsterPercent = 100;
};

// Everything a client needs to show the game setup screen.
struct LobbyState {
    QList<LobbyMember> members;
    QList<SlotInfo> slotList;
    LobbySettings settings;
    bool started = false;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& json, LobbyState* out, QStringList* errors);
};

}  // namespace kot::net

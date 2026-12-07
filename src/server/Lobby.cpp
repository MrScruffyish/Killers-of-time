#include "server/Lobby.h"

#include <QRegularExpression>
#include <algorithm>

namespace kot::server {

using net::LobbyMember;
using net::SlotInfo;
using net::SlotKind;

namespace {
const QStringList& kPalette = net::defaultPlayerColors();
const QStringList kDifficulties = {"easy", "normal", "hard"};

LobbyResult started() {
    return LobbyResult::failure("already_started", "the game has already started");
}
}  // namespace

const QStringList& Lobby::palette() { return kPalette; }

Lobby::Lobby(QStringList races, QStringList aiProfiles, int slotCount)
    : m_races(std::move(races)), m_aiProfiles(std::move(aiProfiles)) {
    if (m_races.isEmpty()) m_races << QStringLiteral("humans");
    if (m_aiProfiles.isEmpty()) m_aiProfiles << QStringLiteral("passive");
    slotCount = std::clamp(slotCount, 2, net::kMaxSlots);
    for (int i = 0; i < slotCount; ++i) m_state.slotList.append(freshSlot(i));
    m_state.settings.autosaves = m_defaultAutosaves;
}

void Lobby::setDefaultAutosaves(int count) {
    m_defaultAutosaves = std::clamp(count, 0, 100);
    m_state.settings.autosaves = m_defaultAutosaves;
}

SlotInfo Lobby::freshSlot(int index) const {
    SlotInfo s;
    s.index = index;
    s.kind = SlotKind::Open;
    s.race = m_races.first();
    s.team = index + 1;
    s.color = kPalette[index % kPalette.size()];
    return s;
}

bool Lobby::colorTaken(const QString& color, int exceptSlot) const {
    for (const SlotInfo& s : m_state.slotList) {
        if (s.index != exceptSlot && s.occupied() && s.color.compare(color, Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

QString Lobby::unusedColor(int exceptSlot) const {
    for (const QString& c : kPalette) {
        if (!colorTaken(c, exceptSlot)) return c;
    }
    return kPalette.first();
}

LobbyMember* Lobby::member(int clientId) {
    for (LobbyMember& m : m_state.members) {
        if (m.clientId == clientId) return &m;
    }
    return nullptr;
}

bool Lobby::hasMember(int clientId) const {
    return const_cast<Lobby*>(this)->member(clientId) != nullptr;
}

int Lobby::hostId() const {
    for (const LobbyMember& m : m_state.members) {
        if (m.isHost) return m.clientId;
    }
    return 0;
}

int Lobby::slotOf(int clientId) const {
    for (const SlotInfo& s : m_state.slotList) {
        if (s.kind == SlotKind::Human && s.clientId == clientId) return s.index;
    }
    return -1;
}

void Lobby::vacate(int slotIndex) {
    m_state.slotList[slotIndex] = freshSlot(slotIndex);
    if (colorTaken(m_state.slotList[slotIndex].color, slotIndex))
        m_state.slotList[slotIndex].color = unusedColor(slotIndex);
}

LobbyResult Lobby::configureSlots(int count, bool campaign) {
    if (m_state.started) return started();
    count = std::clamp(count, 2, net::kMaxSlots);
    const int host = hostId();
    const int held = host ? slotOf(host) : -1;
    SlotInfo player = held >= 0 ? m_state.slotList[held] : freshSlot(0);
    player.index = 0;
    player.kind = SlotKind::Human;
    player.clientId = host;
    player.team = 1;
    player.color = kPalette.first();
    player.ready = false;  // the host starts without ticking Ready
    if (player.name.isEmpty()) player.name = QStringLiteral("Player 1");
    QList<SlotInfo> newSlots;
    newSlots << player;
    for (int i = 1; i < count; ++i) {
        SlotInfo s = freshSlot(i);
        if (campaign) {
            s.kind = SlotKind::Ai;
            s.name = QStringLiteral("AI %1").arg(i + 1);
            s.aiProfile = m_aiProfiles.first();
            s.difficulty = QStringLiteral("normal");
            s.ready = true;
        }
        newSlots << s;
    }
    m_state.slotList = newSlots;
    return LobbyResult::success();
}

LobbyResult Lobby::addMember(int clientId, const QString& name) {
    if (hasMember(clientId)) return LobbyResult::failure("already_joined", "already in the lobby");
    LobbyMember m;
    m.clientId = clientId;
    m.name = name;
    m.isHost = m_state.members.isEmpty();
    m_state.members.append(m);
    if (!m_state.started) {
        for (const SlotInfo& s : m_state.slotList) {
            if (s.kind == SlotKind::Open) {
                claimSlot(clientId, s.index);
                break;
            }
        }
    }
    return LobbyResult::success();
}

void Lobby::removeMember(int clientId) {
    const int slot = slotOf(clientId);
    if (slot >= 0) vacate(slot);
    for (const SlotInfo& s : QList<SlotInfo>(m_state.slotList))  // his hot-seat players leave with him
        if (s.kind == SlotKind::HotSeat && s.clientId == clientId) vacate(s.index);
    const bool wasHost = (hostId() == clientId);
    m_state.members.removeIf([&](const LobbyMember& m) { return m.clientId == clientId; });
    if (wasHost && !m_state.members.isEmpty()) m_state.members.first().isHost = true;
}

void Lobby::reset() {
    // Members stay connected (and keep their host); only the game setup is thrown away.
    const QList<LobbyMember> members = m_state.members;
    m_state = net::LobbyState();
    m_state.members = members;
    m_state.settings.autosaves = m_defaultAutosaves;
    for (int i = 0; i < 4; ++i) m_state.slotList.append(freshSlot(i));
    for (const LobbyMember& m : members) {
        for (const SlotInfo& s : m_state.slotList) {
            if (s.kind == SlotKind::Open) {
                claimSlot(m.clientId, s.index);
                break;
            }
        }
    }
}

LobbyResult Lobby::claimSlot(int clientId, int slot) {
    LobbyMember* m = member(clientId);
    if (!m) return LobbyResult::failure("unknown_client", "not in the lobby");
    if (m_state.started) return started();
    if (slot < 0 || slot >= m_state.slotList.size())
        return LobbyResult::failure("no_such_slot", "there is no such slot");
    SlotInfo& target = m_state.slotList[slot];
    if (target.kind == SlotKind::Closed) return LobbyResult::failure("slot_closed", "that slot is closed");
    if (target.kind != SlotKind::Open) return LobbyResult::failure("slot_taken", "that slot is taken");

    const int old = slotOf(clientId);
    if (old >= 0) vacate(old);
    target.kind = SlotKind::Human;
    target.clientId = clientId;
    target.name = m->name;
    target.ready = false;
    target.aiProfile.clear();
    target.difficulty.clear();
    if (colorTaken(target.color, slot)) target.color = unusedColor(slot);
    return LobbyResult::success();
}

LobbyResult Lobby::releaseSlot(int clientId) {
    if (!hasMember(clientId)) return LobbyResult::failure("unknown_client", "not in the lobby");
    if (m_state.started) return started();
    const int slot = slotOf(clientId);
    if (slot < 0) return LobbyResult::failure("no_slot", "you hold no slot");
    vacate(slot);
    return LobbyResult::success();
}

LobbyResult Lobby::editSlot(int actorId, int slot, const QJsonObject& patch) {
    LobbyMember* actor = member(actorId);
    if (!actor) return LobbyResult::failure("unknown_client", "not in the lobby");
    if (m_state.started) return started();
    if (slot < 0 || slot >= m_state.slotList.size())
        return LobbyResult::failure("no_such_slot", "there is no such slot");
    const bool host = actor->isHost;
    SlotInfo& current = m_state.slotList[slot];
    if (!host && !(current.kind == SlotKind::Human && current.clientId == actorId))
        return LobbyResult::failure("not_your_slot", "you can only change your own slot");

    SlotInfo s = current;  // work on a copy, apply only if everything is valid
    bool kicked = false;
    for (auto it = patch.begin(); it != patch.end(); ++it) {
        const QString key = it.key();
        const QJsonValue v = it.value();
        const bool hostOnly = (key == "kind" || key == "name" || key == "aiProfile" || key == "difficulty");
        if (hostOnly && !host) return LobbyResult::failure("not_host", "only the host can change '" + key + "'");
        const auto bad = [&](const QString& why) { return LobbyResult::failure("invalid_value", key + ": " + why); };

        if (key == "kind") {
            SlotKind kind;
            if (!v.isString() || !net::parseSlotKind(v.toString(), &kind) || kind == SlotKind::Human)
                return bad("must be open, ai, closed or hotseat (players claim human slots themselves)");
            if (s.kind == SlotKind::Human) kicked = true;
            const bool wasAi = (s.kind == SlotKind::Ai);
            const bool wasHotSeat = (s.kind == SlotKind::HotSeat);
            s.kind = kind;
            s.clientId = kind == SlotKind::HotSeat ? actorId : 0;  // hot-seat players sit at the host's computer
            s.ready = (kind == SlotKind::Ai || kind == SlotKind::HotSeat);
            if (kind == SlotKind::HotSeat) {
                if (!wasHotSeat) s.name = QStringLiteral("Player %1").arg(slot + 1);
                s.aiProfile.clear();
                s.difficulty.clear();
            } else if (kind == SlotKind::Ai) {
                if (!wasAi) {
                    s.name = QStringLiteral("AI %1").arg(slot + 1);
                    s.aiProfile = m_aiProfiles.first();
                    s.difficulty = QStringLiteral("normal");
                }
            } else {
                s.name.clear();
                s.aiProfile.clear();
                s.difficulty.clear();
            }
        } else if (key == "race") {
            if (!v.isString() || !m_races.contains(v.toString()))
                return bad("unknown race (" + m_races.join(", ") + ")");
            s.race = v.toString();
        } else if (key == "team") {
            const int t = v.toInt(0);
            if (!v.isDouble() || t < 1 || t > net::kMaxTeams) return bad("must be a number from 1 to 8");
            s.team = t;
        } else if (key == "color") {
            static const QRegularExpression re("^#[0-9a-fA-F]{6}$");
            if (!v.isString() || !re.match(v.toString()).hasMatch()) return bad("must be a colour like #RRGGBB");
            s.color = v.toString().toLower();
        } else if (key == "name") {
            const QString n = v.toString().trimmed();
            if (!v.isString() || n.isEmpty() || n.size() > 24 || (s.kind != SlotKind::Ai && s.kind != SlotKind::HotSeat))
                return bad("only AI and hot-seat slots have a name set by the host (1 to 24 characters)");
            s.name = n;
        } else if (key == "aiProfile") {
            if (!v.isString() || !m_aiProfiles.contains(v.toString()) || s.kind != SlotKind::Ai)
                return bad("must be one of " + m_aiProfiles.join(", ") + " and the slot must be an AI");
            s.aiProfile = v.toString();
        } else if (key == "difficulty") {
            if (!v.isString() || !kDifficulties.contains(v.toString()) || s.kind != SlotKind::Ai)
                return bad("must be easy, normal or hard and the slot must be an AI");
            s.difficulty = v.toString();
        } else {
            return LobbyResult::failure("invalid_value", "unknown setting '" + key + "'");
        }
    }
    if (s.occupied() && colorTaken(s.color, slot))
        return LobbyResult::failure("color_taken", "that colour is already used by another player");

    if (s.kind == SlotKind::Human) s.ready = false;  // changed settings must be confirmed again
    current = s;
    (void)kicked;
    return LobbyResult::success();
}

LobbyResult Lobby::setReady(int clientId, bool ready) {
    if (!hasMember(clientId)) return LobbyResult::failure("unknown_client", "not in the lobby");
    if (m_state.started) return started();
    const int slot = slotOf(clientId);
    if (slot < 0) return LobbyResult::failure("no_slot", "claim a slot first");
    m_state.slotList[slot].ready = ready;
    return LobbyResult::success();
}

LobbyResult Lobby::setSettings(int actorId, const QJsonObject& patch) {
    LobbyMember* actor = member(actorId);
    if (!actor) return LobbyResult::failure("unknown_client", "not in the lobby");
    if (!actor->isHost) return LobbyResult::failure("not_host", "only the host can change the settings");
    if (m_state.started) return started();
    net::LobbySettings s = m_state.settings;
    for (auto it = patch.begin(); it != patch.end(); ++it) {
        const QString key = it.key();
        const QJsonValue v = it.value();
        if (key == "mapWidth" || key == "mapHeight") {
            const int n = v.toInt(0);
            if (!v.isDouble() || n < 16 || n > 256)
                return LobbyResult::failure("invalid_value", key + ": must be between 16 and 256");
            (key == "mapWidth" ? s.mapWidth : s.mapHeight) = n;
        } else if (key == "seed") {
            bool ok = false;
            const quint64 seed = v.isString() ? v.toString().toULongLong(&ok)
                                              : (v.isDouble() && v.toDouble() >= 0 ? (ok = true, static_cast<quint64>(v.toDouble())) : 0);
            if (!ok) return LobbyResult::failure("invalid_value", "seed: must be a number");
            s.seed = seed;
        } else if (key == "scenario") {
            if (!v.isString() || (!v.toString().isEmpty() && !m_scenarioIds.contains(v.toString())))
                return LobbyResult::failure("invalid_value", "scenario: unknown scenario");
            s.scenario = v.toString();
            if (!s.scenario.isEmpty()) s.campaign.clear();
        } else if (key == "mapType") {
            if (v.toString() != "continent" && v.toString() != "islands")
                return LobbyResult::failure("invalid_value", "mapType: continent or islands");
            s.mapType = v.toString();
        } else if (key == "campaign") {
            if (!v.isString() || (!v.toString().isEmpty() && !m_campaignIds.contains(v.toString())))
                return LobbyResult::failure("invalid_value", "campaign: unknown campaign");
            s.campaign = v.toString();
            if (!s.campaign.isEmpty()) s.scenario.clear();
        } else if (key == "fogOfWar" || key == "hiddenMap") {
            if (!v.isBool()) return LobbyResult::failure("invalid_value", key + ": true or false");
            (key == "fogOfWar" ? s.fogOfWar : s.hiddenMap) = v.toBool();
        } else if (key == "autosaves") {
            if (!v.isDouble() || v.toInt() < 0 || v.toInt() > 100)
                return LobbyResult::failure("invalid_value", "autosaves: 0 to 100");
            s.autosaves = v.toInt();
        } else if (key == "defeat") {
            if (!v.isString() || !QStringList{"week", "town", "all"}.contains(v.toString()))
                return LobbyResult::failure("invalid_value", "defeat: week, town or all");
            s.defeat = v.toString();
        } else if (key == "difficulty") {
            static const QStringList levels = {"novice", "easy", "normal", "hard", "expert", "legendary"};
            if (!v.isString() || !levels.contains(v.toString()))
                return LobbyResult::failure("invalid_value", "difficulty: must be novice, easy, normal, hard, expert or legendary");
            s.difficulty = v.toString();
        } else if (key == "neutralTownPercent" || key == "mapDwellingPercent" ||
                   key == "minePercent" || key == "wanderingMonsterPercent") {
            if (!v.isDouble() || v.toInt() < 0 || v.toInt() > 400)
                return LobbyResult::failure("invalid_value", key + ": 0 to 400 percent");
            int* field = key == "neutralTownPercent" ? &s.neutralTownPercent
                       : key == "mapDwellingPercent" ? &s.mapDwellingPercent
                       : key == "minePercent"        ? &s.minePercent
                                                     : &s.wanderingMonsterPercent;
            *field = v.toInt();
        } else {
            return LobbyResult::failure("invalid_value", "unknown setting '" + key + "'");
        }
    }
    const bool changed = s.mapWidth != m_state.settings.mapWidth || s.mapHeight != m_state.settings.mapHeight ||
                         s.seed != m_state.settings.seed || s.scenario != m_state.settings.scenario ||
                         s.campaign != m_state.settings.campaign || s.mapType != m_state.settings.mapType ||
                         s.neutralTownPercent != m_state.settings.neutralTownPercent ||
                         s.mapDwellingPercent != m_state.settings.mapDwellingPercent ||
                         s.minePercent != m_state.settings.minePercent ||
                         s.wanderingMonsterPercent != m_state.settings.wanderingMonsterPercent;
    m_state.settings = s;
    if (changed) {
        for (SlotInfo& slot : m_state.slotList) {
            if (slot.kind == SlotKind::Human) slot.ready = false;  // map changed: confirm again
        }
    }
    return LobbyResult::success();
}

LobbyResult Lobby::checkStart(int actorId) const {
    const auto* actor = const_cast<Lobby*>(this)->member(actorId);
    if (!actor) return LobbyResult::failure("unknown_client", "not in the lobby");
    if (!actor->isHost) return LobbyResult::failure("not_host", "only the host can start the game");
    if (m_state.started) return started();
    int humans = 0, occupied = 0;
    QSet<int> teams;
    for (const SlotInfo& s : m_state.slotList) {
        if (!s.occupied()) continue;
        ++occupied;
        teams.insert(s.team);
        if (s.kind == SlotKind::HotSeat) ++humans;  // always ready
        if (s.kind == SlotKind::Human) {
            ++humans;
            // The host starts the game, which is ready enough; the others confirm.
            if (!s.ready && s.clientId != actorId)
                return LobbyResult::failure("not_ready", s.name + " is not ready");
        }
    }
    if (humans == 0) return LobbyResult::failure("cannot_start", "at least one human player is needed");
    if (occupied < 2) return LobbyResult::failure("cannot_start", "at least two players are needed");
    if (teams.size() < 2) return LobbyResult::failure("cannot_start", "there must be at least two teams");
    return LobbyResult::success();
}

LobbyResult Lobby::start(int actorId) {
    const LobbyResult check = checkStart(actorId);
    if (check.ok) m_state.started = true;
    return check;
}

}  // namespace kot::server

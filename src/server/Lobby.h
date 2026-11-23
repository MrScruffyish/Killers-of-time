#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

#include "net/LobbyTypes.h"

namespace kot::server {

struct LobbyResult {
    bool ok = false;
    QString code;     // machine readable: "not_host", "slot_taken", ...
    QString message;  // human readable

    static LobbyResult success() { LobbyResult r; r.ok = true; return r; }
    static LobbyResult failure(const QString& code, const QString& message) {
        LobbyResult r;
        r.code = code;
        r.message = message;
        return r;
    }
};

// The game setup before the game starts: members, slots (human / AI / open / closed),
// settings. Pure logic: the server calls it for every request and broadcasts state().
// Rules: the first member is the host and can configure everything; others can
// claim an open slot and change their own race, team and colour. Colours are unique
// among occupied slots. Any change to a human's slot clears his ready flag.
class Lobby {
public:
    Lobby(QStringList races, QStringList aiProfiles, int slotCount = 4);

    const net::LobbyState& state() const { return m_state; }
    bool hasMember(int clientId) const;
    int hostId() const;
    int slotOf(int clientId) const;  // -1 if the member holds no slot

    // The new member takes the first open slot, if there is one.
    LobbyResult addMember(int clientId, const QString& name);
    // Frees the member's slot; the next member becomes host if the host leaves.
    void removeMember(int clientId);

    LobbyResult claimSlot(int clientId, int slot);
    LobbyResult releaseSlot(int clientId);
    // patch keys: kind ("open"/"ai"/"closed", host only), race, team, color,
    // name, aiProfile, difficulty (host only, AI slots).
    LobbyResult editSlot(int actorId, int slot, const QJsonObject& patch);
    LobbyResult setReady(int clientId, bool ready);
    // patch keys (host only): mapWidth, mapHeight (16..256), seed.
    LobbyResult setSettings(int actorId, const QJsonObject& patch);
    // Campaigns have exactly one human (the host); the other `seats - 1` are AI, sized
    // for the current chapter. Going back to a map restores ordinary open slots.
    LobbyResult setCampaignSeats(int seats) { return configureSlots(seats, true); }
    LobbyResult setMapSlots(int slotCount = 4) { return configureSlots(slotCount, false); }

    // Throw away the finished/current game setup: default settings and four fresh
    // slots, with the same members placed as when they first joined.
    void reset();

    // The host may start when: at least one human, two occupied slots on two
    // different teams, and every human is ready.
    LobbyResult checkStart(int actorId) const;
    LobbyResult start(int actorId);
    // Undo start() when the game could not be created.
    void cancelStart() { m_state.started = false; }

    static const QStringList& palette();
    // Scenario ids the host may choose (setSettings "scenario"; empty = random map).
    void setScenarioIds(QStringList ids) { m_scenarioIds = std::move(ids); }
    void setCampaignIds(QStringList ids) { m_campaignIds = std::move(ids); }
    bool hasCampaign(const QString& id) const { return m_campaignIds.contains(id); }
    // Initial autosaves for a fresh setup (and after reset); 0-100. A host may still
    // change the value with setSettings. The server sets this from its config.
    void setDefaultAutosaves(int count);

private:
    LobbyResult configureSlots(int count, bool campaign);
    net::SlotInfo freshSlot(int index) const;
    QString unusedColor(int exceptSlot) const;
    bool colorTaken(const QString& color, int exceptSlot) const;
    net::LobbyMember* member(int clientId);
    void vacate(int slotIndex);

    QStringList m_races;
    QStringList m_aiProfiles;
    QStringList m_scenarioIds;
    QStringList m_campaignIds;
    int m_defaultAutosaves = 5;
    net::LobbyState m_state;
};

}  // namespace kot::server

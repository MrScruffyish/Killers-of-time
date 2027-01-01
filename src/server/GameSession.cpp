#include "server/GameSession.h"
#include "net/ActionTiming.h"
#include "core/content/IdJson.h"

#include "core/rules/ArmyRules.h"
#include "core/rules/Vision.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <climits>

#include "ai/AiFactory.h"
#include "ai/PassiveAi.h"
#include "core/battle/AutoBattle.h"
#include "core/battle/BattleAi.h"
#include "core/content/ContentRegistry.h"
#include "core/data/JsonReader.h"
#include "core/magic/Spells.h"
#include "core/model/PlayerView.h"
#include "core/rules/Automation.h"
#include "core/rules/Boats.h"
#include "core/rules/Chests.h"
#include "core/rules/Dwellings.h"
#include "core/rules/GameSetup.h"
#include "core/rules/HeroRules.h"
#include "core/rules/Campaign.h"
#include "core/rules/Scenario.h"
#include "core/rules/Movement.h"
#include "core/rules/Tavern.h"
#include "core/rules/TownRules.h"
#include "core/rules/Trade.h"
#include "core/util/Log.h"
#include "core/rules/TurnCycle.h"
#include "core/rules/Victory.h"
#include "net/Protocol.h"

namespace kot::server {

using namespace kot::core;
using net::Message;

namespace {

CommandResult failure(const QString& code, const QString& message) {
    CommandResult r;
    r.code = code;
    r.message = message;
    return r;
}
CommandResult success(const QJsonObject& info = {}) {
    CommandResult r;
    r.ok = true;
    r.info = info;
    return r;
}
CommandResult fromAction(const ActionResult& a, const QJsonObject& info = {}) {
    return a.ok ? success(info) : failure("failed", a.error);
}

int toInt(quint32 v) { return static_cast<int>(v); }

QJsonArray resourcesJson(const ResourceAmounts& m) { return amountsToJson(m); }
QJsonObject buyJson(const BuyReport& r) {
    QJsonObject o;
    o.insert("unitsBought", r.unitsBought);
    o.insert("townsServed", r.townsServed);
    o.insert("spent", resourcesJson(r.spent));
    return o;
}
QJsonObject buildReportJson(const AutoBuildReport& r) {
    QJsonObject o;
    QJsonArray built, choices, poor;
    for (const auto& b : r.built) built.append(QJsonObject{{"town", toInt(b.town.value())}, {"building", b.building.index()}});
    for (const auto& c : r.needsChoice)
        choices.append(QJsonObject{{"town", toInt(c.town.value())}, {"buildings", [&] {
            QJsonArray a;
            for (const BuildingTypeId b : c.buildings) a.append(b.index());
            return a;
        }()}});
    for (const TownId t : r.cannotAfford) poor.append(toInt(t.value()));
    o.insert("built", built);
    o.insert("needsChoice", choices);
    o.insert("cannotAfford", poor);
    return o;
}

}  // namespace

GameSession::GameSession(const ContentRegistry& content) : m_content(content) {}

QString GameSession::contentFile(const QString& kind, const QString& id) const {
    // Generated scenarios and campaigns live next to the saves; the game's own in its data.
    const QString own = QDir(m_content.dataDir()).filePath(kind + "/" + id + ".json");
    if (QFile::exists(own) || m_campaignDir.isEmpty()) return own;
    return QDir(m_campaignDir).filePath(kind + "/" + id + ".json");
}

bool GameSession::start(const net::LobbyState& lobby, QString* error) {
    GameSetupParams params;
    params.mapWidth = lobby.settings.mapWidth;
    params.mapHeight = lobby.settings.mapHeight;
    params.seed = lobby.settings.seed;
    params.difficulty = lobby.settings.difficulty;
    params.islands = lobby.settings.mapType == QLatin1String("islands");
    params.neutralTownPercent = lobby.settings.neutralTownPercent;
    params.mapDwellingPercent = lobby.settings.mapDwellingPercent;
    params.minePercent = lobby.settings.minePercent;
    params.wanderingMonsterPercent = lobby.settings.wanderingMonsterPercent;
    QList<const net::SlotInfo*> occupiedSlots;
    for (const net::SlotInfo& s : lobby.slotList) {
        if (!s.occupied()) continue;
        PlayerSetup p;
        p.name = s.name;
        p.isAi = (s.kind == net::SlotKind::Ai);
        p.aiProfile = s.aiProfile;
        if (!s.difficulty.isEmpty()) p.aiDifficulty = s.difficulty;
        p.race = s.race;
        p.team = s.team;
        p.color = s.color;
        params.players.append(p);
        occupiedSlots.append(&s);
    }
    QList<PlayerId> ids;
    QString scenarioId = lobby.settings.scenario;
    CampaignDef campaign;
    CampaignProgress progress;
    m_campaign.clear();
    m_campaignPlayer = core::PlayerId();
    m_campaignLegacy = {};
    m_campaignProgress = {};
    m_campaignRecorded = false;
    m_campaignResult.clear();
    m_campaignChapter = 0;
    m_campaignChapters = 0;
    m_campaignName.clear();
    if (!lobby.settings.campaign.isEmpty()) {
        QStringList problems;
        if (!loadCampaign(contentFile("campaigns", lobby.settings.campaign), &campaign, &problems)) {
            if (error) *error = problems.join("; ");
            return false;
        }
        loadProgress(QDir(m_campaignDir).filePath("campaign_" + campaign.id + ".json"), &progress);
        if (progress.finished(campaign)) progress = CampaignProgress();  // played through: start again
        progress.campaign = campaign.id;
        scenarioId = campaign.scenarios[progress.next];
        m_campaign = campaign.id;
        m_campaignName = campaign.name;
        m_campaignChapter = progress.next;
        m_campaignChapters = static_cast<int>(campaign.scenarios.size());
        m_campaignRecorded = false;
        m_campaignResult.clear();
    }
    if (!scenarioId.isEmpty()) {
        Scenario scenario;
        QStringList problems;
        const QString path = contentFile("scenarios", scenarioId);
        if (!loadScenario(path, m_content, &scenario, &problems)) {
            if (error) *error = problems.join("; ");
            return false;
        }
        if (!startScenario(scenario, m_content, params, &m_state, &ids, error)) return false;
    } else if (!createGame(m_content, params, &m_state, &ids, error)) {
        return false;
    }
    m_state.setFogOfWar(lobby.settings.fogOfWar);
    m_state.setDefeatRule(lobby.settings.defeat);
    m_state.setHiddenMap(lobby.settings.hiddenMap);
    if (!lobby.settings.hiddenMap)  // every team knows the whole map from the start
        for (const Player& p : m_state.players()) {
            QByteArray& explored = m_state.exploredMap(p.team);
            explored.fill(char(1));
        }
    if (!m_campaign.isEmpty()) {
        // The first human player's heroes continue the campaign. With AI seats only
        // (the playtest tool), the first seat is the one that carries over.
        for (int i = 0; i < ids.size(); ++i)
            if (!params.players[i].isAi) {
                m_campaignPlayer = ids[i];
                break;
            }
        if (!m_campaignPlayer.isValid() && !ids.isEmpty()) m_campaignPlayer = ids.first();
        const bool hasRace = !campaign.playerRace.isEmpty() && campaign.playerRace != QStringLiteral("random");
        if (hasRace && progress.next == 0 && progress.heroes.isEmpty())
            applyCampaignRace(m_state, m_content, m_campaignPlayer, campaign.playerRace);
        else if (hasRace)
            applyCampaignPlayerRace(m_state, m_content, m_campaignPlayer, campaign.playerRace);
        if (!progress.heroes.isEmpty())
            applyCarriedHeroes(m_state, m_content, m_campaignPlayer, progress.heroes, campaign.maxLevel);
        if (!progress.artifacts.isEmpty())
            giveGoalArtifacts(m_state, m_content, m_campaignPlayer, progress.artifacts);
        m_campaignLegacy = campaign.legacy;
        m_campaignProgress = progress;
        applyLegacy(m_state, m_content, m_campaignPlayer, progress);
        m_state.setCampaignId(m_campaign);
        m_state.setCampaignChapter(m_campaignChapter);
        m_state.setCampaignChapters(m_campaignChapters);
        m_state.setCampaignName(m_campaignName);
        m_state.setCampaignPlayer(m_campaignPlayer);
        m_state.setCampaignResult(m_campaignResult);
        m_state.setCampaignRecorded(m_campaignRecorded);
    }

    m_clientPlayers.clear();
    m_autoPlayers.clear();
    for (int i = 0; i < ids.size(); ++i) {
        if (occupiedSlots[i]->human()) m_clientPlayers[occupiedSlots[i]->clientId].append(ids[i]);  // hot-seat: several per client
        else m_autoPlayers.insert(ids[i], ai::createAi(occupiedSlots[i]->aiProfile, params.seed ^ (0x9e3779b97f4a7c15ULL * (i + 1))));
    }
    m_active = true;
    playAutoTurns();
    return true;
}

void GameSession::playAutoTurns() {
    // At most one full round, so a game with no human left cannot spin forever.
    for (int i = 0; i < m_state.turnOrder().size() && isAuto(m_state.currentPlayer()); ++i) {
        if (gameOutcome(m_state, m_content).over || m_battle) return;
        const PlayerId p = m_state.currentPlayer();
        {
            const net::timing::Scope t("ai turn");
            playAiTurn(p, *m_autoPlayers.value(p));
        }
        if (m_battle) return;  // the AI attacked a human: his turn goes on after the battle
        const net::timing::Scope t("end turn");
        endTurn(m_state, m_content);
    }
}

void GameSession::playAiTurn(PlayerId player, ai::IAiPlayer& ai) {
    constexpr int kMaxCommands = 200;  // a confused AI cannot hang the game
    ai.beginTurn(m_state, m_content, player);
    for (int i = 0; i < kMaxCommands; ++i) {
        if (!m_state.player(player)) return;
        const Message cmd = ai.nextCommand(m_state, m_content, player);
        if (cmd.type == net::msg::endTurn) return;
        const CommandResult r = dispatch(player, cmd);
        ai.commandDone(cmd, r.ok);
        if (m_battle) return;  // waits for a human in the battle
    }
    qCWarning(lcKotServer) << "AI" << ai.profileName() << "used up its command budget";
}

void GameSession::startFromState(GameState state) {
    m_state = std::move(state);
    m_clientPlayers.clear();
    m_autoPlayers.clear();
    m_campaign.clear();
    m_campaignPlayer = core::PlayerId();
    m_campaignLegacy = {};
    m_campaignProgress = {};
    m_campaignRecorded = false;
    m_campaignResult.clear();
    m_campaignChapter = 0;
    m_campaignChapters = 0;
    m_campaignName.clear();
    int i = 0;
    for (const Player& p : m_state.players()) {
        ++i;
        if (p.controller == Player::Controller::Ai)
            m_autoPlayers.insert(p.id, ai::createAi(p.aiProfile, m_state.rng().seed() ^ (0x9e3779b97f4a7c15ULL * i)));
        // Humans are free: the game waits for them (they are not skipped like players who left).
    }
    // Restore campaign context so a loaded campaign save can be continued.
    if (!m_state.campaignId().isEmpty()) {
        CampaignDef campaign;
        QStringList problems;
        if (loadCampaign(contentFile("campaigns", m_state.campaignId()), &campaign, &problems)) {
            m_campaign = campaign.id;
            m_campaignName = m_state.campaignName().isEmpty() ? campaign.name : m_state.campaignName();
            m_campaignChapter = m_state.campaignChapter();
            m_campaignChapters = m_state.campaignChapters() > 0 ? m_state.campaignChapters() : static_cast<int>(campaign.scenarios.size());
            m_campaignPlayer = m_state.campaignPlayer();
            m_campaignResult = m_state.campaignResult();
            m_campaignRecorded = m_state.campaignRecorded() || !m_campaignResult.isEmpty();
            m_campaignLegacy = campaign.legacy;
            if (!m_campaignDir.isEmpty())
                loadProgress(QDir(m_campaignDir).filePath("campaign_" + campaign.id + ".json"), &m_campaignProgress);
            m_campaignProgress.campaign = campaign.id;
            // Keep the saved state consistent with the loaded campaign definition.
            m_state.setCampaignName(m_campaignName);
            m_state.setCampaignChapters(m_campaignChapters);
            m_state.setCampaignRecorded(m_campaignRecorded);
        } else {
            qCWarning(lcKotServer) << "Loaded a campaign save but could not load campaign" << m_state.campaignId() << problems.join("; ");
        }
    }
    m_active = true;
    // No automatic turns yet: they start when the first human joins.
}

QList<PlayerId> GameSession::freePlayers() const {
    QList<PlayerId> free;
    for (const Player& p : m_state.players()) {
        if (p.controller == Player::Controller::Human && !clientPlays(p.id)) free.append(p.id);
    }
    return free;
}

bool GameSession::clientPlays(PlayerId player) const {
    for (const QList<PlayerId>& players : m_clientPlayers)
        if (players.contains(player)) return true;
    return false;
}

PlayerId GameSession::playerOfClient(int clientId) const {
    const QList<PlayerId> players = m_clientPlayers.value(clientId);
    if (players.isEmpty()) return {};
    if (m_battle && m_battle->battle && !m_battle->battle->isOver()) {
        const BattleUnit* active = m_battle->battle->activeUnit();
        if (active && players.contains(m_battle->battle->owner(active->side))) return m_battle->battle->owner(active->side);
        for (int side = 0; side < 2; ++side)
            if (players.contains(m_battle->battle->owner(side))) return m_battle->battle->owner(side);
    }
    if (players.contains(m_state.currentPlayer())) return m_state.currentPlayer();
    return players.first();
}

bool GameSession::joinPlayer(int clientId, PlayerId player, const QString& tokenHash, QString* error) {
    if (!seatsFor(tokenHash, false).contains(player)) {
        if (error) *error = freePlayers().contains(player) ? QStringLiteral("that seat belongs to someone else (who is away)")
                                                           : QStringLiteral("that player is not free");
        return false;
    }
    m_autoPlayers.remove(player);
    m_clientPlayers[clientId].append(player);
    bindSeats(clientId, tokenHash);
    playAutoTurns();
    return true;
}

void GameSession::clientLeft(int clientId) {
    const QList<PlayerId> players = m_clientPlayers.take(clientId);
    if (players.isEmpty()) return;
    // His seat stays his: the game waits at his turn until he is back (no computer
    // plays for him; players may come at different times).
    if (m_battle) runBattles();  // his side is played by the battle AI now
    afterCommand();
}

bool GameSession::isConnected(PlayerId player) const { return clientPlays(player); }

QList<PlayerId> GameSession::seatsFor(const QString& tokenHash, bool ownOnly) const {
    QList<PlayerId> out;
    for (const PlayerId id : freePlayers()) {
        const Player* p = m_state.player(id);
        if (!p) continue;
        const bool his = !tokenHash.isEmpty() && p->gameTokenHash == tokenHash;
        if (his || (!ownOnly && p->gameTokenHash.isEmpty())) out.append(id);
    }
    return out;
}

void GameSession::bindSeats(int clientId, const QString& tokenHash) {
    if (tokenHash.isEmpty()) return;
    for (const PlayerId id : m_clientPlayers.value(clientId))
        if (Player* p = m_state.player(id); p && p->gameTokenHash.isEmpty()) p->gameTokenHash = tokenHash;
}

QJsonObject GameSession::viewFor(PlayerId player) const {
    QJsonObject view = buildPlayerView(m_state, m_content, player);
    {
        // Who is here: a human whose person is not connected is "away" (the game may
        // wait for him).
        QJsonArray players = view.value("players").toArray();
        for (int i = 0; i < players.size(); ++i) {
            QJsonObject o = players[i].toObject();
            const PlayerId id(static_cast<quint32>(o.value("id").toInt()));
            const Player* p = m_state.player(id);
            if (p && p->controller == Player::Controller::Human && !isConnected(id)) o.insert("away", true);
            players[i] = o;
        }
        view.insert("players", players);
    }
    if (m_battle && m_battle->battle) {
        const Battle& b = *m_battle->battle;
        if (b.owner(0) == player || b.owner(1) == player) {
            const int side = b.owner(0) == player ? 0 : 1;
            QJsonObject battle = battleToJson(b, side);
            battle.insert("yourSide", side);
            view.insert("battle", battle);
        } else {
            view.insert("battleInProgress", true);
        }
    }
    if (m_lastBattle.contains(player)) view.insert("lastBattle", m_lastBattle.value(player));
    if (!m_campaign.isEmpty()) {
        QJsonObject c{{"id", m_campaign}, {"name", m_campaignName},
                      {"chapter", m_campaignChapter + 1}, {"chapters", m_campaignChapters}};
        if (m_campaignChapter + 1 < m_campaignChapters) c.insert("nextChapter", m_campaignChapter + 2);
        if (!m_campaignResult.isEmpty()) c.insert("result", m_campaignResult);
        if (!m_campaignLegacy.empty()) {
            c.insert("title", m_campaignLegacy.title);
            c.insert("kind", m_campaignLegacy.kind);
            c.insert("intro", m_campaignLegacy.intro);
            c.insert("epilogue", m_campaignLegacy.epilogue);
            if (m_campaignChapter < m_campaignLegacy.chapters.size())
                c.insert("story", m_campaignLegacy.chapters[m_campaignChapter].story);
            QStringList spells;
            for (const QString& key : m_campaignProgress.spells)
                if (const SpellDef* def = m_content.spellByKey(key)) spells << def->name;
            c.insert("spells", QJsonArray::fromStringList(spells));
            QJsonArray records;
            for (const int day : m_campaignProgress.records) records.append(day);
            c.insert("records", records);
        }
        view.insert("campaign", c);
    }
    return view;
}

QJsonObject GameSession::youInfo(PlayerId player) const {
    QJsonObject o;
    o.insert("playerId", toInt(player.value()));
    o.insert("team", toInt(m_state.teamOf(player).value()));
    return o;
}

CommandResult GameSession::handle(int clientId, const Message& command) {
    if (!m_active) return failure("no_game", "no game is running");
    const PlayerId player = playerOfClient(clientId);
    if (!player.isValid()) return failure("not_a_player", "you are not a player in this game");
    if (gameOutcome(m_state, m_content).over) {
        recordCampaign();
        // A level-up from the battle that ended the game must still be spendable:
        // the victory screen waits for it, so let that one command through.
        if (command.type == net::msg::pickTrait) return dispatch(player, command);
        return failure("game_over", "the game is over");
    }
    if (m_battle) {
        if (command.type != net::msg::battleAction)
            return failure("battle_in_progress", "a battle is being fought");
        CommandResult result = battleAction(player, command);
        if (result.ok) afterCommand();
        return result;
    }
    if (command.type == net::msg::battleAction) return failure("failed", "there is no battle");
    if (m_state.currentPlayer() != player)
        return failure("not_your_turn", "it is not your turn");
    CommandResult result = dispatch(player, command);
    if (result.ok) afterCommand();
    return result;
}

void GameSession::recordCampaign() {
    if (m_campaign.isEmpty() || m_campaignRecorded) return;
    const GameOutcome outcome = gameOutcome(m_state, m_content);
    if (!outcome.over) return;
    m_campaignRecorded = true;
    const bool won = outcome.winner.isValid() && outcome.winner == m_state.teamOf(m_campaignPlayer);
    m_campaignResult = won ? QStringLiteral("won") : QStringLiteral("lost");
    m_state.setCampaignResult(m_campaignResult);
    m_state.setCampaignRecorded(true);
    if (!won) return;  // the chapter can be tried again
    CampaignDef def;
    if (!loadCampaign(contentFile("campaigns", m_campaign), &def, nullptr)) return;
    CampaignProgress p;
    const QString path = QDir(m_campaignDir).filePath("campaign_" + m_campaign + ".json");
    CampaignProgress old;
    if (loadProgress(path, &old)) {  // the legacy won in earlier chapters stays
        p.artifacts = old.artifacts;
        p.spells = old.spells;
        p.monuments = old.monuments;
        p.records = old.records;
    }
    p.campaign = m_campaign;
    p.next = m_campaignChapter + 1;
    for (const HeroId h : bestHeroes(m_state, m_campaignPlayer, def.carryHeroes)) p.heroes << heroSnapshot(m_state, m_content, h);
    // An artifact that was this chapter's goal travels with the hero; ordinary loot does not.
    const VictoryCondition& v = m_state.victory();
    if (v.type == VictoryCondition::Type::FindArtifact && v.targetArtifact.isValid())
        if (const ArtifactDef* a = m_content.artifact(v.targetArtifact))
            if (!p.artifacts.contains(a->key)) p.artifacts << a->key;
    // Legacy awards: spells, monuments and this chapter's best-day record.
    if (m_campaignChapter < def.legacy.chapters.size()) {
        const LegacyChapter& award = def.legacy.chapters[m_campaignChapter];
        for (const QString& key : award.spells)
            if (m_content.spellByKey(key) && !p.spells.contains(key)) p.spells << key;
        for (const QString& key : award.monuments)
            if (m_content.buildingByKey(key) && !p.monuments.contains(key)) p.monuments << key;
    }
    const int day = m_state.day();
    if (p.records.size() <= m_campaignChapter) p.records.resize(m_campaignChapter + 1, 0);
    int& best = p.records[m_campaignChapter];
    if (best == 0 || day < best) best = day;
    m_campaignProgress = p;
    QString error;
    if (!saveProgress(path, p, &error))
        qCWarning(lcKotServer) << "Cannot save the campaign progress:" << error;
}

void GameSession::afterCommand() {
    recordCampaign();
    // A player who just lost his last hero and town cannot go on: his turn ends.
    if (!m_battle && !gameOutcome(m_state, m_content).over && isEliminated(m_state, m_state.currentPlayer()))
        endTurn(m_state, m_content);
    playAutoTurns();
    recordCampaign();
}

bool GameSession::humanControls(int side) const {
    if (!m_battle || !m_battle->battle || m_battle->autoSide[side]) return false;
    const PlayerId owner = m_battle->battle->owner(side);
    return owner.isValid() && clientPlays(owner);
}

void GameSession::recordBattle(const BattleReport& report) {
    const QJsonObject entry{{"id", ++m_battleCounter}, {"report", battleReportToJson(report)}};
    for (const PlayerId p : {report.attacker.owner, report.defender.owner})
        if (p.isValid()) m_lastBattle.insert(p, entry);
}

void GameSession::runBattles() {
    while (m_battle) {
        ActiveBattle& ab = *m_battle;
        if (!ab.battle) {
            const ArmyId defender = ab.attack.defenders[ab.defenderIndex];
            ab.battle = std::make_unique<Battle>(m_state, m_content, ab.attack.army, defender, newBattleSeed(m_state));
        }
        Battle& b = *ab.battle;
        const Player* attacker = m_state.player(b.owner(0));
        if (attacker && attacker->controller == Player::Controller::Ai) {  // a computer attacker builds a catapult when it can pay
            QList<BattleEvent> ev;
            if (buySiegeEngine(m_state, m_content, b, &ev).isEmpty())
                for (const BattleEvent& e : ev) m_aiEvents.append(battleEventToJson(e));
        }
        while (!b.isOver() && !humanControls(b.activeUnit()->side)) {
            // The computer's actions are kept, so the human sees them happen.
            QList<BattleEvent> ev;
            // A computer player gives up a lost battle to save its hero (not the
            // monsters, not a human's "auto").
            BattleAction action;
            {
                const net::timing::Scope t("battle ai");
                action = chooseBattleAction(b);
                const int side = b.activeUnit()->side;
                const Player* owner = m_state.player(b.owner(side));
                if (owner && owner->controller == Player::Controller::Ai) {
                    BattleAction giveUp;
                    if (chooseGiveUp(b, side, owner->resources.value(m_content.currency()), &giveUp)) action = giveUp;
                }
            }
            const net::timing::Scope t("battle rules");
            b.act(action, &ev);
            for (const BattleEvent& e : ev)
                if (m_aiEvents.size() < 60) m_aiEvents.append(battleEventToJson(e));
        }
        if (!b.isOver()) return;  // a human's turn in the battle

        bool townDefended = false;
        for (const Town& t : m_state.towns()) townDefended = townDefended || t.garrison == ab.attack.defenders[ab.defenderIndex];
        const BattleReport report = applyBattleResult(m_state, m_content, b);
        ab.result.battles.append(report);
        recordBattle(report);
        if (m_battleObserver) m_battleObserver(report, townDefended);
        ab.battle.reset();
        const bool won = report.attackerWon();
        if (won && ab.defenderIndex + 1 < ab.attack.defenders.size() && m_state.army(ab.attack.army)) {
            ++ab.defenderIndex;
            continue;
        }
        finishAttack(m_state, m_content, ab.attack, won, &ab.result);
        m_finishedMove = ab.result;
        m_battle.reset();
    }
}

QJsonObject GameSession::moveInfo(const MoveResult& m) const {
    QJsonObject info;
    info.insert("arrived", m.arrived);
    info.insert("stepsTaken", m.stepsTaken);
    info.insert("movementSpent", m.movementSpent);
    if (m.capturedMine.isValid()) info.insert("capturedMine", toInt(m.capturedMine.value()));
    if (m.capturedTown.isValid()) info.insert("capturedTown", toInt(m.capturedTown.value()));
    if (m.capturedDwelling.isValid()) info.insert("capturedDwelling", toInt(m.capturedDwelling.value()));
    if (!m.learnedSpells.isEmpty()) {
        QJsonArray learned;
        for (const SpellId s : m.learnedSpells) learned.append(s.index());
        info.insert("learnedSpells", learned);
    }
    if (m.landed) info.insert("landed", true);
    if (m.ambushed) info.insert("ambushed", true);
    if (m.spotted) info.insert("spotted", true);
    if (!m.foundResources.isEmpty()) info.insert("foundResources", resourcesJson(m.foundResources));
    if (m.foundExperience > 0) info.insert("foundExperience", m.foundExperience);
    const auto ids = [](const QList<ArtifactId>& list) {
        QJsonArray a;
        for (const ArtifactId x : list) a.append(x.index());
        return a;
    };
    if (!m.foundArtifacts.isEmpty()) info.insert("foundArtifacts", ids(m.foundArtifacts));
    if (!m.stowedArtifacts.isEmpty()) info.insert("stowedArtifacts", ids(m.stowedArtifacts));
    if (!m.visitedSite.isEmpty()) info.insert("visitedSite", QJsonObject{{"site", m.visitedSite}, {"result", m.siteResult}});
    if (m.attacked) {
        QJsonArray battles;
        for (const BattleReport& b : m.battles) battles.append(battleReportToJson(b));
        info.insert("battles", battles);
        info.insert("heroKilled", m.heroKilled);
    }
    return info;
}

CommandResult GameSession::battleAction(PlayerId player, const Message& cmd) {
    Battle* b = m_battle->battle.get();
    const BattleUnit* active = b ? b->activeUnit() : nullptr;
    if (!active) return failure("failed", "the battle is not waiting for anyone");
    if (b->owner(active->side) != player || !humanControls(active->side))
        return failure("not_your_turn", "it is not your stack's turn");

    QStringList errors;
    core::JsonReader r(cmd.body, cmd.type, &errors);
    const QString action = r.requireString("action");
    const bool hasHex = cmd.body.contains("x");
    const int x = r.optionalInt("x", 0, 0, 1000), y = r.optionalInt("y", 0, 0, 1000);
    const int target = r.optionalInt("target", 0, 0, 1000000);
    const SpellId spell(r.optionalInt("spell", -1, -1, 32767));
    r.finish();
    if (!r.ok()) return failure("bad_request", errors.join("; "));

    BattleAction a;
    a.hex = Pos{x, y};
    a.hasHex = hasHex;
    a.target = target;
    if (action == "move") a.type = BattleAction::Type::Move;
    else if (action == "attack") a.type = BattleAction::Type::Attack;
    else if (action == "shoot") a.type = BattleAction::Type::Shoot;
    else if (action == "defend") a.type = BattleAction::Type::Defend;
    else if (action == "wait") a.type = BattleAction::Type::Wait;
    else if (action == "retreat") a.type = BattleAction::Type::Retreat;
    else if (action == "surrender") {
        // The gold must be there: the winner gets it when the battle is written back.
        const int cost = b->surrenderCost(active->side);
        if (m_state.player(player)->resources.value(m_content.currency()) < cost)
            return failure("failed", QStringLiteral("surrendering costs %1 gold").arg(cost));
        a.type = BattleAction::Type::Surrender;
    }
    else if (action == "cast") {
        a.type = BattleAction::Type::Cast;
        a.spell = spell;
    } else if (action == "unit_cast") {
        a.type = BattleAction::Type::UnitCast;
        a.spell = spell;
    }
    else if (action == "auto") m_battle->autoSide[active->side] = true;
    else if (action == "ai") a = chooseBattleAction(*b);  // one move chosen by the battle AI (client auto-play)
    else if (action == "build_engine") {
        // The attacker pays for a catapult; it does not use up the stack's turn.
        if (active->side != 0) return failure("failed", "only the attacker builds siege engines");
        QList<BattleEvent> ev;
        const QString why = buySiegeEngine(m_state, m_content, *b, &ev);
        if (!why.isEmpty()) return failure("failed", why);
        QJsonArray events;
        for (const BattleEvent& e : ev) events.append(battleEventToJson(e));
        return success({{"events", events}});
    }
    else return failure("bad_request", "unknown battle action '" + action + "'");

    QJsonArray events;
    m_aiEvents = QJsonArray();
    if (action != "auto") {
        QList<BattleEvent> ev;
        const QString error = b->act(a, &ev);
        if (!error.isEmpty()) return failure("failed", error);
        for (const BattleEvent& e : ev) events.append(battleEventToJson(e));
    }
    runBattles();
    for (const QJsonValue& e : m_aiEvents) events.append(e);  // then what the computer did
    m_aiEvents = QJsonArray();
    QJsonObject info{{"events", events}};
    if (!m_battle) {
        info.insert("battleOver", true);
        info.insert("move", moveInfo(m_finishedMove));
    }
    return success(info);
}

CommandResult GameSession::dispatch(PlayerId player, const Message& cmd) {
    QStringList errors;
    core::JsonReader r(cmd.body, cmd.type, &errors);
    const auto id32 = [&](const char* key, bool optional = false) {
        return static_cast<quint32>(optional ? r.optionalInt(key, 0, 0, INT_MAX) : r.requireInt(key, 1, INT_MAX));
    };
    const auto bad = [&]() { return failure("bad_request", errors.join("; ")); };
    const auto strategyOf = [&]() {
        return r.optionalString("strategy", "best") == "most" ? BuyStrategy::MostUnits : BuyStrategy::BestFirst;
    };

    if (cmd.type == net::msg::endTurn) {
        r.finish();
        if (!r.ok()) return bad();
        const TurnInfo t = endTurn(m_state, m_content);
        QJsonObject info;
        info.insert("day", t.day);
        info.insert("newDay", t.newDay);
        return success(info);
    }
    if (cmd.type == net::msg::answerJoin) {
        const QString answer = r.requireString("answer");
        r.finish();
        if (!r.ok()) return bad();
        const JoinOffer offer = m_joinOffer;
        m_joinOffer = {};
        if (!offer.army.isValid() || offer.player != player) return failure("failed", "nobody offered to join");
        if (answer == "accept") {
            const ActionResult a = acceptJoin(m_state, m_content, offer.hero, offer.army);
            if (!a.ok) return failure("failed", a.error);
            return success({{"joined", true}});
        }
        if (answer == "leave") return success({{"left", true}});
        if (answer != "fight") return failure("bad_request", "answer: accept, fight or leave");
        // Fight them after all: the hero attacks from where he stands.
        const Hero* h = m_state.hero(offer.hero);
        const Army* monsters = m_state.army(offer.army);
        if (!h || !monsters) return failure("failed", "they are gone");
        m_battle = std::make_unique<ActiveBattle>();
        m_battle->attack = PendingAttack{offer.hero, player, h->army, monsters->pos, {offer.army}};
        m_battle->result.ok = true;
        m_battle->result.attacked = true;
        m_aiEvents = QJsonArray();
        runBattles();
        if (m_battle) {
            QJsonObject info{{"battleStarted", true}, {"events", m_aiEvents}};
            m_aiEvents = QJsonArray();
            return success(info);
        }
        return success(moveInfo(m_finishedMove));
    }
    if (cmd.type == net::msg::answerChest) {
        const QString choice = r.requireString("choice");
        r.finish();
        if (!r.ok()) return bad();
        if (choice != "gold" && choice != "experience") return failure("bad_request", "choice: gold or experience");
        const ChestOffer offer = m_chestOffer;
        m_chestOffer = {};
        if (!offer.chest.isValid() || offer.player != player) return failure("failed", "there is no chest to open");
        const MapObject* chest = nullptr;
        for (const MapObject& o : m_state.mapObjects())
            if (o.id == offer.chest && o.kind == MapObject::Kind::Chest) chest = &o;
        if (!chest || !m_state.hero(offer.hero)) return failure("failed", "the chest is gone");
        const int gold = chestGold(*chest, m_content);
        const int experience = chest->experience;
        if (!openChest(m_state, m_content, offer.hero, offer.chest, choice == "experience"))
            return failure("failed", "the chest is gone");
        if (choice == "experience") return success({{"took", "experience"}, {"experience", experience}});
        return success({{"took", "gold"}, {"gold", gold}});
    }
    m_joinOffer = {};  // any other command declines a standing offer
    m_chestOffer = {};
    if (cmd.type == net::msg::moveHero) {
        const HeroId hero(id32("hero"));
        const int x = r.requireInt("x", 0, 100000), y = r.requireInt("y", 0, 100000);
        r.finish();
        if (!r.ok()) return bad();
        const Hero* h = m_state.hero(hero);
        if (!h || h->owner != player) return failure("failed", "that is not your hero");
        const bool human = m_state.player(player)->controller == Player::Controller::Human;
        MoveResult m = moveHero(m_state, m_content, hero, Pos{x, y}, MoveMode::Foot, true, true, human);
        if (!m.ok) return failure("failed", m.error);
        if (m.chestOffer.isValid()) {
            // A chest under the hero: the computer chooses, a human answers with answer_chest.
            const MapObject* chest = nullptr;
            for (const MapObject& o : m_state.mapObjects())
                if (o.id == m.chestOffer && o.kind == MapObject::Kind::Chest) chest = &o;
            if (!chest) {
                m.chestOffer = {};
            } else if (m_state.player(player)->controller == Player::Controller::Ai) {
                // Early on the experience helps more; later the gold buys armies.
                const bool takeExperience = h->level < 5;
                if (openChest(m_state, m_content, hero, m.chestOffer, takeExperience)) {
                    if (takeExperience) m.foundExperience += chest->experience;
                    else m.foundResources[m_content.currency()] += chestGold(*chest, m_content);
                }
                m.chestOffer = {};
            } else {
                m_chestOffer = {player, hero, m.chestOffer};
                QJsonObject info = moveInfo(m);
                info.insert("chestOffer", QJsonObject{{"chest", toInt(m.chestOffer.value())}, {"hero", toInt(hero.value())},
                                                      {"gold", chestGold(*chest, m_content)}, {"experience", chest->experience}});
                return success(info);
            }
        }
        if (m.joinOffer.isValid()) {
            // Much weaker monsters offer to join. The computer always takes them;
            // a human answers with answer_join.
            if (m_state.player(player)->controller == Player::Controller::Ai) {
                // The computer pays when it can, else it fights them.
                if (acceptJoin(m_state, m_content, hero, m.joinOffer).ok) {
                    QJsonObject info = moveInfo(m);
                    info.insert("joined", true);
                    return success(info);
                }
                m_joinOffer = {player, hero, m.joinOffer};
                net::Message fight;
                fight.type = net::msg::answerJoin;
                fight.body.insert("answer", "fight");
                return dispatch(player, fight);
            }
            m_joinOffer = {player, hero, m.joinOffer};
            QJsonObject info = moveInfo(m);
            QJsonArray units;
            for (const UnitStack& s : m_state.army(m.joinOffer)->stacks)
                units.append(QJsonObject{{"unit", s.unitTypeId().index()}, {"count", s.count()}});
            info.insert("joinOffer", QJsonObject{{"army", toInt(m.joinOffer.value())}, {"hero", toInt(hero.value())}, {"units", units},
                                                 {"cost", joinCost(m_state, m_content, m.joinOffer)}});
            return success(info);
        }
        if (!m.pending) return success(moveInfo(m));
        m_battle = std::make_unique<ActiveBattle>();
        m_battle->attack = *m.pending;
        m_battle->result = m;
        m_aiEvents = QJsonArray();
        runBattles();
        if (m_battle) {
            QJsonObject info = moveInfo(m);
            info.insert("battleStarted", true);
            info.insert("events", m_aiEvents);  // the computer may have acted first
            m_aiEvents = QJsonArray();
            return success(info);
        }
        return success(moveInfo(m_finishedMove));
    }
    if (cmd.type == net::msg::buyBoat) {
        const HeroId hero(id32("hero"));
        r.finish();
        if (!r.ok()) return bad();
        const Hero* h = m_state.hero(hero);
        if (!h || h->owner != player) return failure("failed", "that is not your hero");
        return fromAction(buyBoat(m_state, m_content, hero));
    }
    if (cmd.type == net::msg::castSpell) {
        const HeroId hero(id32("hero"));
        const SpellId spell(r.requireInt("spell", 0, 32767));
        r.finish();
        if (!r.ok()) return bad();
        const Hero* h = m_state.hero(hero);
        if (!h || h->owner != player) return failure("failed", "that is not your hero");
        return fromAction(castAdventureSpell(m_state, m_content, hero, spell));
    }
    if (cmd.type == net::msg::build) {
        const TownId town(id32("town"));
        const BuildingTypeId building(r.requireInt("building", 0, 32767));
        const bool useTrade = r.optionalBool("useTrade", false);
        r.finish();
        if (!r.ok()) return bad();
        if (!useTrade) return fromAction(buildBuilding(m_state, m_content, town, building, player));
        const BuildResult b = buildBuildingWithTrade(m_state, m_content, town, building, player);
        QJsonArray trades;
        for (const TradeStep& s : b.trades)
            trades.append(QJsonObject{{"give", s.give.index()}, {"giveAmount", s.giveAmount}, {"get", s.get.index()}, {"getAmount", s.getAmount}});
        return b.ok ? success(QJsonObject{{"trades", trades}}) : failure("failed", b.error);
    }
    if (cmd.type == net::msg::recruit) {
        const TownId town(id32("town"));
        const UnitTypeId unit(r.requireInt("unit", 0, 32767));
        const int count = r.requireInt("count", 1, 100000);
        const ArmyId army(id32("army", true));
        const bool max = r.optionalBool("max", false);
        const bool useTrade = r.optionalBool("useTrade", false);
        r.finish();
        if (!r.ok()) return bad();
        if (max) {
            const core::RecruitResult res = core::recruitMax(m_state, m_content, town, player, unit, count, army, useTrade);
            return fromAction(res, QJsonObject{{"count", res.count}});
        }
        return fromAction(recruit(m_state, m_content, town, player, unit, count, army));
    }
    if (cmd.type == net::msg::recruitAtDwelling) {
        const MapDwellingId d(id32("dwelling"));
        const int count = r.requireInt("count", 1, 100000);
        const ArmyId army(id32("army"));
        r.finish();
        if (!r.ok()) return bad();
        return fromAction(recruitAtDwelling(m_state, m_content, d, player, count, army));
    }
    if (cmd.type == net::msg::hireHero) {
        const TownId town(id32("town"));
        const HeroTemplateId hero(r.requireInt("hero", 0, 32767));
        const bool useTrade = r.optionalBool("useTrade", false);
        r.finish();
        if (!r.ok()) return bad();
        const HireResult h = hireHero(m_state, m_content, town, player, hero, useTrade);
        return h.ok ? success(QJsonObject{{"hero", toInt(h.hero.value())}}) : failure("failed", h.error);
    }
    if (cmd.type == net::msg::trade) {
        const ResourceId give(r.requireInt("give", 0, ResourceAmounts::kMax - 1)), get(r.requireInt("get", 0, ResourceAmounts::kMax - 1));
        const int amount = r.requireInt("amount", 1, INT_MAX);
        r.finish();
        if (!r.ok()) return bad();
        return fromAction(trade(m_state, m_content, player, give, amount, get));
    }
    if (cmd.type == net::msg::moveUnits) {
        const ArmyId from(id32("from")), to(id32("to"));
        const bool all = r.optionalBool("all", false);
        const int stack = all ? 0 : r.requireInt("stack", 0, kMaxArmyStacks - 1);
        const int count = all ? 0 : r.requireInt("count", 1, 100000);
        r.finish();
        if (!r.ok()) return bad();
        const Army* a = m_state.army(from);
        if (!a || a->owner != player) return failure("failed", "that is not your army");
        if (all) {
            int moved = 0;
            const ActionResult res = moveAllUnits(m_state, from, to, &moved);
            if (!res.ok) return failure("failed", res.error);
            return success({{"moved", moved}, {"left", m_state.army(from) ? m_state.army(from)->totalUnits() : 0}});
        }
        return fromAction(moveUnits(m_state, from, to, stack, count));
    }
    if (cmd.type == net::msg::equipArtifact || cmd.type == net::msg::unequipArtifact) {
        const HeroId hero(id32("hero"));
        const ArtifactId artifact(r.requireInt("artifact", 0, 32767));
        const ArtifactId replace(cmd.type == net::msg::equipArtifact ? r.optionalInt("replace", -1, -1, 32767) : -1);
        r.finish();
        if (!r.ok()) return bad();
        Hero* h = m_state.hero(hero);
        if (!h || h->owner != player) return failure("failed", "that is not your hero");
        QString why;
        const bool ok = cmd.type == net::msg::equipArtifact ? equipArtifact(*h, m_content, artifact, replace, &why)
                                                           : unequipArtifact(*h, m_content, artifact, &why);
        return ok ? success() : failure("failed", why);
    }
    if (cmd.type == net::msg::giveArtifact) {
        const HeroId from(id32("from")), to(id32("to"));
        const ArtifactId artifact(r.requireInt("artifact", 0, 32767));
        r.finish();
        if (!r.ok()) return bad();
        const Hero* h = m_state.hero(from);
        if (!h || h->owner != player) return failure("failed", "that is not your hero");
        QString why;
        return giveArtifact(m_state, m_content, from, to, artifact, &why) ? success() : failure("failed", why);
    }
    if (cmd.type == net::msg::pickTrait) {
        const HeroId hero(id32("hero"));
        const TraitId trait(r.requireInt("trait", 0, TraitValues::kMax - 1));
        r.finish();
        if (!r.ok()) return bad();
        Hero* h = m_state.hero(hero);
        if (!h || h->owner != player) return failure("failed", "that is not your hero");
        QString why;
        return pickTrait(*h, m_content, trait, &why) ? success() : failure("failed", why);
    }
    if (cmd.type == net::msg::buyAllUnits) {
        const TownId town(id32("town", true));
        const BuyStrategy strategy = strategyOf();
        const bool useTrade = r.optionalBool("useTrade", false);
        r.finish();
        if (!r.ok()) return bad();
        return success(buyJson(buyAllUnits(m_state, m_content, player, town, strategy, useTrade)));
    }
    if (cmd.type == net::msg::autoBuild) {
        const TownId town(id32("town", true));
        const bool useTrade = r.optionalBool("useTrade", false);
        r.finish();
        if (!r.ok()) return bad();
        return success(buildReportJson(autoBuild(m_state, m_content, player, town, useTrade)));
    }
    if (cmd.type == net::msg::buildThenBuy) {
        const TownId town(id32("town", true));
        const bool useTrade = r.optionalBool("useTrade", false);
        const BuyStrategy strategy = strategyOf();
        r.finish();
        if (!r.ok()) return bad();
        const BuildAndBuyReport rep = buildThenBuyUnits(m_state, m_content, player, town, useTrade, strategy);
        QJsonObject info;
        info.insert("build", buildReportJson(rep.build));
        info.insert("buy", buyJson(rep.buy));
        return success(info);
    }
    if (cmd.type == net::msg::sendDwellingUnits) {
        const TownId town(id32("town", true));
        r.finish();
        if (!r.ok()) return bad();
        const SendReport s = town.isValid() ? sendDwellingUnitsToTown(m_state, m_content, player, town)
                                            : sendDwellingUnitsToClosestTown(m_state, m_content, player);
        return success(QJsonObject{{"dwellingsEmptied", s.dwellingsEmptied}, {"unitsSent", s.unitsSent}});
    }
    return failure("unknown_message", "unknown message type '" + cmd.type + "'");
}

}  // namespace kot::server

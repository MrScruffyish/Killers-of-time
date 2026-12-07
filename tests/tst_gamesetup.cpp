#include <QSet>
#include <QtTest>

#include "TestContent.h"

#include "core/content/ContentRegistry.h"
#include "core/rules/GameSetup.h"
#include "core/rules/TurnCycle.h"
#include "core/rules/Movement.h"

using namespace kot::core;

class TstGameSetup : public QObject {
    Q_OBJECT
    ContentRegistry reg;

    static GameSetupParams params(quint64 seed = 3, int mapSize = 64) {
        GameSetupParams p;
        p.mapWidth = mapSize;
        p.mapHeight = mapSize;
        p.seed = seed;
        p.players = {
            {"Ann", false, "", "humans", 1, "#d62728"},
            {"Bob", false, "", "humans", 2, "#1f77b4"},
            {"Bot", true, "passive", "humans", 2, "#2ca02c"},
        };
        return p;
    }

    static int dist(Pos a, Pos b) { return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y)); }

private slots:
    void initTestCase() {
        QStringList errors;
        QVERIFY2(reg.loadFromDirectory(KOT_DATA_DIR, &errors), qPrintable(errors.join("\n")));
        useContent(reg);
    }

    void difficultyChangesTheStart() {
        const auto make = [&](const QString& difficulty, const QString& aiLevel, GameState* gs, QList<PlayerId>* ids) {
            GameSetupParams params;
            params.seed = 12;
            params.difficulty = difficulty;
            PlayerSetup ai{"Bot", true, "simple", "humans", 2, "#00ff00"};
            ai.aiDifficulty = aiLevel;
            params.players = {{"Ann", false, {}, "humans", 1, "#ff0000"}, ai};
            QString error;
            return createGame(reg, params, gs, ids, &error);
        };
        GameState novice, easy, expert, legendary;
        QList<PlayerId> n, e, x, l;
        QVERIFY(make("novice", "normal", &novice, &n));
        QVERIFY(make("easy", "normal", &easy, &e));
        QVERIFY(make("expert", "hard", &expert, &x));
        QVERIFY(make("legendary", "hard", &legendary, &l));
        const int startGold = reg.balance().economy.startingResources.value(R("gold"));
        QCOMPARE(easy.player(e[0])->resources.value(R("gold")), startGold * 150 / 100);
        QCOMPARE(expert.player(x[0])->resources.value(R("gold")), startGold * 50 / 100);
        QCOMPARE(easy.player(e[1])->incomePercent, -20);
        QCOMPARE(expert.player(x[1])->incomePercent, 40 + 15);
        QCOMPARE(expert.difficulty(), QString("expert"));
        const auto monsters = [](const GameState& gs) {
            int n = 0;
            for (const Army& a : gs.armies()) if (!a.owner.isValid()) n += a.totalUnits();
            return n;
        };
        QVERIFY(monsters(expert) > monsters(easy));
        QCOMPARE(novice.player(n[0])->resources.value(R("gold")), startGold * 200 / 100);
        QCOMPARE(novice.player(n[1])->incomePercent, -35);
        QCOMPARE(novice.difficulty(), QString("novice"));
        QVERIFY(monsters(easy) > monsters(novice));
        QCOMPARE(legendary.player(l[0])->resources.value(R("gold")), startGold * 35 / 100);
        QCOMPARE(legendary.player(l[1])->incomePercent, 60 + 15);
        QCOMPARE(legendary.difficulty(), QString("legendary"));
        QVERIFY(monsters(legendary) > monsters(expert));
        // The AI's bonus shows in its income; it is saved.
        GameState loaded;
        QStringList errors;
        QVERIFY(GameState::fromJson(expert.toJson(reg), reg, &loaded, &errors));
        QCOMPARE(loaded.player(x[1])->incomePercent, 55);
        QCOMPARE(loaded.difficulty(), QString("expert"));
        QCOMPARE(dailyIncome(expert, reg, x[1]).value(R("gold")),
                 dailyIncome(expert, reg, x[0]).value(R("gold")) * 155 / 100);
    }

    void createsPlayersTownsAndHeroes() {
        GameState gs;
        QList<PlayerId> ids;
        QString error;
        QVERIFY2(createGame(reg, params(), &gs, &ids, &error), qPrintable(error));
        QCOMPARE(ids.size(), 3);
        QCOMPARE(gs.players().size(), 3);
        int owned = 0, neutral = 0;
        for (const Town& t : gs.towns()) (t.owner.isValid() ? owned : neutral)++;
        QCOMPARE(owned, 3);
        QVERIFY(neutral >= 1);  // free towns to conquer
        QCOMPARE(gs.heroes().size(), 3);
        QCOMPARE(gs.turnOrder().size(), 3);
        QCOMPARE(gs.currentPlayer(), ids[0]);
        QCOMPARE(gs.day(), 1);
        QCOMPARE(gs.player(ids[2])->controller, Player::Controller::Ai);
        QCOMPARE(gs.player(ids[2])->aiProfile, QString("passive"));
        for (const PlayerId id : ids) {
            QCOMPARE(gs.player(id)->resources.value(R("gold")), 10000);
            QCOMPARE(gs.player(id)->resources.value(R("wood")), 20);
        }
        // Teams: Bob and Bot together, Ann alone.
        QCOMPARE(gs.player(ids[1])->team, gs.player(ids[2])->team);
        QVERIFY(gs.player(ids[0])->team != gs.player(ids[1])->team);
    }

    // Random maps can be thinner or busier: the setup percentages scale the
    // generated objects, but never a player's own town and starting mines.
    void mapContentPercentagesChangeTheCounts() {
        const auto make = [&](int towns, int dwellings, int mines, int enemies, GameState* gs) {
            GameSetupParams p = params(7, 96);
            p.neutralTownPercent = towns;
            p.mapDwellingPercent = dwellings;
            p.minePercent = mines;
            p.wanderingMonsterPercent = enemies;
            QString error;
            QVERIFY2(createGame(reg, p, gs, nullptr, &error), qPrintable(error));
        };
        const auto neutralTowns = [](const GameState& gs) {
            int n = 0;
            for (const Town& t : gs.towns()) if (!t.owner.isValid()) n++;
            return n;
        };
        const auto neutralMines = [](const GameState& gs) {
            int n = 0;
            for (const Mine& m : gs.mines()) if (!m.owner.isValid()) n++;
            return n;
        };
        const auto neutralDwellings = [](const GameState& gs) {
            int n = 0;
            for (const MapDwelling& d : gs.mapDwellings()) if (!d.owner.isValid()) n++;
            return n;
        };
        const auto neutralArmies = [](const GameState& gs) {
            int n = 0;
            for (const Army& a : gs.armies()) if (!a.owner.isValid()) n++;
            return n;
        };
        GameState none, few, many;
        make(0, 0, 0, 0, &none);
        make(50, 50, 50, 50, &few);
        make(200, 200, 200, 200, &many);
        QCOMPARE(none.towns().size(), 3);  // one capital per player is always there
        QVERIFY(neutralTowns(none) < neutralTowns(few));  // the start kit is not scaled
        QVERIFY(neutralDwellings(none) < neutralDwellings(few));
        QVERIFY(neutralMines(none) < neutralMines(few));
        QVERIFY(neutralArmies(none) < neutralArmies(few));
        QVERIFY(neutralTowns(many) > neutralTowns(few));
        QVERIFY(neutralDwellings(many) > neutralDwellings(few));
        QVERIFY(neutralMines(many) > neutralMines(few));
        QVERIFY(neutralArmies(many) > neutralArmies(few));
    }

    void everyPlayerStartsInHisTownWithAnArmy() {
        GameState gs;
        QList<PlayerId> ids;
        QVERIFY(createGame(reg, params(), &gs, &ids));
        QSet<HeroTemplateId> templates;
        for (const PlayerId id : ids) {
            const Town* town = nullptr;
            for (const Town& t : gs.towns()) if (t.owner == id) town = &t;
            const Hero* hero = nullptr;
            for (const Hero& h : gs.heroes()) if (h.owner == id) hero = &h;
            QVERIFY(town && hero);
            QCOMPARE(gs.army(hero->army)->pos, town->pos);
            QVERIFY(gs.army(hero->army)->totalUnits() >= 10);
            QVERIFY(hero->movementPoints > 0);
            QCOMPARE(hero->movementPoints, armyMovementPoints(*gs.army(hero->army), hero, reg));
            QVERIFY(hero->templateId.isValid());
            templates.insert(hero->templateId);
            QVERIFY(reg.terrain(gs.map().terrainAt(town->pos)).walkable);
            QCOMPARE(town->race, RC("humans"));
        }
        QCOMPARE(templates.size(), 3);  // three different heroes
    }

    void startsAreSpreadOut() {
        GameState gs;
        QVERIFY(createGame(reg, params(), &gs, nullptr));
        QList<Pos> starts;
        for (const Town& t : gs.towns()) starts.append(t.pos);
        for (int i = 0; i < starts.size(); ++i)
            for (int j = i + 1; j < starts.size(); ++j)
                QVERIFY2(dist(starts[i], starts[j]) >= 8, "start positions too close");
    }

    void neutralObjectsAreOnLandAndSpaced() {
        GameState gs;
        QVERIFY(createGame(reg, params(), &gs, nullptr));
        QVERIFY(gs.mines().size() >= reg.resources().size());
        QVERIFY(gs.mapDwellings().size() >= 2);
        QList<Pos> all;
        for (const Town& t : gs.towns()) all.append(t.pos);
        for (const Mine& m : gs.mines()) {
            all.append(m.pos);
            QVERIFY(reg.terrain(gs.map().terrainAt(m.pos)).walkable);
            QVERIFY(!m.owner.isValid());
        }
        for (const MapDwelling& d : gs.mapDwellings()) {
            all.append(d.pos);
            QVERIFY(reg.terrain(gs.map().terrainAt(d.pos)).walkable);
            QVERIFY(d.available > 0);
        }
        for (int i = 0; i < all.size(); ++i)
            for (int j = i + 1; j < all.size(); ++j)
                QVERIFY2(dist(all[i], all[j]) >= 3, "objects too close together");
    }

    // A gold mine is a bonus, not the economy: losing the mine race must not
    // out-earn a player who develops his towns.
    void goldMinesAreAModestBonus() {
        GameState gs;
        QVERIFY(createGame(reg, params(), &gs, nullptr));
        int goldMines = 0;
        for (const Mine& m : gs.mines())
            if (m.resource == R("gold")) {
                ++goldMines;
                QCOMPARE(m.dailyAmount, reg.balance().economy.goldMineDaily);
                QVERIFY(m.dailyAmount < 2 * reg.balance().economy.townDailyGold);
            }
        QVERIFY(goldMines > 0);
    }

    // Each player's first town is his capital and starts with the Palace.
    void capitalsStartWithAPalace() {
        GameState gs;
        QList<PlayerId> ids;
        QVERIFY(createGame(reg, params(), &gs, &ids));
        const BuildingTypeId palace = B("palace");
        for (const PlayerId id : ids) {
            int palaces = 0;
            for (const Town& t : gs.towns())
                if (t.owner == id && t.buildings.contains(palace)) ++palaces;
            QCOMPARE(palaces, 1);
        }
        const Town& first = gs.towns().first();
        QVERIFY(first.buildings.contains(palace));
    }

    void everyTeamHasExploredItsSurroundings() {
        GameState gs;
        QList<PlayerId> ids;
        QVERIFY(createGame(reg, params(), &gs, &ids));
        for (const PlayerId id : ids) {
            const QByteArray& explored = gs.exploredMap(gs.player(id)->team);
            QVERIFY(explored.count(char(1)) > 20);
        }
    }

    void sameParamsSameGameDifferentSeedDifferentGame() {
        GameState a, b, c;
        QVERIFY(createGame(reg, params(5), &a, nullptr));
        QVERIFY(createGame(reg, params(5), &b, nullptr));
        QVERIFY(createGame(reg, params(6), &c, nullptr));
        QCOMPARE(a.toJson(reg), b.toJson(reg));
        QVERIFY(a.toJson(reg) != c.toJson(reg));
    }

    void theNewGameCanBeSavedAndLoaded() {
        GameState gs;
        QVERIFY(createGame(reg, params(), &gs, nullptr));
        GameState loaded;
        QStringList errors;
        QVERIFY2(GameState::fromJson(gs.toJson(reg), reg, &loaded, &errors), qPrintable(errors.join("\n")));
        QCOMPARE(loaded.toJson(reg), gs.toJson(reg));
    }

    void rejectsBadSetups() {
        GameState gs;
        QString error;
        GameSetupParams one = params();
        one.players.removeLast();
        one.players.removeLast();
        QVERIFY(!createGame(reg, one, &gs, nullptr, &error));
        QVERIFY(error.contains("two players"));

        GameSetupParams badRace = params();
        badRace.players[1].race = "elves";
        QVERIFY(!createGame(reg, badRace, &gs, nullptr, &error));
        QVERIFY(error.contains("elves"));

        GameSetupParams tiny = params(1, 4);
        QVERIFY(!createGame(reg, tiny, &gs, nullptr, &error));
        QVERIFY(error.contains("map size"));
    }

    void worksOnSeveralMapSizesAndSeeds() {
        for (int size : {32, 48, 96}) {
            for (quint64 seed = 1; seed <= 3; ++seed) {
                GameState gs;
                QString error;
                QVERIFY2(createGame(reg, params(seed, size), &gs, nullptr, &error),
                         qPrintable(QString("size %1 seed %2: %3").arg(size).arg(seed).arg(error)));
            }
        }
    }
};

QTEST_APPLESS_MAIN(TstGameSetup)
#include "tst_gamesetup.moc"

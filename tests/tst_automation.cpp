#include <QtTest>

#include "TestContent.h"

#include "core/content/ContentRegistry.h"
#include "core/rules/Automation.h"
#include "core/rules/Dwellings.h"
#include "core/rules/TownRules.h"

using namespace kot::core;

class TstAutomation : public QObject {
    Q_OBJECT
    ContentRegistry reg;
    GameState gs;
    PlayerId p1;
    TownId t1, t2;

    Player& me() { return *gs.player(p1); }
    int garrisonUnits(TownId t, const QString& unit) {
        int n = 0;
        for (const UnitStack& s : gs.army(gs.town(t)->garrison)->stacks)
            if (s.unitTypeId() == U(qPrintable(unit))) n += s.count();
        return n;
    }
    static bool builtIn(const AutoBuildReport& r, TownId t, const QString& b) {
        for (const auto& x : r.built) if (x.town == t && x.building == B(qPrintable(b))) return true;
        return false;
    }

private slots:
    void buyAllCanTradeForMore() {
        QVERIFY(buildBuilding(gs, reg, t1, B("barracks"), p1).ok);
        me().resources = amounts({{"gold", 100}, {"wood", 10}});  // 5 militia for gold; the wood buys more
        GameState copy = gs;
        const BuyReport plain = buyAllUnits(gs, reg, p1, t1);
        const BuyReport traded = buyAllUnits(copy, reg, p1, t1, BuyStrategy::BestFirst, true);
        QCOMPARE(plain.unitsBought, 5);
        QVERIFY2(traded.unitsBought > plain.unitsBought, qPrintable(QString::number(traded.unitsBought)));
        QVERIFY(copy.player(p1)->resources.value(R("wood")) < 10);
    }

    void initTestCase() {
        QStringList errors;
        QVERIFY2(reg.loadFromDirectory(KOT_DATA_DIR, &errors), qPrintable(errors.join("\n")));
        useContent(reg);
    }

    void init() {
        gs = GameState(1);
        gs.setMap(GameMap(20, 20, T("grass")));
        p1 = gs.addPlayer("A", gs.newTeam(), Player::Controller::Human, RC("humans"), "#ff0000");
        gs.player(p1)->race = RC("orcs");  // a race without a trade bonus (humans get +10%): plain trade numbers
        me().resources = amounts({{"gold", 20000}, {"wood", 100}, {"stone", 20}, {"gems", 10}});
        t1 = gs.addTown("One", RC("humans"), {3, 3}, p1);
        t2 = gs.addTown("Two", RC("humans"), {6, 6}, p1);
    }

    // ---- auto-build
    void buildsTheBestPlainBuildingInEveryTown() {
        const AutoBuildReport r = autoBuild(gs, reg, p1);
        QCOMPARE(r.built.size(), 2);
        QVERIFY(builtIn(r, t1, "barracks"));  // dwelling beats Village Hall
        QVERIFY(builtIn(r, t2, "barracks"));
        QVERIFY(r.needsChoice.isEmpty());
    }

    void oncePerTownPerDay() {
        autoBuild(gs, reg, p1);
        QVERIFY(autoBuild(gs, reg, p1).built.isEmpty());
    }

    void choicesAreFlaggedNotBuilt() {
        autoBuild(gs, reg, p1);        // day 1: barracks
        gs.setDay(2);
        AutoBuildReport r = autoBuild(gs, reg, p1);
        QVERIFY(builtIn(r, t1, "archery_range"));  // highest tier unit first
        QCOMPARE(r.needsChoice.size(), 2);          // snail_pen would shut out eagle_roost
        QCOMPARE(r.needsChoice[0].buildings, QList<BuildingTypeId>({B("snail_pen")}));

        // Then the higher-tier dwellings and upgrades, the village hall and the tavern,
        // in some order, never one of the two rival dwellings.
        QStringList builtSoFar;
        for (int day = 3; day <= 12; ++day) {
            gs.setDay(day);
            gs.player(p1)->resources = amounts({{"gold", 50000}, {"wood", 200}, {"stone", 200}, {"gems", 50}, {"mercury", 50}});
            r = autoBuild(gs, reg, p1);
            for (const AutoBuildReport::Built& b : r.built) builtSoFar << reg.building(b.building)->key;
        }
        for (const char* id : {"pike_barracks", "archery_school", "sword_hall", "village_hall", "tavern"})
            QVERIFY2(builtSoFar.contains(id), qPrintable(QString(id) + " was not built: " + builtSoFar.join(", ")));
        QVERIFY(!builtSoFar.contains("snail_pen") && !builtSoFar.contains("eagle_roost"));
        // Then other buildings without a choice (mage guild, fort, ...), never the rival dwellings.
        const qsizetype before = gs.town(t1)->buildings.size();
        for (int day = 13; day <= 16; ++day) {
            gs.setDay(day);
            r = autoBuild(gs, reg, p1);
            for (const AutoBuildReport::Built& b : r.built)
                QVERIFY(b.building != B("snail_pen") && b.building != B("eagle_roost"));
        }
        QVERIFY(gs.town(t1)->buildings.size() > before);
        QCOMPARE(r.needsChoice.size(), 2);
        QVERIFY(!gs.town(t1)->buildings.contains(B("snail_pen")));
        QVERIFY(!gs.town(t1)->buildings.contains(B("eagle_roost")));
    }

    void restrictedToOneTown() {
        const AutoBuildReport r = autoBuild(gs, reg, p1, t2);
        QCOMPARE(r.built.size(), 1);
        QCOMPARE(r.built[0].town, t2);
        QVERIFY(gs.town(t1)->buildings.isEmpty());
    }

    void reportsWhenItCannotAfford() {
        me().resources = amounts({{"gold", 0}});
        const AutoBuildReport r = autoBuild(gs, reg, p1);
        QVERIFY(r.built.isEmpty());
        QCOMPARE(r.cannotAfford.size(), 2);
    }

    void fallsBackToAnAffordableBuilding() {
        me().resources = amounts({{"gold", 5000}});  // no wood: barracks unaffordable, hall is fine
        const AutoBuildReport r = autoBuild(gs, reg, p1, t1);
        QVERIFY(builtIn(r, t1, "village_hall"));
    }

    void tradeLetsItBuyTheBetterBuilding() {
        me().resources = amounts({{"gold", 5000}});
        const AutoBuildReport r = autoBuild(gs, reg, p1, t1, true);
        QVERIFY(builtIn(r, t1, "barracks"));
        QCOMPARE(me().resources.value(R("gold")), 5000 - 625 - 300);
    }

    void ignoresTownsOfOtherPlayers() {
        const PlayerId p2 = gs.addPlayer("B", gs.newTeam(), Player::Controller::Ai, RC("humans"), "#00f");
        const TownId foreign = gs.addTown("Theirs", RC("humans"), {9, 9}, p2);
        autoBuild(gs, reg, p1);
        QVERIFY(gs.town(foreign)->buildings.isEmpty());
    }

    // ---- buy all units
    void setUpDwellings(TownId t) {
        gs.town(t)->buildings = QList<BuildingTypeId>({B("barracks"), B("archery_range")});
        gs.town(t)->recruitPool = {{B("barracks"), 12}, {B("archery_range"), 8}};
    }

    void bestFirstBuysTheStrongestUnitsFirst() {
        setUpDwellings(t1);
        me().resources = amounts({{"gold", 1000}, {"wood", 10}});
        const BuyReport r = buyAllUnits(gs, reg, p1, t1, BuyStrategy::BestFirst);
        QCOMPARE(garrisonUnits(t1, "archer"), 8);
        QCOMPARE(garrisonUnits(t1, "militia"), 10);
        QCOMPARE(r.unitsBought, 18);
        QCOMPARE(r.townsServed, 1);
        QCOMPARE(r.spent.value(R("gold")), 1000);
        QCOMPARE(me().resources.value(R("gold")), 0);
    }

    void mostUnitsBuysTheCheapestFirst() {
        setUpDwellings(t1);
        me().resources = amounts({{"gold", 1000}, {"wood", 10}});
        const BuyReport r = buyAllUnits(gs, reg, p1, t1, BuyStrategy::MostUnits);
        QCOMPARE(garrisonUnits(t1, "militia"), 12);
        QCOMPARE(garrisonUnits(t1, "archer"), 7);
        QCOMPARE(r.unitsBought, 19);
    }

    void buyAllInAllTownsInOrder() {
        setUpDwellings(t1);
        setUpDwellings(t2);
        me().resources = amounts({{"gold", 1000}, {"wood", 10}});
        const BuyReport r = buyAllUnits(gs, reg, p1);
        QCOMPARE(r.townsServed, 1);  // the money was gone after the first town
        QCOMPARE(garrisonUnits(t1, "archer"), 8);
        QCOMPARE(garrisonUnits(t2, "archer"), 0);
    }

    void buysUnitsSentFromMapDwellings() {
        gs.addMapDwelling(U("pikeman"), {15, 15}, 6, p1);
        sendDwellingUnitsToClosestTown(gs, reg, p1);
        me().resources = amounts({{"gold", 1000}});
        const BuyReport r = buyAllUnits(gs, reg, p1);
        QCOMPARE(r.unitsBought, 6);
    }

    void stopsCleanlyWhenTheGarrisonIsFull() {
        setUpDwellings(t1);
        Army& g = *gs.army(gs.town(t1)->garrison);
        for (int i = 0; i < kMaxArmyStacks; ++i) g.addUnits(UnitTypeId(1000 + i), 1, 5);
        const int gold = me().resources.value(R("gold"));
        const BuyReport r = buyAllUnits(gs, reg, p1, t1);
        QCOMPARE(r.unitsBought, 0);
        QCOMPARE(me().resources.value(R("gold")), gold);
    }

    void nothingToBuyWithoutMoney() {
        setUpDwellings(t1);
        me().resources = {};
        QCOMPARE(buyAllUnits(gs, reg, p1).unitsBought, 0);
    }

    // ---- build, then buy
    void buildThenBuyUsesTheNewDwelling() {
        const BuildAndBuyReport r = buildThenBuyUnits(gs, reg, p1, t1);
        QVERIFY(builtIn(r.build, t1, "barracks"));
        const int week = (reg.unit(U("militia"))->weeklyGrowth * (100 + reg.race(RC("humans")).growthPercent) + 50) / 100;
        QCOMPARE(r.buy.unitsBought, week);  // the new barracks starts with a week of militia
        QCOMPARE(garrisonUnits(t1, "militia"), week);
    }
};

QTEST_APPLESS_MAIN(TstAutomation)
#include "tst_automation.moc"

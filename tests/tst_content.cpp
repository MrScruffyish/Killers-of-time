#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>
#include <utility>

#include "TestContent.h"

#include "core/content/ContentRegistry.h"

using namespace kot::core;

static void writeFile(const QString& root, const QString& rel, const QString& text) {
    const QString path = QDir(root).filePath(rel);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(text.toUtf8());
}

static const char* kResources =
    R"({"resources":[{"id":"gold","name":"Gold","currency":true},{"id":"wood","name":"Wood"}]})";
static const char* kTerrain =
    R"({"terrain":[{"id":"grass","name":"Grass","moveCost":100,"color":"#55aa55"}]})";
static const char* kTraits =
    R"({"traits":[{"id":"attack","name":"Attack","group":"battle","pickable":true}]})";
static const char* kMilitia =
    R"({"id":"militia","name":"Militia","race":"humans","tier":1,"attack":4,"defense":3,)"
    R"("damageMin":1,"damageMax":2,"maxHp":6,"battleSpeed":4,"cost":{"gold":20}})";

// A tiny valid data directory that individual tests then break on purpose.
static void writeValidData(const QString& root) {
    writeFile(root, "resources.json", kResources);
    writeFile(root, "terrain.json", kTerrain);
    writeFile(root, "traits.json", kTraits);
    writeFile(root, "units/militia.json", kMilitia);
    writeFile(root, "races/humans.json", R"({"id":"humans","name":"Humans"})");
    writeFile(root, "buildings/hall.json",
              R"({"id":"hall","name":"Hall","race":"humans","cost":{"gold":100},)"
              R"("effects":[{"type":"income","resource":"gold","amount":10}]})");
    writeFile(root, "heroes.json", R"({"heroes":[{"id":"arthur","name":"Arthur","class":"knight"}]})");
    writeFile(root, "hero_classes.json",
              R"({"heroClasses":[{"id":"knight","name":"Knight","race":"humans",)"
              R"("baseTraits":{"attack":2},"pickIncrement":{"attack":2}}]})");
    writeFile(root, "progression.json", R"({"xpThresholds":[100,300]})");
    writeFile(root, "balance.json",
              R"({"vision":{"townRadius":5,"mineRadius":2},"economy":{"townDailyGold":500},)"
              R"("movement":{"base":1000,"perTraitLevel":100,"minimum":300,)"
              R"("slowPenalties":[{"mapSpeedAtMost":2,"penalty":200}]}})");
}

class TstContent : public QObject {
    Q_OBJECT

    // Loads `dir`, expects failure, and expects some error to contain `needle`.
    static void expectError(const QString& dir, const QString& needle) {
        ContentRegistry reg;
        QStringList errors;
        QVERIFY2(!reg.loadFromDirectory(dir, &errors), "load should have failed");
        QVERIFY2(errors.join("\n").contains(needle),
                 qPrintable("expected error containing '" + needle + "', got:\n" +
                            errors.join("\n")));
        QVERIFY(reg.units().isEmpty());  // failed load leaves registry empty
    }

private slots:
    void loadsRealGameData() {
        ContentRegistry reg;
        QStringList errors;
        QVERIFY2(reg.loadFromDirectory(KOT_DATA_DIR, &errors), qPrintable(errors.join("\n")));
        useContent(reg);

        QCOMPARE(reg.resources().size(), 11);
        QVERIFY(reg.currency().isValid());
        QCOMPARE(reg.resource(reg.currency()).key, QString("gold"));

        QVERIFY(reg.terrainByKey("grass")->walkable);
        QVERIFY(!reg.terrainByKey("mountains")->walkable);
        QVERIFY(!reg.terrainByKey("mountains")->sailable);
        QVERIFY(reg.terrainByKey("sea")->sailable);
        QVERIFY(reg.terrainByKey("road")->moveCost < reg.terrainByKey("grass")->moveCost);

        int counts[3] = {0, 0, 0};
        for (const TraitDef& t : reg.traits()) counts[static_cast<int>(t.group)]++;
        QCOMPARE(counts[static_cast<int>(TraitGroup::Battle)], 7);
        QCOMPARE(counts[static_cast<int>(TraitGroup::Magic)], 4);
        QCOMPARE(counts[static_cast<int>(TraitGroup::Explore)], 3);
        QVERIFY(!reg.trait(TR("spell_points_max"))->pickable);
        QVERIFY(reg.trait(TR("luck"))->pickable);

        QCOMPARE(reg.unit(U("militia"))->upgradesTo, U("pikeman"));
        QVERIFY(reg.unit(U("battle_snail"))->battleSpeed < reg.unit(U("armoured_eagle"))->battleSpeed);
        QVERIFY(reg.unit(U("armoured_eagle"))->has(Ability::Flying));
        QCOMPARE(reg.unit(U("archer"))->range, 5);
        QCOMPARE(reg.unit(U("militia"))->size, 1);
        QCOMPARE(reg.unit(U("earth_titan"))->size, 2);
        int bigUnits = 0;
        for (const UnitDef& u : reg.units()) {
            QVERIFY(u.size == 1 || u.size == 2);
            bigUnits += u.size == 2;
            if (u.size == 2) QVERIFY(!u.has(Ability::SiegeEngine));
        }
        QVERIFY(bigUnits >= 5);
        QCOMPARE(reg.unit(U("militia"))->mapSpeed, reg.unit(U("militia"))->battleSpeed);  // derived
        QCOMPARE(reg.unit(U("armoured_eagle"))->mapSpeed, 10);                          // explicit
        QCOMPARE(reg.unit(U("militia"))->cost.value(R("gold")), 20);
        QVERIFY(reg.unit(U("nonexistent")) == nullptr);

        QVERIFY(reg.heroClass(C("knight")));
        QVERIFY(reg.heroClass(C("wizard")));
        QVERIFY(reg.heroClass(C("wizard"))->baseTraits.value(TR("magic")) >
                reg.heroClass(C("knight"))->baseTraits.value(TR("magic")));
        QVERIFY(reg.maxLevel() >= 5);
        // Past the table the final gap is reused, so there is always a next level.
        const qint64 last = reg.xpThresholds().last();
        const int size = static_cast<int>(reg.xpThresholds().size());
        const qint64 gap = last - reg.xpThresholds()[size - 2];
        QCOMPARE(reg.xpForNextLevel(size), last);
        QCOMPARE(reg.xpForNextLevel(size + 1), last + gap);
        QCOMPARE(reg.xpForNextLevel(size + 2), last + 2 * gap);

        const MovementBalance& mb = reg.balance().movement;
        QVERIFY(mb.base > 0 && mb.minimum > 0);
        QVERIFY(!mb.slowPenalties.isEmpty());
        QVERIFY(reg.balance().vision.townRadius > 0);
        QVERIFY(reg.balance().economy.townDailyGold > 0);
    }

    void loadsMinimalData() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        ContentRegistry reg;
        QStringList errors;
        QVERIFY2(reg.loadFromDirectory(tmp.path(), &errors), qPrintable(errors.join("\n")));
        QCOMPARE(reg.units().size(), 1);
        QCOMPARE(reg.unit(U("militia"))->size, 1);
    }

    void unitSizeIsOneOrTwoAndNotOnSiegeEngines() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        const QString base = QString::fromLatin1(kMilitia);
        const QString withSize = QStringLiteral("\"battleSpeed\":4,\"size\":2");
        writeFile(tmp.path(), "units/militia.json", QString(base).replace("\"battleSpeed\":4", withSize));
        {
            ContentRegistry reg;
            QStringList errors;
            QVERIFY2(reg.loadFromDirectory(tmp.path(), &errors), qPrintable(errors.join("\n")));
            QCOMPARE(reg.unit(U("militia"))->size, 2);
        }
        writeFile(tmp.path(), "units/militia.json", QString(base).replace("\"battleSpeed\":4", "\"battleSpeed\":4,\"size\":3"));
        expectError(tmp.path(), "size");
        writeFile(tmp.path(), "units/militia.json",
                  QString(base).replace("\"battleSpeed\":4", "\"battleSpeed\":4,\"size\":2,\"abilities\":[\"siege_engine\"]"));
        expectError(tmp.path(), "siege engine cannot occupy two hexes");
    }

    void missingFile() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        QFile::remove(QDir(tmp.path()).filePath("terrain.json"));
        expectError(tmp.path(), "terrain.json: cannot open file");
    }

    void invalidJsonReportsLine() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        writeFile(tmp.path(), "traits.json", "{\n  \"traits\": [\n    { oops }\n  ]\n}");
        expectError(tmp.path(), "traits.json: invalid JSON near line 3");
    }

    void noCurrency() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        writeFile(tmp.path(), "resources.json", R"({"resources":[{"id":"gold","name":"Gold"}]})");
        expectError(tmp.path(), "exactly one resource must have");
    }

    void duplicateIds() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        writeFile(tmp.path(), "resources.json",
                  R"({"resources":[{"id":"gold","name":"Gold","currency":true},)"
                  R"({"id":"gold","name":"Gold2"}]})");
        expectError(tmp.path(), "duplicate resource id 'gold'");
    }

    void badTraitGroup() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        writeFile(tmp.path(), "traits.json",
                  R"({"traits":[{"id":"x","name":"X","group":"fire","pickable":true}]})");
        expectError(tmp.path(), "field 'group' must be one of battle, magic, explore");
    }

    void badTerrainColor() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        writeFile(tmp.path(), "terrain.json",
                  R"({"terrain":[{"id":"grass","name":"Grass","color":"green"}]})");
        expectError(tmp.path(), "must be a color like #RRGGBB");
    }

    void unitCostUnknownResource() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        QString u = kMilitia;
        u.replace(R"("gold":20)", R"("unobtainium":5)");
        writeFile(tmp.path(), "units/militia.json", u);
        expectError(tmp.path(), "cost: unknown resource 'unobtainium'");
    }

    void unitUpgradeTargetUnknown() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        QString u = kMilitia;
        u.replace(R"("cost")", R"("upgradesTo":"ghost","cost")");
        writeFile(tmp.path(), "units/militia.json", u);
        expectError(tmp.path(), "upgradesTo unknown unit 'ghost'");
    }

    void unitDamageRange() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        QString u = kMilitia;
        u.replace(R"("damageMin":1,"damageMax":2)", R"("damageMin":5,"damageMax":2)");
        writeFile(tmp.path(), "units/militia.json", u);
        expectError(tmp.path(), "damageMin (5) is greater than damageMax (2)");
    }

    void unitRangedNeedsShots() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        QString u = kMilitia;
        u.replace(R"("cost")", R"("range":8,"cost")");
        writeFile(tmp.path(), "units/militia.json", u);
        expectError(tmp.path(), "needs shots >= 1");
    }

    void unitIdMustMatchFileName() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        writeFile(tmp.path(), "units/other.json", kMilitia);
        expectError(tmp.path(), "id 'militia' must match the file name");
    }

    void unitTypoInFieldName() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        QString u = kMilitia;
        u.replace(R"("attack")", R"("atack")");
        writeFile(tmp.path(), "units/militia.json", u);
        QTemporaryDir& t = tmp;
        ContentRegistry reg;
        QStringList errors;
        QVERIFY(!reg.loadFromDirectory(t.path(), &errors));
        const QString all = errors.join("\n");
        QVERIFY(all.contains("missing required field 'attack'"));
        QVERIFY(all.contains("unknown field 'atack'"));
    }

    void raceNeedsAFile() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        writeFile(tmp.path(), "hero_classes.json", R"({"heroClasses":[{"id":"knight","name":"K","race":"elves"}]})");
        expectError(tmp.path(), "race 'elves' has no file in races/");
    }

    void heroClassUnknownTrait() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        writeFile(tmp.path(), "hero_classes.json",
                  R"({"heroClasses":[{"id":"knight","name":"K","race":"humans","baseTraits":{"nope":1}}]})");
        expectError(tmp.path(), "baseTraits uses unknown trait 'nope'");
    }

    void heroClassPickIncrementNeedsPickableTrait() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        writeFile(tmp.path(), "traits.json",
                  R"({"traits":[{"id":"sp","name":"SP","group":"magic","pickable":false}]})");
        writeFile(tmp.path(), "hero_classes.json",
                  R"({"heroClasses":[{"id":"knight","name":"K","race":"humans","pickIncrement":{"sp":1}}]})");
        expectError(tmp.path(), "which is not pickable");
    }

    void progressionMustAscend() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        writeFile(tmp.path(), "progression.json", R"({"xpThresholds":[100,100]})");
        expectError(tmp.path(), "xpThresholds[1] must be a whole number greater");
    }

    void balanceSlowPenaltiesMustAscend() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        writeFile(tmp.path(), "balance.json",
                  R"({"vision":{"townRadius":5,"mineRadius":2},"economy":{"townDailyGold":1},)"
                  R"("movement":{"base":1000,"perTraitLevel":100,"minimum":300,)"
                  R"("slowPenalties":[{"mapSpeedAtMost":3,"penalty":200},)"
                  R"({"mapSpeedAtMost":3,"penalty":100}]}})");
        expectError(tmp.path(), "mapSpeedAtMost must be greater than the previous");
    }

    void balanceMissingMovement() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        writeFile(tmp.path(), "balance.json", "{}");
        expectError(tmp.path(), "missing required field 'movement'");
    }

    void buildingUnknownRequirement() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        writeFile(tmp.path(), "buildings/hall.json",
                  R"({"id":"hall","name":"Hall","race":"humans","requires":["castle"]})");
        expectError(tmp.path(), "requires: unknown building 'castle'");
    }

    void buildingUnknownEffectType() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        writeFile(tmp.path(), "buildings/hall.json",
                  R"({"id":"hall","name":"Hall","race":"humans","effects":[{"type":"magic"}]})");
        expectError(tmp.path(), "unknown effect type 'magic'");
    }

    void buildingDwellingOfUnknownUnit() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        writeFile(tmp.path(), "buildings/hall.json",
                  R"({"id":"hall","name":"Hall","race":"humans",)"
                  R"("effects":[{"type":"dwelling","unit":"ghost"}]})");
        expectError(tmp.path(), "dwelling of unknown unit 'ghost'");
    }

    void buildingRequiredAndExcluded() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        writeFile(tmp.path(), "buildings/a.json",
                  R"({"id":"a","name":"A","race":"humans","requires":["hall"],"excludes":["hall"]})");
        expectError(tmp.path(), "both required and excluded");
    }

    void buildingRequirementLoopsAreFound() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        writeFile(tmp.path(), "buildings/a.json", R"({"id":"a","name":"A","race":"humans","requires":["b"]})");
        writeFile(tmp.path(), "buildings/b.json", R"({"id":"b","name":"B","race":"humans","requires":["c"]})");
        writeFile(tmp.path(), "buildings/c.json", R"({"id":"c","name":"C","race":"humans","requires":["a"]})");
        expectError(tmp.path(), "requirement loop");
    }

    void unbuildableBuildingsAreFound() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        writeFile(tmp.path(), "buildings/left.json", R"({"id":"left","name":"L","race":"humans","excludes":["right"]})");
        writeFile(tmp.path(), "buildings/right.json", R"({"id":"right","name":"R","race":"humans"})");
        writeFile(tmp.path(), "buildings/top.json", R"({"id":"top","name":"T","race":"humans","requires":["left","right"]})");
        expectError(tmp.path(), "can never be built");
    }

    void buildingUpgradeMustMatchUnitUpgrade() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        writeFile(tmp.path(), "buildings/hall.json",
                  R"({"id":"hall","name":"Hall","race":"humans",)"
                  R"("effects":[{"type":"dwelling","unit":"militia"}]})");
        writeFile(tmp.path(), "buildings/hall2.json",
                  R"({"id":"hall2","name":"Hall2","race":"humans","upgradeOf":"hall",)"
                  R"("effects":[{"type":"dwelling","unit":"militia"}]})");
        expectError(tmp.path(), "upgrades to this unit");
    }

    void heroTemplateWithUnknownClass() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        writeFile(tmp.path(), "heroes.json", R"({"heroes":[{"id":"x","name":"X","class":"jester"}]})");
        expectError(tmp.path(), "heroes.json[0]: unknown class 'jester'");
    }

    void realHeroTemplatesLoad() {
        ContentRegistry reg;
        QStringList errors;
        QVERIFY2(reg.loadFromDirectory(KOT_DATA_DIR, &errors), qPrintable(errors.join("\n")));
        QVERIFY(reg.heroTemplates().size() >= 6);
        for (const RaceId race : reg.playableRaces()) {  // every race can hire a few heroes
            int n = 0;
            for (const HeroTemplateDef& t : reg.heroTemplates()) n += reg.heroClass(t.classId)->race == race;
            QVERIFY2(n >= 4, qPrintable(reg.race(race).key));
        }
        QCOMPARE(reg.heroTemplate(H("merlin"))->classId, C("wizard"));
        QVERIFY(reg.building(B("tavern")));
        QCOMPARE(reg.balance().economy.heroCost, 2500);
    }

    void realBuildingsLoad() {
        ContentRegistry reg;
        QStringList errors;
        QVERIFY2(reg.loadFromDirectory(KOT_DATA_DIR, &errors), qPrintable(errors.join("\n")));
        QVERIFY(reg.building(B("barracks")));
        QCOMPARE(reg.building(B("pike_barracks"))->upgradeOf, B("barracks"));
        QVERIFY(reg.building(B("eagle_roost"))->excludes.contains(B("snail_pen")));
        QVERIFY(reg.building(B("snail_pen"))->excludes.contains(B("eagle_roost")));
    }

    void realMetalsAndEliteUpgradesLoad() {
        ContentRegistry reg;
        QStringList errors;
        QVERIFY2(reg.loadFromDirectory(KOT_DATA_DIR, &errors), qPrintable(errors.join("\n")));
        QVERIFY(reg.resourceId("iron").isValid());
        QVERIFY(reg.resourceId("bronze").isValid());
        for (const char* key : {"iron_foundry", "bronze_smeltery", "master_workshop"})
            QVERIFY2(reg.buildingByKey(QString::fromLatin1(key)), key);

        // Every top-tier unit now has one more, metal-traded rank with its own
        // dwelling upgrading the building that trains the previous rank.
        const QList<std::pair<const char*, const char*>> ranks = {
            {"pit_king", "infernal_sovereign"}, {"mountain_titan", "mountain_king"},
            {"storm_giant", "storm_king"}, {"clan_hero", "clan_legend"},
            {"archangel", "seraph"}, {"bone_titan", "bone_overlord"},
            {"ancient_behemoth", "ancient_colossus"}, {"emerald_dragon", "emerald_archdragon"},
            {"elder_kraken", "elder_leviathan"}, {"doom_lord", "doom_sovereign"}};
        for (const auto& [before, after] : ranks) {
            const UnitDef* base = reg.unitByKey(QString::fromLatin1(before));
            const UnitDef* elite = reg.unitByKey(QString::fromLatin1(after));
            QVERIFY2(base && elite, before);
            QCOMPARE(base->upgradesTo, elite->id);
            bool dwelling = false;
            for (const BuildingDef& b : reg.buildings()) {
                if (!b.upgradeOf.isValid()) continue;
                const BuildingDef* old = reg.building(b.upgradeOf);
                if (!old) continue;
                UnitTypeId oldUnit, newUnit;
                for (const BuildingEffect& e : old->effects)
                    if (e.type == BuildingEffect::Type::Dwelling) oldUnit = e.unit;
                for (const BuildingEffect& e : b.effects)
                    if (e.type == BuildingEffect::Type::Dwelling) newUnit = e.unit;
                if (oldUnit == base->id && newUnit == elite->id) dwelling = true;
            }
            QVERIFY2(dwelling, qPrintable(QStringLiteral("no dwelling upgrades to %1").arg(after)));
        }
    }

    void reportsAllErrorsAtOnce() {
        QTemporaryDir tmp;
        writeValidData(tmp.path());
        writeFile(tmp.path(), "terrain.json", R"({"terrain":[{"id":"a","name":"A","color":"x"}]})");
        writeFile(tmp.path(), "traits.json", R"({"traits":[{"id":"b","name":"B"}]})");
        ContentRegistry reg;
        QStringList errors;
        QVERIFY(!reg.loadFromDirectory(tmp.path(), &errors));
        QVERIFY(errors.size() >= 3);  // color + missing group + missing pickable
    }
};

QTEST_APPLESS_MAIN(TstContent)
#include "tst_content.moc"

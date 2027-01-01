#pragma once

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVector>

#include "core/content/ContentIds.h"

namespace kot::core {

struct ResourceDef {
    ResourceId id;
    QString key;  // the id in the data files ("gold")
    QString name;
    bool isCurrency = false;  // exactly one resource (gold) is the currency
    int value = 100;          // worth in gold (the currency itself is 1); used for trading
};

// Movement cost is in hundredths of a movement point: 100 = one standard tile.
struct TerrainDef {
    TerrainId id;
    QString key;  // the id in the data files ("grass")
    QString name;
    bool walkable = true;      // can be entered on foot
    bool sailable = false;     // can be entered by boat
    int moveCost = 100;
    bool blocksVision = false;
    QString color;             // "#RRGGBB", used for placeholder art
};

enum class TraitGroup { Battle, Magic, Explore };

QString traitGroupName(TraitGroup group);

// The traits the rules name (looked up by key when the data is loaded; a trait the
// data does not have is invalid and counts as 0).
struct KnownTraits {
    TraitId attack, defense, morale, luck, hitPoints, magic, spellPower, spellRecovery, spellPointsMax,
        movementPoints, scouting, scoutingRadius, attackRange;
};

struct TraitDef {
    TraitId id;
    QString key;  // the id in the data files ("attack")
    QString name;
    TraitGroup group = TraitGroup::Battle;
    bool pickable = true;  // can the player choose it at level-up?
    QString description;
};

// A hero class gives a hero its starting trait values and how traits grow.
//   baseTraits:    trait id -> starting value (missing = 0)
//   pickIncrement: trait id -> how much one level-up pick adds (missing = 1)
//   autoGrowth:    trait id -> added automatically on every level-up
//                  (e.g. spell_points_max)
//   startingArmy:  units the hero of this class starts a new game with
struct HeroClassDef {
    HeroClassId id;
    QString key;  // the id in the data files ("knight")
    QString name;
    RaceId race;
    TraitValues baseTraits;
    TraitValues pickIncrement;  // 0 = 1 (the default)
    TraitValues autoGrowth;
    QMap<UnitTypeId, int> startingArmy;  // unit -> count a new game hero starts with
    QList<SpellId> startingSpells;    // spells every hero of this class knows from the start
};

// Daily movement of an army: base + perTraitLevel * hero Movement Points trait,
// minus a small penalty for the slowest unit, but at least `minimum`.
struct SlowPenaltyStep {
    int mapSpeedAtMost = 0;
    int penalty = 0;
};
struct MovementBalance {
    int base = 1000;
    int perTraitLevel = 100;
    int minimum = 100;
    QList<SlowPenaltyStep> slowPenalties;  // ascending by mapSpeedAtMost
};
struct VisionBalance {
    int townRadius = 5;  // tiles a town reveals to its owner's team
    int mineRadius = 2;
};
struct EconomyBalance {
    int townDailyGold = 500;  // base income of every owned town (buildings add more later)
    int goldMineDaily = 300;  // a gold mine on a generated map: less than a fully upgraded town
    int tradeEfficiencyPercent = 80;  // you get this share of the fair value when trading
    int heroCost = 2500;              // gold to hire a hero in a tavern
    int tavernOffers = 2;             // heroes a tavern offers at a time
    int maxHeroesPerPlayer = 8;
    ResourceAmounts startingResources;  // (defaults when balance.json has none: see ContentRegistry)
    ResourceAmounts boatCost;
};
// Auto-resolved battles (core/battle/AutoBattle.h). Percentages per point of
// attack minus defense, with caps.
struct BattleBalance {
    int maxRounds = 30;              // then the battle is a draw
    int experiencePerHp = 1;         // winner's hero XP per HP of killed enemy units
    int retreatExperiencePercent = 10; // XP on enemy retreat: this percent of a full win
    int surrenderExperiencePercent = 5; // XP on enemy surrender: this percent of a full win
    int attackPercentPerPoint = 5;
    int maxAttackPercent = 300;
    int defensePercentPerPoint = 3;
    int maxDefensePercent = 70;
    int moralePercentPerPoint = 5;   // chance per hero Morale point: extra action (or, negative, falter)
    int luckPercentPerPoint = 5;     // chance per hero Luck point: double damage
    int hpPercentPerTraitLevel = 5;  // hero Hit Points trait: +% max HP of his units
    int obstacles = 4;               // rocks on the battle field
    // Neutral monsters this many times weaker than the hero's army offer to join
    // him instead of fighting (0 = never).
    int joinStrengthRatio = 5;
    int joinCostPercent = 50;  // what joining costs: this share of the units' recruit price (gold)
    int surrenderCostPercent = 50;  // surrendering costs this share of your surviving army's recruit price (gold)
};
// The overall difficulty level of a game (lobby setting) and the per-AI slot level.
struct DifficultyLevel {
    int humanStartPercent = 100;  // starting resources of human players
    int monsterPercent = 100;     // size of neutral monster groups
    int aiIncomePercent = 0;      // +/- percent income for AI players
    int aiGrowthPercent = 0;      // +/- percent dwelling growth in AI towns
};
// Unit veterancy: experience per unit -> 0..5 stars, each star adds its bonus
// (cumulative). Stats: attack, defense, initiative, battleSpeed, morale.
struct VeterancyBalance {
    int xpPercent = 50;                        // per unit: killed enemy HP x percent / surviving units
    QList<int> thresholds{20, 60, 150, 350, 800};  // experience for stars 1..5
    QList<QMap<QString, int>> starBonuses{{{"morale", 1}}, {{"initiative", 1}}, {{"battleSpeed", 1}},
                                          {{"attack", 1}}, {{"defense", 1}}};
};
// The Scouting trait and zones of control. A hostile army on the map (a monster
// or an enemy hero, not in a town) attacks a hero who comes within
// zoneOfControlRadius tiles of it, minus one tile per levelsPerZoneStep levels of
// Scouting, never below zoneOfControlMinRadius. Scouting also widens vision and
// adds movement.
// Town sieges (battles against a town with walls): wall segments, towers that
// shoot, a bonus for the defenders' archers, and the attacker's siege engine.
struct SiegeBalance {
    int wallHpPerLevel = 50;            // each wall segment's HP per wall level (fort 1, citadel 2)
    int towerDamagePerLevel = 15;       // HP a tower's shot does, per wall level
    int defenderShotPercentPerLevel = 20;  // defending shooters do this much more damage per wall level
    int catapultDamageMin = 30, catapultDamageMax = 45;  // per shot at a wall
    ResourceAmounts engineCost;  // the catapult, for one battle
};
struct ScoutingBalance {
    int visionPerLevel = 1;
    int movementPercentPerLevel = 5;
    int zoneOfControlRadius = 2;
    int zoneOfControlMinRadius = 1;
    int levelsPerZoneStep = 2;
};
// Neutral towns (nobody owns them): instead of recruits piling up for whoever takes
// the town, the garrison grows growthPercent of a week's units of each dwelling a
// week (at least one), until it holds capWeeks weeks of growth of that unit.
struct NeutralTownBalance {
    int growthPercent = 25;
    int capWeeks = 4;
};
struct Balance {
    MovementBalance movement;
    NeutralTownBalance neutralTowns;
    ScoutingBalance scouting;
    SiegeBalance siege;
    VisionBalance vision;
    EconomyBalance economy;
    BattleBalance battle;
    VeterancyBalance veterancy;
    QMap<QString, DifficultyLevel> difficulty;  // novice, easy, normal, hard, expert, legendary
    QMap<QString, DifficultyLevel> aiSlot;      // easy, normal, hard: added for that AI
    const DifficultyLevel level(const QString& name) const { return difficulty.value(name); }
};

struct BuildingEffect {
    enum class Type {
        Dwelling,  // units can be recruited here (`unit`), growing weekly
        Income,    // daily `amount` of `resource` for the owner
        Tavern,    // heroes can be hired in this town
        MageGuild, // heroes in this town learn all spells up to `amount` (the guild level)
        Defense,   // the town's defenders get +`amount` defense in battle (walls)
        Market,    // its owner trades at +`amount` percent better rates (less fee)
        Shipyard,  // heroes in the town can buy a boat (coastal towns only)
        Growth,    // the town's dwellings grow `amount` percent more each week
        Vision     // the town sees `amount` tiles farther
    };
    Type type = Type::Income;
    UnitTypeId unit;
    ResourceId resource;
    int amount = 0;
};

// A race (faction): its bonuses and weaknesses as data (PROJECT.md 5.4).
// Units, buildings and hero classes name their race, which needs a file in races/
// (neutral.json for the units of no people).
struct RaceDef {
    RaceId id;
    QString key;
    QString name;
    QString description;
    int growthPercent = 0;   // weekly growth of the race's town dwellings, +/- percent
    int incomePercent = 0;   // base gold of the race's towns, +/- percent
    // Move cost percent for the race's heroes, per terrain id (empty, or 100: normal).
    QVector<int> terrainCostPercent;
    QStringList spellSchools;  // schools its mage guilds teach (empty = all)
    // The race's own ability (all optional, see data-format.md):
    UnitTypeId raiseDeadUnit;     // after a won battle, this unit rises from the fallen enemies ...
    int raiseDeadPercent = 0;     // ... this percent of the enemy HP killed
    int battleLootPercent = 0;    // gold after a won battle: this percent of the enemy HP killed
    int tradeBonus = 0;           // more percent of the fair value when trading
    int wallDefenseBonus = 0;     // extra defense for its walled towns' defenders
    int visionBonus = 0;          // its heroes see this much farther
    QMap<QString, int> spellSchoolPercent;  // school -> damage percent of its heroes' spells (100 = normal)
    QString abilityText;          // one line for the player
};

// A building a town of `race` can build (empty race = every race). All `requires` must be built, none
// of the `excludes` may be built (either way round), and `upgradeOf` (a dwelling
// building) must be built: this building then replaces it with the upgraded unit.
struct BuildingDef {
    BuildingTypeId id;
    QString key;  // the id in the data files ("village_hall")
    QString name;
    RaceId race;  // invalid: every race
    ResourceAmounts cost;
    QList<BuildingTypeId> requiredBuildings;
    QList<BuildingTypeId> excludes;
    BuildingTypeId upgradeOf;  // invalid: not an upgrade
    bool grantOnly = false;    // given by the game (a capital's Palace), never bought in a town
    QList<BuildingEffect> effects;

    bool fitsRace(RaceId townRace) const { return !race.isValid() || race == townRace; }
};

// One building block of a spell (PROJECT.md 5.9). Its strength is
//   amount + perPower * caster's Spell Power.
// Battle: Damage (enemy stack), Heal (own stack, cannot revive), ModifyStat
// (`stat` attack / defense / battleSpeed changed for `rounds` rounds, negative = a curse).
// Adventure map: Movement (extra movement points, hundredths), Reveal (explores
// tiles within the strength as radius around the hero).
struct SpellEffect {
    enum class Type { Damage, Heal, ModifyStat, Movement, Reveal };
    Type type = Type::Damage;
    int amount = 0;
    int perPower = 0;
    QString stat;
    int rounds = 0;
};

struct SpellDef {
    enum class Scope { Battle, Adventure };
    enum class Target { None, Enemy, Ally };  // battle spells: whom they are cast on
    SpellId id;
    QString key;  // the id in the data files ("fireball")
    QString name;
    QString school;
    QString description;
    int level = 1;           // mage guild level that teaches it
    int cost = 1;            // spell points
    int requiredMagic = 1;   // hero Magic trait needed to cast it
    Scope scope = Scope::Battle;
    Target target = Target::None;
    int area = 0;  // battle spells: also the target's side's stacks within this many hexes of it
    QList<SpellEffect> effects;
};

// Found on the map; the hero who picks it up keeps it and gets its trait bonuses.
struct ArtifactDef {
    ArtifactId id;
    QString key;  // the id in the data files ("spyglass")
    QString name;
    QString description;
    TraitValues traits;  // bonus per trait
    int value = 1;              // rough worth, 1 (minor) .. 3 (major); stronger guards
    QString slot = QStringLiteral("misc");  // where it is worn: see artifactSlots()
};

// The places a hero wears artifacts, and how many of each.
struct ArtifactSlot {
    QString id;
    int count = 1;
};
inline const QList<ArtifactSlot>& artifactSlots() {
    static const QList<ArtifactSlot> kSlots = {{"head", 1},   {"neck", 1}, {"body", 1}, {"weapon", 1},
                                              {"shield", 1}, {"feet", 1}, {"ring", 2}, {"misc", 3}};
    return kSlots;
}
inline int artifactSlotCount(const QString& slot) {
    for (const ArtifactSlot& s : artifactSlots())
        if (s.id == slot) return s.count;
    return 0;
}

// Something that happens to everyone at the start of a week (events.json).
struct WeekEventDef {
    WeekEventId id;
    QString key;  // the id in the data files
    QString name;
    QString description;
    int weight = 10;                  // how often it is drawn, relative to the others
    ResourceAmounts resources;        // given to (or, negative, taken from) every player
    int growthPercent = 0;            // this week's dwelling growth, +/- percent
    QMap<UnitTypeId, int> unitGrowth;  // unit -> extra units in every dwelling of it
};

// A hero that can be hired in a tavern. The class decides the race.
// A tavern hero's own strength (heroes.json "specialty", one of these):
//   income: resources every day; unit: + attack/defense for stacks of that unit and its
//   upgrades; trait: a trait point more from the start.
struct HeroSpecialty {
    ResourceAmounts income;
    UnitTypeId unit;
    int attack = 0, defense = 0;
    TraitId trait;
    int traitAmount = 0;
    bool isEmpty() const { return income.isEmpty() && !unit.isValid() && !trait.isValid(); }
};

struct HeroTemplateDef {
    HeroTemplateId id;
    QString key;  // the id in the data files
    QString name;
    HeroClassId classId;
    HeroSpecialty specialty;
};

// What a unit can do besides fighting (bits of UnitDef::abilities; data: "flying", ...).
enum class Ability : quint32 {
    Flying = 1,             // moves over other stacks and rocks
    NoRetaliation = 2,      // its targets do not strike back
    DoubleAttack = 4,       // strikes / shoots twice
    Undead = 8,             // ignores morale
    SiegeEngine = 16        // the catapult: not a real unit
};

// The data names of ability bits ("flying", ...), for showing them.
inline QStringList abilityNames(quint32 abilities) {
    static const char* const kNames[] = {"flying", "no retaliation", "double attack", "undead", "siege engine"};
    QStringList out;
    for (int i = 0; i < 5; ++i)
        if (abilities & (1u << i)) out << QString::fromLatin1(kNames[i]);
    return out;
}

struct UnitDef {
    UnitTypeId id;
    QString key;  // the id in the data files ("militia")
    QString name;
    RaceId race;
    int tier = 1;
    int attack = 0;
    int defense = 0;
    int damageMin = 0;
    int damageMax = 0;
    int maxHp = 1;
    int battleSpeed = 1;   // hexes per move in battle
    int size = 1;          // battle footprint in hexes (1 or 2)
    int mapSpeed = 1;      // speed class on the adventure map
    int initiative = 1;    // turn order in battle
    int range = 0;         // 0 = melee only, else range in hexes
    int shots = 0;         // ammunition for ranged units
    int weeklyGrowth = 0;
    int spellPoints = 0;   // the unit's own spell point pool (0 = cannot cast)
    QList<SpellId> spells;  // battle spells the unit can cast with it
    ResourceAmounts cost;
    quint32 abilities = 0;  // Ability bits
    bool has(Ability ability) const { return (abilities & static_cast<quint32>(ability)) != 0; }
    UnitTypeId upgradesTo;  // the upgraded version (invalid: none)
    // Computed when loading: 0 regular, 1 advanced, 2 elite (steps of upgradesTo
    // that lead to this unit). Different ranks are different units and never merge.
    int rank = 0;
};

}  // namespace kot::core

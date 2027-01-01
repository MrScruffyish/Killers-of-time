# Data file format

Game content lives in `data/` as JSON and is loaded by
`kot::core::ContentRegistry` (`src/core/content/`). Loading is strict: every
problem is reported with file name and field, and a failed load leaves the
registry empty.

General rules:
- **Ids** are lowercase: start with a letter, then letters, digits, `_` (e.g. `battle_snail`).
- **Unknown fields are errors** (catches typos like `atack`). Fields starting with `_`
  are ignored, so use `"_comment": "..."` for notes.
- Integers must be whole numbers within the documented range.

## art/ (optional)
PNG pictures the client loads (it never draws them); made by `kot_artexport`
(docs/tools.md), which explains the sizes, names and `.tint.png` files of pictures in the
owner's colour. The content loader does not read this folder.

## custom_art/ (optional)
Hand-made replacements with the same relative paths and file names as in `art/`. The client
checks this folder first and falls back to `art/` for anything missing; `kot_artexport`
never writes here, so the generated art can be refreshed without losing replacements.
Details (sizes, `@2`/`@4` copies, `.tint.png`) are in docs/tools.md. The content loader
does not read this folder.

## resources.json
```json
{ "resources": [ { "id": "gold", "name": "Gold", "currency": true }, ... ] }
```
Exactly one resource must have `"currency": true` (its value is always 1).
`value` (optional, default 100) is the worth in gold, used when trading resources.

## terrain.json
```json
{ "terrain": [ { "id": "grass", "name": "Grass", "moveCost": 100, "color": "#5fa04e" }, ... ] }
```
| Field | Type | Default | Notes |
|---|---|---|---|
| id, name | string | required | |
| color | `#RRGGBB` | required | placeholder art |
| walkable | bool | true | enterable on foot |
| sailable | bool | false | enterable by boat |
| moveCost | int 1..10000 | 100 | 100 = one standard tile (road 70, forest 150) |
| blocksVision | bool | false | |

Mountains = `walkable: false, sailable: false`. Rivers/sea = `walkable: false, sailable: true`.

## traits.json
```json
{ "traits": [ { "id": "luck", "name": "Luck", "group": "battle", "pickable": true } ] }
```
`group`: `battle`, `magic` or `explore`. `pickable`: can be chosen at level-up
(`false` for traits that grow automatically). `description` is optional. Trait value tables
and hero-class growth are in `hero_classes.json` and `balance.json`.

## units/<id>.json (one file per unit; the id must equal the file name)
| Field | Type | Default | Notes |
|---|---|---|---|
| id, name | string | required | |
| race | id | required | a file in races/ (`neutral` for the wild creatures) |
| tier | int 1..7 | required | |
| attack, defense | int 0..1000 | required | |
| damageMin, damageMax | int | required | min <= max |
| maxHp | int 1..100000 | required | |
| battleSpeed | int 1..100 | required | hexes per move in battle |
| size | int 1..2 | 1 | battle footprint in hexes; 2 = a wide unit (see "Two-hex units" below), not allowed on `siege_engine` |
| mapSpeed | int 1..100 | = battleSpeed | adventure map speed class |
| initiative | int 1..100 | = battleSpeed | turn order in battle |
| upgradesTo | id | none | the trained version of this unit. Ranks follow from the chain: regular, advanced (one step), elite (two). Each rank is its own unit: stacks of different ranks never merge, and an `upgradeOf` building trains the next rank |
| range, shots | int | 0, 0 | ranged unit: range > 0 and shots >= 1. `range` is how far it shoots in hexes (the hero's Attack Range trait adds to it); farther targets cannot be shot |
| weeklyGrowth | int | 0 | |
| spellPoints | int | 0 | unit's own spell point pool |
| cost | object | {} | resource id -> amount; ids must exist |
| abilities | string list | [] | e.g. `"flying"`; see "Unit abilities" below |

## hero_classes.json
```json
{ "heroClasses": [ { "id": "knight", "name": "Knight", "race": "humans",
    "baseTraits": { "attack": 3, "spell_points_max": 10 },
    "pickIncrement": { "attack": 2 },
    "autoGrowth": { "spell_points_max": 4 } } ] }
```
| Field | Notes |
|---|---|
| baseTraits | trait id -> starting value (0..1000); missing traits start at 0 |
| pickIncrement | trait id -> added by one level-up pick (1..100); missing = 1; trait must be pickable |
| autoGrowth | trait id -> added automatically on every level-up (e.g. `spell_points_max`) |
| startingArmy | unit id -> count: what the hero of this class starts a new game with |

All trait ids must exist in `traits.json`.

## progression.json
```json
{ "xpThresholds": [1000, 2000, 3200] }
```
`xpThresholds[i]` is the total experience needed to reach level `i + 2` (level 1 starts at 0).
Must be strictly ascending. Hero levels are unbounded: past the last listed threshold the
final gap (last minus second-to-last) is reused for each further level. `maxLevel()` is just
the level at which the table ends, not a cap.

## balance.json
Tunable numbers for the rules.
```json
{ "vision": { "townRadius": 5, "mineRadius": 2 }, "economy": { "townDailyGold": 500 },
  "movement": { "base": 1000, "perTraitLevel": 100, "minimum": 300,
    "slowPenalties": [ { "mapSpeedAtMost": 1, "penalty": 300 }, ... ] } }
```
Daily movement of an army = `base + perTraitLevel * (hero Movement Points trait)`, minus the
penalty of the first `slowPenalties` step whose `mapSpeedAtMost` is >= the slowest unit's
`mapSpeed` (steps must ascend), but never below `minimum`. All values are in hundredths of a
movement point (100 = one grass tile).

`vision.townRadius` / `mineRadius`: how many tiles an owned town / mine reveals to its team
(heroes use their Scouting Radius trait). `economy.townDailyGold`: gold a town yields per day.
`economy.tradeEfficiencyPercent` (optional, default 80): share of the fair value you get when
trading resources (the rest is the trading fee).

`battle` (optional, every field optional): `maxRounds` (30, then a draw), `experiencePerHp`
(winner's hero XP per HP of killed enemies), `attackPercentPerPoint` / `maxAttackPercent`
(damage bonus per point of attack above the target's defense, capped), `defensePercentPerPoint` /
`maxDefensePercent` (damage reduction per point below). Hero Attack/Defense traits add to the units.

## buildings/<id>.json (one file per building; the id must equal the file name)
```json
{ "id": "archery_range", "name": "Archery Range", "race": "humans",
  "cost": { "gold": 500, "wood": 5 }, "requires": ["barracks"], "excludes": [],
  "effects": [ { "type": "dwelling", "unit": "archer" } ] }
```
| Field | Notes |
|---|---|
| race | only towns of this race can build it |
| cost | resource id -> amount, paid when built |
| requires | buildings that must already be built |
| excludes | buildings that make this one unavailable (and vice versa): a forced choice |
| upgradeOf | a dwelling building this one replaces; the old dwelling's unit must `upgradesTo` this one's unit. The base building must be built first. |
| effects | `{"type":"tavern"}`: heroes can be hired here. `{"type":"dwelling","unit":id}`: units can be recruited, weekly growth from the unit's `weeklyGrowth`. `{"type":"income","resource":id,"amount":n}`: daily income for the owner. `{"type":"mageGuild","level":n}`: teaches spells. `{"type":"defense","amount":n}`: walls, the town's defenders get +n defense in battle. `{"type":"market","amount":n}`: its owner trades at +n% better rates (all his markets add up, at most 95%). `{"type":"shipyard"}`: coastal towns only; heroes there can buy a boat (`balance.json` economy `boatCost`). `{"type":"growth","amount":n}`: every dwelling in the town grows n% more each week (adds to the race's `growthPercent`). `{"type":"vision","amount":n}`: the town sees n tiles farther (`balance.json` vision `townRadius` + n). |

A town can build one building per day.

## heroes.json
Heroes that can be hired in a tavern. The class decides the race a hero belongs to.
```json
{ "heroes": [ { "id": "arthur", "name": "Arthur", "class": "knight",
                "specialty": { "unit": "militia", "attack": 2, "defense": 1 } } ] }
```
`specialty` (optional): the hero's own strength, one or more of
- `"unit": id, "attack": n, "defense": n`: stacks of that unit and its upgrades fight with +n
  attack/defense in his army;
- `"income": { resource: n }`: his owner gets that every day;
- `"trait": id, "amount": n`: n points of the trait more when he is hired (or starts the game).

The tavern and the hero window show it in words.
`balance.json` economy: `heroCost` (gold, default 2500), `tavernOffers` (heroes offered at a time,
default 2), `maxHeroesPerPlayer` (default 8).
The building effect `{"type": "tavern"}` lets a town hire heroes.

`balance.json` economy also has `startingResources` (resource id -> amount each player starts with).

## spells/<id>.json (one file per spell; the id must equal the file name; the folder is optional)
```json
{ "id": "magic_arrow", "name": "Magic Arrow", "school": "air", "level": 1, "cost": 5, "requiredMagic": 1,
  "scope": "battle", "target": "enemy", "description": "...",
  "effects": [ { "type": "damage", "amount": 10, "perPower": 10 } ] }
```
| Field | Notes |
|---|---|
| level | the mage guild level that teaches it |
| cost | spell points |
| requiredMagic | the hero's Magic trait must be at least this (default: level) |
| area | battle spells: also hit the target's side's stacks within this many hexes (0 = only the target) |
| scope | `battle` (needs `target`: `enemy` or `ally`) or `adventure` (no target) |
| effects | strength = `amount + perPower * Spell Power`. Battle: `damage`, `heal` (cannot revive), `modifyStat` (`stat`: attack / defense / battleSpeed, `rounds`; negative amount = a curse). Adventure: `movement` (extra movement points, hundredths), `reveal` (explores the radius around the hero). |

A hero casts one battle spell per round (it does not use the stack's turn). Heroes learn spells
in a town of their team with a `{"type": "mageGuild", "level": n}` building (all spells up to
that level, when they start their turn there or walk in). Hero classes may have
`startingSpells`.

## races/<id>.json (one file per race)
```json
{ "id": "undead", "name": "Undead", "description": "...",
  "growthPercent": 25, "incomePercent": -20, "terrainCostPercent": { "swamp": 50 },
  "spellSchools": ["dark", "earth"] }
```
| Field | Notes |
|---|---|
| growthPercent | weekly growth of the race's town dwellings, +/- percent (at least 1 unit) |
| incomePercent | base gold of the race's towns (`townDailyGold`), +/- percent |
| terrainCostPercent | terrain id -> percent of the move cost, for heroes whose class has this race |
| spellSchools | schools its mage guilds teach (empty = all) |
| ability | one line telling the player the race's own ability (shown in the lobby) |
| raiseDeadUnit, raiseDeadPercent | after a won battle this unit rises from the fallen: that percent of the enemy HP killed, in units of its HP (needs room in the army) |
| battleLootPercent | gold after a won battle: that percent of the enemy HP killed |
| tradeBonus | more percent of the fair value when trading |
| wallDefenseBonus | extra defense for the defenders of its walled towns (towns with a `defense` building) |
| visionBonus | its heroes see this many tiles farther |
| spellSchoolPercent | school -> damage percent of the side's spells (100 = normal) |

Units, buildings and hero classes name their race, and every race named needs a file
(`neutral.json`: creatures of no people, with no bonuses). The playable races are the ones with
a hero class. A building without `race` can be built by every race (tavern, village hall,
mage guilds).

## Unit abilities (`abilities` in units/<id>.json)
`flying` (moves over stacks and rocks, lands on a free hex), `no_retaliation` (its targets do not
strike back), `double_attack` (strikes or shoots twice), `undead` (ignores morale), `siege_engine`
(the catapult: shoots wall segments in a siege). Unknown abilities are errors.

## Two-hex units (`"size": 2` in units/<id>.json)
A two-hex stack stands on its anchor `x, y` plus the neighbouring hex on the same row:
to the right for the attacker (side 0), to the left for the defender (side 1). In
battle both hexes are occupied: `unitAt` finds the stack on either, friends and enemies
must move around it, and a move or landing is legal only when every hex of the footprint
is free (flyers may pass over stacks and rocks but must still land on two free hexes).
Melee contact, shooting distance, "enemy next to a shooter" and area spells all use the
whole footprint (nearest hex-to-hex distance / adjacency between any two footprint hexes).
The battle view sends the anchor hex as `x`, `y`; the client highlights and accepts clicks
on either hex of a stack.

## balance.json "battle" (more)
`moralePercentPerPoint` (chance per hero Morale point for an extra action; negative morale: chance
to falter), `luckPercentPerPoint` (chance per Luck point for double damage),
`hpPercentPerTraitLevel` (hero Hit Points: +% max HP for his units, in battle only), `obstacles`
(rocks on the battle field).

## artifacts.json (optional)
```json
{ "artifacts": [ { "id": "iron_sword", "name": "Iron Sword", "description": "+2 Attack",
                   "traits": { "attack": 2 }, "value": 1, "slot": "weapon" } ] }
```
Artifacts lie on the map (guarded by monsters; `value` 1..3 makes the guard stronger). `slot`
(default `misc`) is where it is worn: `head`, `neck`, `body`, `weapon`, `shield`, `feet` (one each),
`ring` (two), `misc` (three). The hero who walks onto one wears it when that place has room (its
trait bonuses are added to his traits), else carries it in his backpack (no bonus) until he wears it.

## balance.json "difficulty" and "aiSlotDifficulty"
`difficulty`: one entry per overall level (`novice`, `easy`, `normal`, `hard`, `expert`, `legendary`, chosen in the lobby):
`humanStartPercent` (starting resources of humans), `monsterPercent` (neutral monster group size),
`aiIncomePercent` and `aiGrowthPercent` (+/- percent for AI players). `aiSlotDifficulty`: per AI
slot level (`easy`, `normal`, `hard`), its `aiIncomePercent` / `aiGrowthPercent` are added.

## balance.json "siege"
Battles at a town with walls. Wall level = the town's buildings with a `defense` effect (Fort 1,
Citadel 2). Column 11 of the field is a wall (`wallHpPerLevel` HP per segment and level) with a
gate in the middle: walkers cannot pass a standing segment (defenders use the gate, flyers go
over). Towers (2, or 3 at level 2) shoot the most dangerous attacking stack each round for
`towerDamagePerLevel` HP per level; defending shooters do `defenderShotPercentPerLevel` percent
more damage per level. The attacker may pay `engineCost` for a catapult (unit `catapult`,
ability `siege_engine`) for this battle only: it shoots wall segments for
`catapultDamageMin`-`catapultDamageMax`. Computer attackers buy one when they can.

## balance.json "neutralTowns"
Towns nobody owns do not stock recruits for whoever takes them. Instead, each new week
the garrison gets `growthPercent` percent of a week's growth of each of its dwellings'
units (at least one), until it holds `capWeeks` weeks of growth of that unit (a bigger
starting garrison is not cut). All fields optional (25 and 4).

## balance.json "scouting"
The `scouting` trait (traits.json): per level `visionPerLevel` more vision tiles and
`movementPercentPerLevel` percent more daily movement. **Zone of control:** a hostile army on
the map (neutral monsters, enemy heroes; not in a town, not at sea) attacks a hero who steps
within `zoneOfControlRadius` tiles of it (any direction). Each `levelsPerZoneStep` Scouting
levels take one tile off, never below `zoneOfControlMinRadius`. Armies already that close
where the move starts do not count. All fields optional.

## balance.json "veterancy"
Units gain experience in battle: each surviving unit of a side gets
`killed enemy HP x xpPercent / 100 / surviving units of the side`. A stack keeps the
average per unit; recruits come in with 0 and merging averages by count.
`thresholds` (ascending, one per star, up to 5) give the stars; `starBonuses` (one per
star, cumulative) add to `attack`, `defense`, `initiative`, `battleSpeed` or `morale` in
battle.

## scenarios/<id>.json
```json
{ "format": "kot-scenario", "id": "two_kingdoms", "name": "Two Kingdoms", "description": "...",
  "game": { ...a complete game in the save format (docs/save-format.md)... } }
```
A prepared map: terrain, towns, mines, dwellings, monsters, treasures and each player's start
(towns, heroes, armies, resources). In the lobby the host picks it as the map; the lobby's
players take over the scenario's players in turn order (names, colours, teams, human/AI and the
difficulty come from the lobby, races and positions from the scenario). Make one with
`kot_mapgen` or `kot_editor` (docs/tools.md). Every scenario in `data/scenarios` is loaded by the
tests, so content changes that break one are noticed.

## campaigns/<id>.json
```json
{ "id": "first_war", "name": "The First War", "description": "...",
  "scenarios": ["two_kingdoms", "three_realms"], "carryOver": { "heroes": 1, "maxLevel": 0 },
  "legacy": {
    "kind": "codex", "title": "The Deathless Codex",
    "intro": "A story shown before chapter one.", "epilogue": "A story shown after the last chapter.",
    "chapters": [
      { "story": "Shown when chapter one is won.", "spells": ["cure"], "monuments": [] },
      { "story": "Shown when chapter two is won.", "spells": ["bless"] }
    ]
  }
}
```
`legacy` is optional. It gives a campaign a storyline and one or more persistent threads;
leave it out for a plain campaign. `kind` is a free-form theme id (e.g. `codex`, `monument`,
`chronicle`), `title` a headline, `intro` the prose shown before chapter one, and `epilogue`
the prose shown after the final win. `chapters` runs parallel to `scenarios`; each entry may
hold a `story` (narration revealed when that chapter is won) and any mix of awards:
- `spells`: spell keys the carried hero learns from that chapter onward (kept for later chapters).
- `monuments`: building keys raised for free in the player's capital from that chapter onward.

Every thread is optional, so a campaign can be about spells, buildings, records, or only the
story. Best win-day `records` are kept per chapter without any data declaration.

The host picks a campaign as the map; its next chapter is played (the lobby needs as many
players as that scenario). When the human team wins, the server stores the progress in its
saves folder (`campaign_<id>.json`) with the name, class and level of the best `heroes` heroes
of the first human player. In the next chapter those heroes keep only that level (capped by
`maxLevel`; 0 means no limit): the chapter's own army size, spells, artifacts, traits and
experience are used, so an army cannot be built up safely across chapters. Each stack's units
become the carried class's race at the same tier and upgrade rank, so the hero leads his own
people without a snowballing army. The exceptions are designated
story rewards: a `FindArtifact` chapter's prize is kept in `artifacts` (by key), and a chapter's
`legacy` `spells` and `monuments` are kept in the same progress file; all are applied at the
start of later chapters (spells to the carried hero, monuments to his capital). Other loot does
not carry over. These saved lists are preserved when later chapters are won. A lost chapter can
be played again; after the last chapter the campaign starts over. Choosing Start from beginning in
setup deletes this file so the campaign starts again at chapter 1; Continue from last saved instead
loads an ordinary saved game through the load dialog.

## Unit spells (`spells` and `spellPoints` in units/<id>.json)
A unit with `spells` (battle spells) and `spellPoints` may cast one instead of acting; its pool
is full at the start of every battle and its tier is the spell power. The battle AI uses them
(damage and curses on the most dangerous enemy, heals on badly hurt own stacks).

## events.json (optional)
```json
{ "events": [ { "id": "plague", "name": "Plague", "description": "...", "weight": 6,
                "resources": { "gold": -500 }, "growthPercent": -50, "unitGrowth": { "skeleton": 10 } } ] }
```
At the start of every week one event is drawn (by `weight`, from the game's random numbers).
`resources` go to (or, negative, are taken from) every player; `growthPercent` changes that week's
dwelling growth; `unitGrowth` adds units to every dwelling of those units (towns and map).

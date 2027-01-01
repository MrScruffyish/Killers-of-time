#include "client/ViewModel.h"
#include "core/content/IdJson.h"

#include "core/model/Entities.h"

#include <QJsonArray>
#include <algorithm>

namespace kot::client {

namespace {

core::Pos posOf(const QJsonObject& o) { return core::Pos{o.value("x").toInt(), o.value("y").toInt()}; }

core::ResourceAmounts amounts(const QJsonValue& v) { return core::amountsFromJson(v.toArray(), core::ResourceAmounts::kMax); }

}  // namespace

const ViewBattleUnit* ViewBattle::unit(int id) const {
    for (const ViewBattleUnit& u : units)
        if (u.id == id) return &u;
    return nullptr;
}

const ViewBattleUnit* ViewBattle::unitAt(core::Pos h) const {
    for (const ViewBattleUnit& u : units)
        if (u.hexes().contains(h)) return &u;
    return nullptr;
}

bool ViewBattle::myMove() const {
    const ViewBattleUnit* u = unit(active);
    return u && u->side == yourSide;
}

const ViewPlayer* GameView::player(int id) const {
    for (const ViewPlayer& p : players) if (p.id == id) return &p;
    return nullptr;
}

int GameView::myTeam() const {
    const ViewPlayer* p = player(you);
    return p ? p->team : 0;
}

bool GameView::known(core::Pos p) const {
    return inBounds(p) && tiles.value(p.y * width + p.x, -1) >= 0;
}

bool GameView::inSight(core::Pos p) const {
    const qsizetype i = static_cast<qsizetype>(p.y) * width + p.x;
    return inBounds(p) && i < visible.size() && visible[i] != 0;
}

const ViewHero* GameView::hero(int id) const {
    for (const ViewHero& h : heroes) if (h.id == id) return &h;
    return nullptr;
}
const ViewArmy* GameView::army(int id) const {
    for (const ViewArmy& a : armies) if (a.id == id) return &a;
    return nullptr;
}
const ViewTown* GameView::town(int id) const {
    for (const ViewTown& t : towns) if (t.id == id) return &t;
    return nullptr;
}

QList<const ViewHero*> GameView::myHeroes() const {
    QList<const ViewHero*> list;
    for (const ViewHero& h : heroes) if (h.owner == you) list.append(&h);
    return list;
}
QList<const ViewTown*> GameView::myTowns() const {
    QList<const ViewTown*> list;
    for (const ViewTown& t : towns) if (t.mine) list.append(&t);
    return list;
}

bool ViewTown::canBuildToday(int day) const {
    if (lastBuildDay == day) return false;  // one building a day
    for (const BuildOption& option : buildOptions)
        if (option.why.isEmpty()) return true;
    return false;
}

int GameView::nextTownToBuild(int afterId) const {
    const QList<const ViewTown*> list = myTowns();
    if (list.isEmpty()) return 0;
    int at = -1;
    for (int i = 0; i < list.size(); ++i)
        if (list[i]->id == afterId) at = i;
    for (int step = 1; step <= list.size(); ++step) {
        const ViewTown* town = list[(at + step + list.size()) % list.size()];
        if (town->canBuildToday(day)) return town->id;
    }
    return 0;
}
const ViewHero* GameView::heroAt(core::Pos p) const {
    for (const ViewHero& h : heroes) if (h.pos == p) return &h;
    return nullptr;
}
const ViewTown* GameView::townCovering(core::Pos p) const {
    for (const ViewTown& t : towns)
        if (core::townCovers(t.pos, p)) return &t;
    return nullptr;
}

const ViewTown* GameView::townAt(core::Pos p) const {
    for (const ViewTown& t : towns) if (t.pos == p) return &t;
    return nullptr;
}

bool parseGameView(const QJsonObject& json, GameView* out, QString* error) {
    const auto fail = [&](const QString& why) {
        if (error) *error = why;
        return false;
    };
    if (!json.contains("map") || !json.value("map").isObject()) return fail("the view has no map");

    GameView v;
    v.day = json.value("day").toInt(1);
    v.currentPlayer = json.value("currentPlayer").toInt();
    v.gameOver = json.value("gameOver").toBool();
    v.difficulty = json.value("difficulty").toString();
    v.victory = json.value("victory").toString();
    v.defeat = json.value("defeat").toString();
    v.weekEventName = json.value("weekEvent").toObject().value("name").toString();
    v.intro = json.value("intro").toString();
    for (const QJsonValue& n : json.value("news").toArray()) v.news << n.toString();
    v.weekEventText = json.value("weekEvent").toObject().value("description").toString();
    v.campaign = json.value("campaign").toObject();
    v.winnerTeam = json.value("winnerTeam").toInt();
    v.history = json.value("history").toArray();
    v.you = json.value("you").toInt();
    v.resources = amounts(json.value("resources"));
    v.income = amounts(json.value("income"));
    v.tradePercent = json.value("tradePercent").toInt();

    for (const QJsonValue& pv : json.value("players").toArray()) {
        const QJsonObject o = pv.toObject();
        ViewPlayer p;
        p.id = o.value("id").toInt();
        p.name = o.value("name").toString();
        p.team = o.value("team").toInt();
        p.color = o.value("color").toString();
        p.race = core::RaceId(o.value("race").toInt(-1));
        p.isAi = o.value("isAi").toBool();
        p.eliminated = o.value("eliminated").toBool();
        p.towns = o.value("towns").toInt();
        p.heroes = o.value("heroes").toInt();
        p.mines = o.value("mines").toInt();
        p.armyValue = o.value("armyValue").toInt();
        p.townlessDaysLeft = o.value("townlessDaysLeft").toInt();
        p.away = o.value("away").toBool();
        v.players.append(p);
    }
    const int myTeam = v.myTeam();
    const auto ownTeam = [&](int owner) {
        const ViewPlayer* p = v.player(owner);
        return p && p->team == myTeam;
    };

    const QJsonObject map = json.value("map").toObject();
    v.width = map.value("width").toInt();
    v.height = map.value("height").toInt();
    for (const QJsonValue& t : map.value("tiles").toArray()) v.tiles.append(t.toInt(-1));
    v.visible = QByteArray::fromBase64(map.value("visible").toString().toLatin1());
    if (v.width <= 0 || v.height <= 0 || v.tiles.size() != v.width * v.height)
        return fail("the map size does not match its tiles");
    for (int t : v.tiles) {
        if (t >= 32767) return fail("a tile refers to a terrain that does not exist");
    }

    for (const QJsonValue& hv : json.value("heroes").toArray()) {
        const QJsonObject o = hv.toObject();
        ViewHero h;
        h.id = o.value("id").toInt();
        h.name = o.value("name").toString();
        h.classId = core::HeroClassId(o.value("class").toInt(-1));
        h.templateId = core::HeroTemplateId(o.value("template").toInt(-1));
        h.owner = o.value("owner").toInt();
        h.level = o.value("level").toInt(1);
        h.pos = posOf(o);
        h.army = o.value("army").toInt();
        h.inBoat = o.value("inBoat").toBool();
        h.own = ownTeam(h.owner);
        if (o.contains("traits")) {
            h.experience = o.value("experience").toInt();
            const QJsonArray traits = o.value("traits").toArray();
            for (int i = 0; i < traits.size() && i < core::TraitValues::kMax; ++i) h.traits[core::TraitId(i)] = traits[i].toInt();
            h.spellPoints = o.value("spellPoints").toInt();
            h.pendingTraitPicks = o.value("pendingTraitPicks").toInt();
            for (const QJsonValue& s : o.value("spells").toArray()) h.spells << core::SpellId(s.toInt(-1));
            for (const QJsonValue& a : o.value("artifacts").toArray()) h.artifacts << core::ArtifactId(a.toInt(-1));
            for (const QJsonValue& a : o.value("backpack").toArray()) h.backpack << core::ArtifactId(a.toInt(-1));
            h.movementPoints = o.value("movementPoints").toInt();
            h.movementMax = o.value("movementMax").toInt();
            const QJsonArray d = o.value("destination").toArray();
            if (d.size() == 2) h.destination = core::Pos{d[0].toInt(), d[1].toInt()};
        }
        v.heroes.append(h);
    }
    for (const QJsonValue& av : json.value("armies").toArray()) {
        const QJsonObject o = av.toObject();
        ViewArmy a;
        a.id = o.value("id").toInt();
        a.owner = o.value("owner").toInt();
        a.hero = o.value("hero").toInt();
        a.pos = posOf(o);
        for (const QJsonValue& sv : o.value("stacks").toArray()) {
            const QJsonObject so = sv.toObject();
            ViewStack s;
            s.unit = core::UnitTypeId(so.value("unit").toInt(-1));
            s.count = so.value("count").toInt();
            s.totalHp = so.value("totalHp").toInt(-1);
            s.maxHp = so.value("maxHp").toInt(-1);
            s.stars = so.value("stars").toInt();
            a.stacks.append(s);
        }
        v.armies.append(a);
    }
    for (const QJsonValue& tv : json.value("towns").toArray()) {
        const QJsonObject o = tv.toObject();
        ViewTown t;
        t.id = o.value("id").toInt();
        t.name = o.value("name").toString();
        t.race = core::RaceId(o.value("race").toInt(-1));
        t.owner = o.value("owner").toInt();
        t.pos = posOf(o);
        t.own = ownTeam(t.owner);
        t.mine = (t.owner == v.you);
        t.garrison = o.value("garrison").toInt();
        t.lastBuildDay = o.value("lastBuildDay").toInt();
        t.hiredThisWeek = o.value("hiredThisWeek").toBool();
        t.walls = o.value("walls").toInt();
        t.size = o.value("size").toInt();
        for (const QJsonValue& b : o.value("buildings").toArray()) t.buildings.append(core::BuildingTypeId(b.toInt(-1)));
        for (const QJsonValue& v : o.value("tavernOffers").toArray()) t.tavernOffers << core::HeroTemplateId(v.toInt(-1));
        for (const QJsonValue& bv : o.value("buildOptions").toArray())
            t.buildOptions.append({core::BuildingTypeId(bv.toObject().value("id").toInt(-1)), bv.toObject().value("why").toString()});
        for (const QJsonValue& rv : o.value("recruitOptions").toArray())
            t.recruitOptions.append({core::UnitTypeId(rv.toObject().value("unit").toInt(-1)), rv.toObject().value("available").toInt()});
        v.towns.append(t);
    }
    for (const QJsonValue& mv : json.value("mines").toArray()) {
        const QJsonObject o = mv.toObject();
        v.mines.append({o.value("id").toInt(), core::ResourceId(o.value("resource").toInt()), o.value("dailyAmount").toInt(),
                        o.value("owner").toInt(), posOf(o)});
    }
    for (const QJsonValue& dv : json.value("mapDwellings").toArray()) {
        const QJsonObject o = dv.toObject();
        ViewDwelling d;
        d.id = o.value("id").toInt();
        d.unit = core::UnitTypeId(o.value("unit").toInt(-1));
        d.owner = o.value("owner").toInt();
        d.pos = posOf(o);
        d.available = o.value("available").toInt(-1);
        v.dwellings.append(d);
    }
    for (const QJsonValue& ov : json.value("mapObjects").toArray()) {
        const QJsonObject o = ov.toObject();
        ViewObject m;
        m.id = o.value("id").toInt();
        m.artifact = o.value("kind").toString() == "artifact";
        m.chest = o.value("kind").toString() == "chest";
        m.experience = o.value("experience").toInt();
        m.artifactId = core::ArtifactId(o.value("artifact").toInt(-1));
        m.site = o.value("site").toString();
        for (const QJsonValue& h : o.value("giftFor").toArray()) m.giftFor << h.toInt();
        m.quest = o.value("quest").toString();
        m.questDone = o.value("questDone").toBool();
        m.resources = amounts(o.value("resources"));
        m.pos = posOf(o);
        v.objects.append(m);
    }
    if (json.value("battle").isObject()) {
        const QJsonObject b = json.value("battle").toObject();
        ViewBattle& vb = v.battle;
        vb.present = true;
        vb.width = b.value("width").toInt();
        vb.height = b.value("height").toInt();
        vb.round = b.value("round").toInt();
        vb.active = b.value("active").toInt();
        vb.yourSide = b.value("yourSide").toInt();
        const QJsonArray sides = b.value("sides").toArray();
        for (int s = 0; s < 2 && s < sides.size(); ++s) vb.sideOwner[s] = sides[s].toObject().value("owner").toInt();
        for (const QJsonValue& uv : b.value("units").toArray()) {
            const QJsonObject u = uv.toObject();
            ViewBattleUnit bu;
            bu.id = u.value("id").toInt();
            bu.side = u.value("side").toInt();
            bu.unit = core::UnitTypeId(u.value("unit").toInt(-1));
            bu.count = u.value("count").toInt();
            bu.frontHp = u.value("frontHp").toInt();
            bu.maxHp = u.value("maxHp").toInt();
            bu.hex = {u.value("x").toInt(), u.value("y").toInt()};
            bu.shots = u.value("shots").toInt();
            bu.retaliated = u.value("retaliated").toBool();
            bu.stars = u.value("stars").toInt();
            bu.range = u.value("range").toInt();
            bu.size = std::clamp(u.value("size").toInt(1), 1, 2);
            vb.units.append(bu);
        }
        for (const QJsonValue& h : b.value("reachable").toArray())
            vb.reachable.append({h.toArray().at(0).toInt(), h.toArray().at(1).toInt()});
        for (const QJsonValue& a : b.value("attackable").toArray()) vb.attackable.append(a.toInt());
        for (const QJsonValue& a : b.value("shootable").toArray()) vb.shootable.append(a.toInt());
        vb.canShoot = b.value("canShoot").toBool();
        vb.canWait = b.value("canWait").toBool();
        vb.canRetreat = b.value("canRetreat").toBool();
        vb.surrenderCost = b.contains("surrenderCost") ? b.value("surrenderCost").toInt() : -1;
        vb.townDefense = b.value("townDefense").toInt();
        vb.terrain = b.value("terrain").toInt(-1);
        const QJsonObject siege = b.value("siege").toObject();
        vb.wallLevel = siege.value("level").toInt();
        for (const QJsonValue& w : siege.value("walls").toArray()) {
            const QJsonArray a = w.toArray();
            vb.walls.insert(core::Pos{a[0].toInt(), a[1].toInt()}, a[2].toInt());
        }
        vb.wallMaxHp = siege.value("wallMaxHp").toInt();
        const QJsonArray gate = siege.value("gate").toArray();
        if (gate.size() == 2) vb.gate = core::Pos{gate[0].toInt(), gate[1].toInt()};
        for (const QJsonValue& t : siege.value("towers").toArray()) vb.towers.append(core::Pos{t.toArray()[0].toInt(), t.toArray()[1].toInt()});
        vb.engineBuilt = siege.value("engineBuilt").toBool();
        vb.canBuildEngine = siege.value("canBuildEngine").toBool();
        for (const QJsonValue& h : b.value("obstacles").toArray())
            vb.obstacles.append({h.toArray().at(0).toInt(), h.toArray().at(1).toInt()});
        for (const QJsonValue& sv : b.value("unitSpells").toArray()) {
            const QJsonObject so = sv.toObject();
            vb.unitSpells.append({core::SpellId(so.value("id").toInt(-1)), so.value("target").toString() == "enemy",
                                  so.value("cost").toInt(), so.value("castable").toBool()});
        }
        if (b.value("hero").isObject()) {
            const QJsonObject hero = b.value("hero").toObject();
            vb.hasHero = true;
            vb.heroSpellPoints = hero.value("spellPoints").toInt();
            vb.heroHasCast = hero.value("hasCast").toBool();
            for (const QJsonValue& sv : hero.value("spells").toArray()) {
                const QJsonObject so = sv.toObject();
                vb.spells.append({core::SpellId(so.value("id").toInt(-1)), so.value("target").toString() == "enemy",
                                  so.value("cost").toInt(), so.value("castable").toBool()});
            }
        }
        if (vb.width <= 0 || vb.height <= 0) return fail("the battle has no field");
    }
    v.battleInProgress = json.value("battleInProgress").toBool();
    if (json.value("lastBattle").isObject()) {
        v.lastBattleId = json.value("lastBattle").toObject().value("id").toInt();
        v.lastBattleReport = json.value("lastBattle").toObject().value("report").toObject();
    }
    *out = v;
    return true;
}

}  // namespace kot::client

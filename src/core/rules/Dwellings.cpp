#include "core/rules/Dwellings.h"

#include <algorithm>

#include "core/content/ContentRegistry.h"
#include "core/rules/TownRules.h"

namespace kot::core {

namespace {
ActionResult fail(const QString& message) {
    ActionResult r;
    r.error = message;
    return r;
}

int distance(Pos a, Pos b) { return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y)); }

// The best upgrade of `unitId` this town can recruit right now. Follows the unit's
// upgrade chain and picks the highest rank among the town's built dwellings on it;
// a town with no upgrade just gets the original unit.
UnitTypeId importedUnit(const ContentRegistry& content, const Town& town, UnitTypeId unitId) {
    UnitTypeId best = unitId;
    const UnitDef* base = content.unit(unitId);
    int bestRank = base ? base->rank : -1;
    for (const Dwelling& d : dwellings(town, content)) {
        UnitTypeId step = unitId;
        for (int guard = 0; step.isValid() && guard < 16; ++guard) {
            if (step == d.unitId) {
                const UnitDef* def = content.unit(d.unitId);
                if (def && def->rank > bestRank) {
                    best = d.unitId;
                    bestRank = def->rank;
                }
                break;
            }
            const UnitDef* def = content.unit(step);
            step = def ? def->upgradesTo : UnitTypeId();
        }
    }
    return best;
}

bool sendOne(GameState& state, const ContentRegistry& content, MapDwelling& d, TownId town) {
    Town* t = state.town(town);
    if (!t || d.available <= 0) return false;
    t->importedUnits[importedUnit(content, *t, d.unitId)] += d.available;
    d.available = 0;
    return true;
}
}  // namespace

ActionResult recruitAtDwelling(GameState& state, const ContentRegistry& content,
                               MapDwellingId dwellingId, PlayerId player, int count,
                               ArmyId armyId) {
    MapDwelling* d = state.mapDwelling(dwellingId);
    if (!d) return fail(QStringLiteral("unknown dwelling"));
    if (!player.isValid() || d->owner != player) return fail(QStringLiteral("this dwelling is not yours"));
    if (count < 1) return fail(QStringLiteral("invalid count"));
    if (count > d->available)
        return fail(QStringLiteral("only %1 units available").arg(d->available));
    const UnitDef* unit = content.unit(d->unitId);
    if (!unit) return fail(QStringLiteral("unknown unit"));
    Army* army = state.army(armyId);
    if (!army) return fail(QStringLiteral("unknown army"));
    if (army->owner != player || army->pos != d->pos)
        return fail(QStringLiteral("the army is not at this dwelling"));

    const ActionResult paid = payAndAddUnits(content, *state.player(player), *unit, count, *army);
    if (paid.ok) d->available -= count;
    return paid;
}

SendReport sendDwellingUnitsToTown(GameState& state, const ContentRegistry& content, PlayerId player, TownId townId) {
    SendReport report;
    const Town* town = state.town(townId);
    if (!town || town->owner != player) return report;
    for (MapDwelling& d : state.mapDwellings()) {
        if (d.owner != player) continue;
        const int units = d.available;
        if (sendOne(state, content, d, townId)) {
            ++report.dwellingsEmptied;
            report.unitsSent += units;
        }
    }
    return report;
}

SendReport sendDwellingUnitsToClosestTown(GameState& state, const ContentRegistry& content, PlayerId player) {
    SendReport report;
    for (MapDwelling& d : state.mapDwellings()) {
        if (d.owner != player || d.available <= 0) continue;
        TownId best;
        int bestDistance = 0;
        for (const Town& t : state.towns()) {
            if (t.owner != player) continue;
            const int dist = distance(t.pos, d.pos);
            if (!best.isValid() || dist < bestDistance) {
                best = t.id;
                bestDistance = dist;
            }
        }
        const int units = d.available;
        if (best.isValid() && sendOne(state, content, d, best)) {
            ++report.dwellingsEmptied;
            report.unitsSent += units;
        }
    }
    return report;
}

}  // namespace kot::core

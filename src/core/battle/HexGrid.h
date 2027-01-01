#pragma once

#include <QList>

#include "core/model/Position.h"

namespace kot::core {

// The battle field: a hex grid in "odd-r" offset coordinates (x = column, y = row;
// odd rows are shifted half a hex to the right). Pos is reused as the hex coordinate.
namespace hex {

inline constexpr int kWidth = 15;
inline constexpr int kHeight = 11;

bool inBounds(Pos h);
// The (up to) 6 neighbours inside the field.
QList<Pos> neighbours(Pos h);
// Steps between two hexes.
int distance(Pos a, Pos b);
bool adjacent(Pos a, Pos b);
// Smallest distance between any hex in `a` and any hex in `b`.
int footprintDistance(const QList<Pos>& a, const QList<Pos>& b);

}  // namespace hex

// Hexes occupied by a battle stack of `size` hexes (1 or 2), anchored at `pos`
// on `side` (0 attacker, extends right; 1 defender, extends left). Two-hex stacks
// always lie horizontally on their row.
inline QList<Pos> battleFootprint(Pos pos, int side, int size) {
    if (size < 2) return {pos};
    return {pos, {pos.x + (side == 0 ? 1 : -1), pos.y}};
}

}  // namespace kot::core

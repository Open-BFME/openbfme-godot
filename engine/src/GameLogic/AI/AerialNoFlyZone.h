// OpenBFME. GPL-3.0.
// PORT-318: one entry of TheAerialPathfinder's no-fly list (RW 0xDE7958 + 0x10: {PolygonTrigger*, Real}). The list is per game
// (GameLogicSettings::noFlyZones): `trigger` points into the trigger list of the game's own map, which lives as long as the game.
#pragma once

struct TriggerArea;

namespace AerialPathfinder
{
struct NoFlyZone
{
	const TriggerArea *trigger = nullptr;
	float height = 0.0f;
};
} // namespace AerialPathfinder

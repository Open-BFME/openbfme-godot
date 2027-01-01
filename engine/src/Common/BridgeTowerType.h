// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (TerrainRoads.h).
//
// BridgeTowerType: which of a bridge's four corner towers. The index of RoadType::towerObjectName (getTowerObjectName RW 0x6813E2 reads
// +0x54 + 4 * type), of BridgeBehavior's tower ids (RW 0x8595E3) and of a bridge's record in the logic (GameLogic/Map/LogicBridge.h).

#pragma once

enum BridgeTowerType
{
	BRIDGE_TOWER_FROM_LEFT = 0,
	BRIDGE_TOWER_FROM_RIGHT = 1,
	BRIDGE_TOWER_TO_LEFT = 2,
	BRIDGE_TOWER_TO_RIGHT = 3,
	BRIDGE_MAX_TOWERS = 4,
};

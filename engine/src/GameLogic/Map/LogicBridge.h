// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (TerrainLogic.h, TerrainLogic.cpp).
//
// LogicBridges: TheTerrainLogic's list of bridges (Bridge, TerrainLogic + 0x40 on): where each bridge lies, the object it is, its four towers and the damage
// state the terrain last saw. BridgeBehavior finds its bridge here by position.
//
// TARGET FACTS (RotWK 2.01 / BFME2 1.06 game.dat, caveat S-001; the code is the same in both, only the addresses differ):
//   * Bridge::Bridge(Object *) RW 0x68141D (BFME2 0x680C21): the four corners are the object's box (GeometryInfo + 0x24 / + 0x28) turned by its orientation, at
//     its height; the ends are the middles of the left and right corners; the bounds are the corners' box. With a roads.ini Bridge block of the object's
//     template name it makes the four towers: TowerObjectName* at the corners, moved out along the bridge's width by the tower's bounding circle (a tower with
//     no template keeps the offset of the one before, 5.0 at first), each through createTower RW 0x67F1DF (BFME2 0x67EDBC): the bridge's team, the position,
//     the bridge's orientation (+ pi for the two FROM towers), linked with the bridge both ways, indestructible when the bridge is.
//   * addLandmarkBridgeToLogic RW 0x681A58 (BFME2 0x68125C): the new bridge goes to the head of the list; the game calls it for a map object whose template says
//     IsBridge = Yes, between its placing and its map properties (BFME2 0x64622F).
//   * findBridgeAt RW 0x67F76C (0x67F30A), isPointInArea RW 0x67F2D0 (0x67EEAD): the first bridge of the list whose bounds and whose two triangles hold (x, y).
//   * updateBridgeDamageStates RW 0x682654 (0x681EA5) -> updateDamageState RW 0x6823C2 (0x681C13): each bridge takes its object's damage state.
// DIFFERENCE: a load keeps a bridge whose object is gone, as the game that saved it does (TerrainLogic::LoadPostProcess, BFME2 0x6820A0, drops it): a peer
// that joins again from a snapshot must hold the same list as the others.
// NOT PORTED:
//   * the pathfinder's half (S-161): Pathfinder::addBridge gives a bridge a layer and changeBridgeState opens or closes it. Here a bridge has no layer, so
//     nobody can stand on one, and the two loops over who does when it falls (RW 0x68243B, BridgeBehavior RW 0x85A5E9) are not here either.
//   * the script conditions BRIDGE_BROKEN and BRIDGE_REPAIRED and the "changed this frame" flags only they read (RW 0x6823D5, 0x682431).
//   * bridges from the map's FLAG_BRIDGE_POINT1 / 2 pairs (Bridge::Bridge(BridgeInfo) RW 0x67FFA6, called by the client's bridge buffer): S-7223.

#pragma once

#include "Common/BridgeTowerType.h"
#include "GameClient/TerrainRoads.h" // RoadType: the roads.ini Bridge block
#include "GameLogic/Module/BehaviorModule.h" // BodyDamageType
#include "GameLogic/ObjectTypes.h"

#include <list>
#include <string>

class GameLogic;
class Object;
class StateHasher;
class ThingTemplate;
class Xfer;

struct LogicBridge
{
	std::string templateName; ///< the roads.ini Bridge block it uses (a landmark bridge: its object's template name)
	Coord3D from{}, to{};     ///< the middle of each end
	float width = 0.0f;
	Coord3D fromLeft{}, fromRight{}, toLeft{}, toRight{};
	float loX = 0.0f, loY = 0.0f, hiX = 0.0f, hiY = 0.0f; ///< the corners' bounds (not saved: made from them)
	BodyDamageType curDamageState = BODY_PRISTINE;        ///< the object's state when the terrain last looked
	ObjectID bridgeObjectID = INVALID_ID;
	ObjectID towerObjectID[BRIDGE_MAX_TOWERS] = { INVALID_ID, INVALID_ID, INVALID_ID, INVALID_ID };

	void makeBounds();
	bool isPointInArea(const Coord3D &p) const; ///< RW 0x67F2D0 (BFME2 0x67EEAD)
};

class LogicBridges
{
public:
	explicit LogicBridges(GameLogic &logic) : m_logic(logic) {}

	void reset(); ///< the bridges and the templates go
	void clear() { m_bridges.clear(); } ///< the bridges go (a load of a save without any)
	bool empty() const { return m_bridges.empty(); }
	size_t size() const { return m_bridges.size(); }

	// TheTerrainRoads' bridges: the Bridge blocks of roads.ini. An OCL or FXList of a block that the game does not have is reported and dropped, as
	// BridgeBehavior::resolveFX (RW 0x859AAD) gets NULL for it
	void setTemplates(const RoadTypeIndex &roads);
	// RW 0x6DC620 TerrainRoadCollection::findBridge: null for a name without a Bridge block
	const RoadType *findTemplate(const std::string &name) const;

	void addLandmarkBridge(Object &bridgeObject);  ///< RW 0x681A58 (BFME2 0x68125C)
	LogicBridge *findBridgeAt(const Coord3D &pos); ///< RW 0x67F76C (BFME2 0x67F30A)
	void updateDamageStates();                     ///< RW 0x682654 (BFME2 0x681EA5)
	const std::list<LogicBridge> &bridges() const { return m_bridges; } ///< newest first

	void crc(StateHasher &hasher) const;
	void xfer(Xfer &x); ///< the bridges; the templates are the game's data

private:
	Object *createTower(const Coord3D &pos, BridgeTowerType type, const ThingTemplate *tower, Object &bridge); ///< RW 0x67F1DF (BFME2 0x67EDBC)

	GameLogic &m_logic;
	RoadTypeIndex m_templates;
	std::list<LogicBridge> m_bridges;
};

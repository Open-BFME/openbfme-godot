// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (TerrainLogic.cpp).
// See GameLogic/Map/LogicBridge.h for the target facts.

#include "GameLogic/Map/LogicBridge.h"

#include "Common/AsciiString.h"
#include "Common/StateHash.h"
#include "Common/Thing/ThingFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/FXList.h"
#include "GameLogic/ConstructionSite.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/PointInTriangle2D.h"
#include "GameLogic/Module/BridgeBehavior.h"
#include "GameLogic/Module/BridgeTowerBehavior.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/ObjectGeometry.h"
#include "GameLogic/ObjectCreationList.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SnapshotXfer.h"

#include <algorithm>
#include <set>
#include <string>

using SimMath::addf32;
using SimMath::mulf32;
using SimMath::subf32;

namespace
{
constexpr float kPi = 3.14159274f; // RW 0xBDD388

Coord3D middle(const Coord3D &a, const Coord3D &b)
{
	return Coord3D{ mulf32(addf32(a.x, b.x), 0.5f), mulf32(addf32(a.y, b.y), 0.5f), mulf32(addf32(a.z, b.z), 0.5f) };
}

void addCoord(StateHasher &h, const Coord3D &c)
{
	h.addFloat(c.x);
	h.addFloat(c.y);
	h.addFloat(c.z);
}

// an effect name of a Bridge block the game does not have: NULL in retail (RW 0x859AAD), reported here
template <typename Known>
void dropUnknown(GameLogic &logic, const RoadType &bridge, const char *kind, std::string &name, const Known &known)
{
	if (name.empty() || AsciiStringUtil::compareNoCase(name, "None") == 0)
	{
		name.clear();
	}
	else if (!known(name))
	{
		logic.reportError("data\\ini\\roads.ini: Bridge " + bridge.name + ": the " + kind + " '" + name + "' is not defined: it is left out");
		name.clear();
	}
}
} // namespace

void LogicBridge::makeBounds()
{
	loX = std::min({ fromLeft.x, fromRight.x, toLeft.x, toRight.x });
	loY = std::min({ fromLeft.y, fromRight.y, toLeft.y, toRight.y });
	hiX = std::max({ fromLeft.x, fromRight.x, toLeft.x, toRight.x });
	hiY = std::max({ fromLeft.y, fromRight.y, toLeft.y, toRight.y });
}

bool LogicBridge::isPointInArea(const Coord3D &p) const
{
	if (loX > p.x || p.x > hiX || loY > p.y || p.y > hiY)
	{
		return false;
	}
	const Coord2D left1{ fromLeft.x, fromLeft.y }, right1{ fromRight.x, fromRight.y }, left2{ toLeft.x, toLeft.y }, right2{ toRight.x, toRight.y };
	return pointInTriangle2D(left1, right1, left2, p.x, p.y) || pointInTriangle2D(right1, left2, right2, p.x, p.y);
}

void LogicBridges::reset()
{
	m_bridges.clear();
	m_templates = RoadTypeIndex();
}

void LogicBridges::setTemplates(const RoadTypeIndex &roads)
{
	m_templates = RoadTypeIndex();
	auto knownFX = [](const std::string &name) { return TheFXListStore && TheFXListStore->findFXList(name); };
	auto knownOCL = [](const std::string &name) { return TheObjectCreationListStore && TheObjectCreationListStore->findObjectCreationList(name); };
	for (const auto &entry : roads.byName)
	{
		if (!entry.second.isBridge)
		{
			continue;
		}
		RoadType bridge = entry.second;
		for (int state = 0; state < RoadType::BODY_STATES; ++state)
		{
			for (int i = 0; i < RoadType::MAX_BRIDGE_BODY_FX; ++i)
			{
				dropUnknown(m_logic, bridge, "ObjectCreationList", bridge.damageToOCL[state][i], knownOCL);
				dropUnknown(m_logic, bridge, "FXList", bridge.damageToFX[state][i], knownFX);
				dropUnknown(m_logic, bridge, "ObjectCreationList", bridge.repairedToOCL[state][i], knownOCL);
				dropUnknown(m_logic, bridge, "FXList", bridge.repairedToFX[state][i], knownFX);
			}
		}
		m_templates.byName.emplace(entry.first, std::move(bridge));
	}
}

const RoadType *LogicBridges::findTemplate(const std::string &name) const
{
	return m_templates.find(name);
}

Object *LogicBridges::createTower(const Coord3D &pos, BridgeTowerType type, const ThingTemplate *towerTemplate, Object &bridge)
{
	if (!towerTemplate)
	{
		return nullptr;
	}
	Object *tower = m_logic.newObject(towerTemplate, bridge.getTeam(), ObjectStatusMaskType());
	if (!tower)
	{
		return nullptr;
	}
	if (!tower->getBodyModule())
	{
		m_logic.destroyObject(tower); // retail reads its null body for an indestructible bridge (RW 0x67F2B3) and when the bridge is hit (RW 0x85A256)
		return nullptr;
	}
	const bool from = type == BRIDGE_TOWER_FROM_LEFT || type == BRIDGE_TOWER_FROM_RIGHT;
	const float angle = from ? addf32(bridge.getOrientation(), kPi) : bridge.getOrientation(); // RW 0x67F249
	tower->setPosition(&pos);
	tower->setOrientation(angle);
	if (BridgeBehavior *span = BridgeBehavior::of(&bridge))
	{
		span->setTower(type, tower);
	}
	else
	{
		m_logic.reportError("the bridge " + bridge.getTemplate()->getName() + " has no BridgeBehavior: tower " + tower->getTemplate()->getName()
		                    + " is not linked from the bridge");
	}
	if (BridgeTowerBehavior *part = BridgeTowerBehavior::of(tower))
	{
		part->setBridge(&bridge);
		part->setTowerType(type);
	}
	else
	{
		m_logic.reportError("data\\ini\\roads.ini: tower " + tower->getTemplate()->getName()
		                    + " has no BridgeTowerBehavior or KindOf BRIDGE_TOWER: it is not linked to bridge " + bridge.getTemplate()->getName());
	}
	if (bridge.getBodyModule()->isIndestructible())
	{
		tower->getBodyModule()->setIndestructible(true);
	}
	return tower;
}

void LogicBridges::addLandmarkBridge(Object &obj)
{
	if (!obj.getBodyModule())
	{
		// retail reads the null body (RW 0x67F2A1 with a tower, RW 0x6823F6 for the damage state)
		m_logic.reportError("the bridge " + obj.getTemplate()->getName() + " has no Body: it stands without towers and is no bridge of the terrain");
		return;
	}
	LogicBridge b;
	b.templateName = obj.getTemplate()->getName();
	b.bridgeObjectID = obj.getID();

	// RW 0x681485 .. 0x68158D (SSE after the two x87 trigonometric functions)
	const Coord3D pos = *obj.getPosition();
	float halfX, halfY;
	ObjectGeometry::halfExtents(obj.geometryShapes(), halfX, halfY);
	b.width = mulf32(halfY, 2.0f);
	const float c = SimMath::cosf32(obj.getOrientation()), s = SimMath::sinf32(obj.getOrientation());
	const float xc = mulf32(c, halfX), yc = mulf32(c, halfY), xs = mulf32(s, halfX), ys = mulf32(s, halfY);
	b.fromLeft = Coord3D{ subf32(subf32(pos.x, xc), ys), subf32(addf32(pos.y, yc), xs), pos.z };
	b.toLeft = Coord3D{ subf32(addf32(xc, pos.x), ys), addf32(addf32(xs, pos.y), yc), pos.z };
	b.fromRight = Coord3D{ addf32(subf32(pos.x, xc), ys), subf32(subf32(pos.y, yc), xs), pos.z };
	b.toRight = Coord3D{ addf32(addf32(ys, xc), pos.x), addf32(subf32(pos.y, yc), xs), pos.z };
	b.from = middle(b.fromLeft, b.fromRight);
	b.to = middle(b.toLeft, b.toRight);
	b.makeBounds();

	if (const RoadType *bridge = findTemplate(b.templateName)) // RW 0x681827
	{
		// the unit vector across the bridge, from the right side to the left (RW 0x403312)
		float vx = subf32(b.toLeft.x, b.toRight.x), vy = subf32(b.toLeft.y, b.toRight.y);
		const float len = SimMath::length2d(vx, vy);
		if (len != 0.0f)
		{
			const float inv = SimMath::divf32(1.0f, len);
			vx = mulf32(inv, vx);
			vy = mulf32(vy, inv);
		}
		const Coord3D corners[BRIDGE_MAX_TOWERS] = { b.fromLeft, b.fromRight, b.toLeft, b.toRight };
		float offset = 5.0f; // RW 0x681883: half a path cell
		for (int i = 0; i < BRIDGE_MAX_TOWERS; ++i)
		{
			const BridgeTowerType type = (BridgeTowerType)i;
			const ThingTemplate *towerTemplate = m_logic.things().findTemplate(bridge->towerObjectName[i]);
			if (towerTemplate)
			{
				offset = ConstructionSite::geometryBounds(ObjectGeometry::cachedShapesOf(*towerTemplate)).circle; // the template's + 0xB0
			}
			Coord3D at = corners[i];
			if (type == BRIDGE_TOWER_FROM_LEFT || type == BRIDGE_TOWER_TO_LEFT)
			{
				at.x = addf32(mulf32(offset, vx), at.x);
				at.y = addf32(mulf32(offset, vy), at.y);
			}
			else
			{
				at.x = subf32(at.x, mulf32(offset, vx));
				at.y = subf32(at.y, mulf32(offset, vy));
			}
			if (Object *tower = createTower(at, type, towerTemplate, obj))
			{
				b.towerObjectID[i] = tower->getID();
			}
			else
			{
				// retail reads the id of a null tower here (RW 0x681979)
				m_logic.reportError("data\\ini\\roads.ini: Bridge " + bridge->name + ": the tower object '" + bridge->towerObjectName[i] + "' cannot be made: the bridge stands without it");
			}
		}
	}
	m_logic.noteStop("[S-161] a bridge of its own kind (template with IsBridge = Yes) has no layer in the pathfinder: nobody can cross it or fall with it");
	m_bridges.push_front(b); // RW 0x681A91 .. 0x681A94
}

LogicBridge *LogicBridges::findBridgeAt(const Coord3D &pos)
{
	for (LogicBridge &b : m_bridges)
	{
		if (b.isPointInArea(pos))
		{
			return &b;
		}
	}
	return nullptr;
}

void LogicBridges::updateDamageStates()
{
	for (LogicBridge &b : m_bridges)
	{
		if (b.bridgeObjectID == INVALID_ID)
		{
			continue;
		}
		const Object *bridge = m_logic.findObjectByID(b.bridgeObjectID);
		if (!bridge)
		{
			b.bridgeObjectID = INVALID_ID; // RW 0x6824EC
			continue;
		}
		// the rest of RW 0x6823C2 is the pathfinder's: the layer closed when the bridge falls (its units take 999999 FALLING damage, SPLATTED) and opened
		// when it stands again without scaffolding (S-161)
		const BodyModuleInterface *body = bridge->getBodyModule();
		if (!body)
		{
			m_logic.reportError("the bridge object " + std::to_string(b.bridgeObjectID) + " (" + bridge->getTemplate()->getName() + ") has no Body: damage state skipped");
			continue;
		}
		b.curDamageState = body->getDamageState();
	}
}

void LogicBridges::crc(StateHasher &h) const
{
	h.addU32((std::uint32_t)m_bridges.size());
	for (const LogicBridge &b : m_bridges)
	{
		h.addString(b.templateName);
		addCoord(h, b.from);
		addCoord(h, b.to);
		h.addFloat(b.width);
		addCoord(h, b.fromLeft);
		addCoord(h, b.fromRight);
		addCoord(h, b.toLeft);
		addCoord(h, b.toRight);
		h.addU32((std::uint32_t)b.curDamageState);
		h.addU32(b.bridgeObjectID);
		for (ObjectID tower : b.towerObjectID)
		{
			h.addU32(tower);
		}
	}
}

void LogicBridges::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	constexpr size_t kBytes = 1 + 6 * 12 + 4 + 4 + 4 + 4 * BRIDGE_MAX_TOWERS; // an empty name, six corners and ends, the width, the state, five ids
	std::list<LogicBridge> loaded;
	std::list<LogicBridge> &list = x.isLoading() ? loaded : m_bridges;
	SnapshotXfer::each(x, list, kBytes, [&x](LogicBridge &b) {
		x.xferAsciiString(&b.templateName);
		SnapshotXfer::coord3D(x, b.from);
		SnapshotXfer::coord3D(x, b.to);
		x.xferReal(&b.width);
		SnapshotXfer::coord3D(x, b.fromLeft);
		SnapshotXfer::coord3D(x, b.fromRight);
		SnapshotXfer::coord3D(x, b.toLeft);
		SnapshotXfer::coord3D(x, b.toRight);
		SnapshotXfer::enumIn(x, b.curDamageState, BODY_PRISTINE, BODY_RUBBLE, "a logic bridge's damage state");
		x.xferObjectID(&b.bridgeObjectID);
		for (ObjectID &tower : b.towerObjectID)
		{
			x.xferObjectID(&tower);
		}
		b.makeBounds();
	});
	if (x.isLoading())
	{
		std::set<ObjectID> seenBridges;
		std::set<ObjectID> seenTowers;
		for (const LogicBridge &b : loaded)
		{
			if (b.bridgeObjectID != INVALID_ID)
			{
				const Object *bridgeObj = m_logic.findObjectByID(b.bridgeObjectID);
				if (!bridgeObj || !bridgeObj->getBodyModule())
				{
					throw XferException("the snapshot's bridge '" + b.templateName + "' names object " + std::to_string(b.bridgeObjectID)
					                    + ", which is not a bridge object with a Body in the snapshot");
				}
				if (!seenBridges.insert(b.bridgeObjectID).second)
				{
					throw XferException("bridge object " + std::to_string(b.bridgeObjectID) + " is listed twice by the snapshot's bridges");
				}
			}
			for (const ObjectID towerId : b.towerObjectID)
			{
				if (towerId == INVALID_ID)
				{
					continue;
				}
				if (!seenTowers.insert(towerId).second)
				{
					throw XferException("bridge tower " + std::to_string(towerId) + " is listed twice by the snapshot's bridges");
				}
				const Object *towerObj = m_logic.findObjectByID(towerId);
				if (b.bridgeObjectID != INVALID_ID)
				{
					if (!towerObj || !towerObj->getBodyModule())
					{
						throw XferException("the snapshot's bridge '" + b.templateName + "' names tower " + std::to_string(towerId)
						                    + ", which is not a tower object with a Body in the snapshot");
					}
				}
				else if (towerObj && !towerObj->getBodyModule())
				{
					throw XferException("the snapshot's bridge '" + b.templateName + "' names tower " + std::to_string(towerId) + ", which has no Body");
				}
			}
		}
		m_bridges.swap(loaded);
	}
}

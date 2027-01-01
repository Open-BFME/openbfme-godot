// OpenBFME. GPL-3.0.
// See GameLogic/MapObjectLoop.h for the sources.

#include "GameLogic/MapObjectLoop.h"

#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"

#include "Common/Team.h"
#include "Common/Thing/ThingFactory.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/System/InvisibilityManager.h"
#include "GameLogic/Map/LogicBridge.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Map/TerrainTrees.h"
#include "Common/Upgrade.h"

#include <sstream>

namespace
{
// the property keys of RW 0x695A06 whose effect is not applied here (the list of GameClient/MapObjectDrawables.cpp, S-110)
const char *const kUnportedKeys[] = { "objectMaxHPs", "objectVeterancy", "objectExperienceLevel", "objectInitialStance", "objectBasePhase", "objectRecruitableAI",
	"objectSelectable", "objectStoppingDistance", "objectVisualRange", "objectShroudClearingDistance" };

void applyContained(Object &obj, const MapObjectDrawable &d, const MapObjectLoop::AfterCreate &after, size_t &contained, size_t &hordes)
{
	ContainModuleInterface *c = obj.getContain();
	if (!c || !c->getContainedItemsList() || c->getContainedItemsList()->empty())
	{
		return;
	}
	++hordes;
	for (Object *m : *c->getContainedItemsList())
	{
		++contained;
		if (after)
		{
			after(*m, d);
		}
	}
}

// Object::updateObjValuesFromMapProperties (RW 0x695A06), in its order. It runs before the object is complete, so what a create module makes then follows
// these settings: a horde makes its men by the health and the indestructible flag it is given here (HordeContain::createPayload), a transport its passengers by
// the flag (TransportContain::createPayload)
void applyMapProperties(Object &obj, const Dict &properties, MapObjectLoopResult &result)
{
	bool exists = false;
	const std::string name = properties.getAsciiString("objectName", &exists);
	if (exists)
	{
		obj.setName(name);
	}
	BodyModuleInterface *const body = obj.getBodyModule();
	ContainModuleInterface *const contain = obj.getContain();
	const int health = properties.getInt("objectInitialHealth", &exists);
	if (HordeContainInterface *const horde = contain ? contain->getHordeContainInterface() : nullptr)
	{
		horde->setInitialHealth(health); // RW 0x695AC0 .. 0x695AD8: also without the key (0, which costs a horde no man)
		result.initialHealthApplied += exists ? 1 : 0;
	}
	else if (exists && body)
	{
		body->setInitialHealth(health);
		++result.initialHealthApplied;
	}
	// lane SCRIPT-3: RW 0x695B35 .. 0x695B5C: objectAggressiveness -> the AI's attitude (RW 0x66E12A)
	const int aggressiveness = properties.getInt("objectAggressiveness", &exists);
	if (exists && obj.getAIUpdateInterface())
	{
		obj.getAIUpdateInterface()->setAttitude(aggressiveness);
	}
	// lane SCRIPT-2: RW 0x695C43 .. 0x695D19, each when the dict has the key (Object::setScriptStatus, RW 0x69317D). objectTargetable's drawable part (vslot 0x34)
	// is the client's
	auto scriptStatus = [&](const char *key, std::uint8_t bit, bool inverted) {
		const bool value = properties.getBool(key, &exists);
		if (exists)
		{
			obj.setScriptStatus(bit, value != inverted);
		}
	};
	scriptStatus("objectEnabled", 1, true);
	scriptStatus("objectPowered", 2, true);
	const bool indestructible = properties.getBool("objectIndestructible", &exists);
	if (exists && body)
	{
		body->setIndestructible(indestructible); // body vslot 0x88
		result.indestructibleApplied += indestructible ? 1 : 0;
	}
	scriptStatus("objectUnsellable", 4, false);
	scriptStatus("objectTargetable", 0x10, false);
	// lane UPGRADE-1. RW 0x695D87 .. 0x695E41: objectGrantUpgrade0, 1, ... ("%s%d", RW 0xC1222C) while the value is not empty; every name that is an upgrade
	// is given (Object::giveUpgrade, RW 0x69388B)
	for (int i = 0;; ++i)
	{
		const std::string upgrade = properties.getAsciiString("objectGrantUpgrade" + std::to_string(i));
		if (upgrade.empty())
		{
			break;
		}
		if (const UpgradeTemplate *u = TheUpgradeCenter ? TheUpgradeCenter->findUpgrade(upgrade) : nullptr)
		{
			obj.giveUpgrade(u);
			++result.upgradesGranted;
		}
	}
	for (const char *key : kUnportedKeys)
	{
		if (properties.known(key))
		{
			++result.unportedKeys[key];
		}
	}
}

// RW 0x6946D0 .. 0x69470C -> 0x693A9A: objectUpgradesList, names split at white space. A HORDE (RW 0x693AC6: tt + 0x115 & 0x20) none of whose men has the upgrade
// gives it to itself and to all of them; every other object gets it itself (RW 0x69388B)
void applyUpgradesList(Object &obj, const Dict &properties, MapObjectLoopResult &result)
{
	static const int kHorde = ObjectTemplateInfoBuilder::kindOfIndex("HORDE");
	const bool isHorde = kHorde >= 0 && obj.isKindOf((unsigned)kHorde);
	ContainModuleInterface *const contain = obj.getContain();
	HordeContainInterface *const horde = isHorde && contain ? contain->getHordeContainInterface() : nullptr;
	std::istringstream names(properties.getAsciiString("objectUpgradesList"));
	for (std::string name; names >> name;)
	{
		const UpgradeTemplate *u = TheUpgradeCenter ? TheUpgradeCenter->findUpgrade(name) : nullptr;
		if (!u || (isHorde && (!horde || horde->hasMemberWithUpgrade(*u))))
		{
			continue;
		}
		if (horde)
		{
			horde->giveUpgrade(u, true);
		}
		else
		{
			obj.giveUpgrade(u);
		}
		++result.upgradesGranted;
	}
}
} // namespace

MapObjectLoopResult MapObjectLoop::create(GameLogic &logic, const LoadedMap &map, const MapObjectDrawables &classified, const AfterCreate &afterCreate)
{
	MapObjectLoopResult result;
	result.stops = stopLines();
	ThingFactory &things = logic.things();
	PlayerList &players = logic.players();

	auto isBridgePass = [](const MapObjectDrawable &d) { return d.info && (d.info->isBridge || d.info->walkOnTopOfWall); };

	for (int pass = 0; pass < 2; ++pass)
	{
		const size_t firstOfPass = result.ids.size();
		for (const MapObjectDrawable &d : classified.drawables)
		{
			if (d.hordeMember || (d.fate != MAPOBJ_OBJECT && d.fate != MAPOBJ_OBJECT_BRIDGE) || !d.info)
			{
				continue;
			}
			if (isBridgePass(d) != (pass == 0))
			{
				continue;
			}
			const MapObject &o = map.chunks.objects.at(d.objectIndex);
			const ThingTemplate *tt = things.findTemplate(d.info->name); // the master template, as the retail loop finds it by name (RW 0x6D12E5)
			if (!tt)
			{
				result.errors.push_back("object " + std::to_string(d.objectIndex) + ": template '" + d.info->name + "' vanished");
				continue;
			}
			// the owner (RW 0x6A8F42)
			Team *team = players.teams().findTeam(d.owner);
			Team *const neutralTeam = players.getNeutralPlayer()->getDefaultTeam();
			if (!team)
			{
				team = neutralTeam;
				++result.ownerFallbacks["owner '" + d.owner + "' names no team: the neutral default team"];
			}
			// lane MAPCULL-1, RW 0x62DF7B .. 0x62DFE9 (BFME2 0x644D56, GameLogicInit.cpp:5283-5288): an object whose owner resolves to the neutral player's default
			// team while originalOwner starts with "Player_" (strncmp 7, RW 0xBFDC1C) is skipped before it is made, unless its template has KindOf
			// NEVER_CULL_FOR_MP (tt + 0x122 bit 1, index 209): a multiplayer slot nobody took leaves none of its map objects. Both passes run this body
			static const int kNeverCull = MapObjectCreation::kindOfIndex("NEVER_CULL_FOR_MP");
			if (team == neutralTeam && d.owner.compare(0, 7, "Player_") == 0 && !(kNeverCull >= 0 && d.info->kindOf_test(kNeverCull)))
			{
				++result.culledForMP;
				++result.culledByTemplate[d.info->name];
				continue;
			}
			Object *obj = logic.newObject(tt, team, ObjectStatusMaskType{});
			if (!obj)
			{
				result.errors.push_back("object " + std::to_string(d.objectIndex) + ": newObject made nothing");
				continue;
			}
			// the transform: orientation (or the terrain-aligned basis), then position (RW 0x62E0AF .. 0x62E13F)
			if (d.alignToTerrain)
			{
				obj->setTransform(&d.position, d.basis);
			}
			else
			{
				obj->setOrientation(d.angle);
				obj->setPosition(&d.position);
			}
			if (d.info->isBridge)
			{
				logic.bridges().addLandmarkBridge(*obj); // GameLogic's map object loop: TheTerrainLogic's addLandmarkBridgeToLogic RW 0x681A58
			}
			applyMapProperties(*obj, o.m_properties, result);
			AIWorld *const ai = logic.aiWorld();
			// lane WALL-4, RW 0x62E14C .. 0x62E15F (BFME2 decomp GameLogicInit.cpp:5574): the object takes the layer TheTerrainLogic->getLayerForDestination
			// (RW 0x680A75) names at its position (Object::setLayer RW 0x68BB9D): a map's unit on a wall top, a ramp or a walkway placed earlier in the list
			// starts on it. The port keeps a layer for an object with an AI only (the pathfinder's view of a unit)
			if (AIUpdateInterface *const oai = ai && ai->mapReady() ? obj->getAIUpdateInterface() : nullptr)
			{
				oai->setLayer(ai->pathfinder().getLayerAt(oai->adapter(), *obj->getPosition()));
			}
			obj->friend_onBuildComplete(); // RW 0x62E176: a map object is complete at birth (a resource building claims, a horde makes its men, ...)
			team->setActive();             // lane CAMP-1H: RW 0x62E17B .. 0x62E185: its team is activated (its OnCreate script runs at the next team update)
			if (ai)
			{
				ai->addObjectToPathfindMap(*obj); // RW 0x62E192 -> 0x6E85E9: the footprint of a placed structure enters the pathfinder's map at once (lane BUILD-1)
			}
			++result.created;
			result.bridgePass += pass == 0 ? 1 : 0;
			++result.byTemplate[d.info->name];
			result.ids.push_back(obj->getID());
			result.objectIndices.push_back(d.objectIndex);
			if (afterCreate)
			{
				afterCreate(*obj, d);
			}
			applyContained(*obj, d, afterCreate, result.contained, result.hordes);
		}
		// lane WALL-2: each pass ends with Object RW 0x694692 for the objects it made, given their map properties (the bridge pass RW 0x62F36B, before any object of
		// the second pass exists; the other objects RW 0x62F8EA): the behaviour modules' slot 45 (DynamicPortalBehaviour's portals), then the object's upgrade list.
		// INFERENCE (S-4853): in the creation order
		for (size_t i = firstOfPass; i < result.ids.size(); ++i)
		{
			if (Object *obj = logic.findObjectByID(result.ids[i]))
			{
				const Dict &properties = map.chunks.objects.at(result.objectIndices[i]).m_properties;
				obj->friend_onMapPlacement(&properties);
				applyUpgradesList(*obj, properties, result);
			}
		}
	}
	// lane STEALTH-1: the terrain tree list (RW TheTerrainLogic + 0x578): the loop's KindOf TREE map objects that go to the tree buffer (RW 0x62E44F -> 0x683D89, the
	// record made when the template has a tree draw module, RW 0x683DC2 .. 0x683E63) at their placed position; INFERENCE (S-1040): the list holds the positions only
	logic.invisibility().clearTrees();
	// lane SPELL-3: the same records in the logic's tree list (TerrainTrees, RW 0x683D89) on the bucket grid of the map including its border (RW 0x4622AC); the
	// client id is the map object index + 1 (S-930)
	logic.trees().reset();
	if (const TerrainLogic *terrain = logic.terrain())
	{
		float lx = 0.0f, ly = 0.0f, hx = 0.0f, hy = 0.0f;
		terrain->getMapExtentIncludingBorder(lx, ly, hx, hy);
		logic.trees().setExtent(lx, ly, hx, hy);
	}
	for (const MapObjectDrawable &d : classified.drawables)
	{
		if (d.fate != MAPOBJ_CLIENT_TREE || !d.info)
		{
			continue;
		}
		for (const MapDrawModule &m : d.info->draws)
		{
			if (m.kind == W3D_DRAWKIND_TREE)
			{
				logic.invisibility().addTree(d.position);
				if (d.info->tmpl)
				{
					logic.trees().addTree(*d.info->tmpl, d.position, (std::uint32_t)d.objectIndex + 1u);
				}
				break;
			}
		}
	}
	return result;
}

std::vector<std::string> MapObjectLoop::stopLines()
{
	return {
		"[S-150] live map objects (the absent-slot cull of RW 0x62DF7B is ported, MAPCULL-1): the order (IsBridge / WALK_ON_TOP_OF_WALL objects first, then the list order), the team lookup without the skirmish name remapping of RW 0x6A9031 (an owner that names no team gets the neutral default team) and the unported property keys are inference or not ported; horde members are made by a live HordeContain (S-149)",
	};
}

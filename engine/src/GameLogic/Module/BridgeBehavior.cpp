// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (BridgeBehavior.cpp).
// See GameLogic/Module/BridgeBehavior.h for the target facts.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/BridgeBehavior.h"

#include "Common/AsciiString.h"
#include "Common/RandomValue.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameClient/FXList.h"
#include "GameLogic/Combat/CombatState.h"
#include "GameLogic/Combat/WeaponDelivery.h" // the bones, ConvertBonePosToWorldPos
#include "GameLogic/ConstructionSite.h"
#include "GameLogic/Damage.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/LogicBridge.h"
#include "GameLogic/Module/BridgeScaffoldBehavior.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/ObjectGeometry.h"
#include "GameLogic/ObjectCreationList.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

using SimMath::addf32;
using SimMath::mulf32;
using SimMath::subf32;

namespace
{
constexpr double kTwoPi = 6.2831854820251465; // RW 0xBDD38C, the float 0x40C90FDB
const char kFile[] = "BridgeBehavior.cpp";

Coord3D minus(const Coord3D &a, const Coord3D &b)
{
	return Coord3D{ subf32(a.x, b.x), subf32(a.y, b.y), subf32(a.z, b.z) };
}

Coord3D scaled(const Coord3D &v, float f)
{
	return Coord3D{ mulf32(v.x, f), mulf32(v.y, f), mulf32(v.z, f) };
}

float lengthOf(const Coord3D &v)
{
	return (float)SimMath::length3d(v.x, v.y, v.z); // RW 0x403111, stored
}

// RW 0x403175
Coord3D normalized(const Coord3D &v)
{
	const float len = lengthOf(v);
	return len == 0.0f ? v : scaled(v, SimMath::divf32(1.0f, len));
}

// RW 0x405406 Coord2D::toAngle, before the store: the arc cosine stays wide for the caller that goes on with it
double toAngleWide(float x, float y)
{
	const float len = SimMath::length2d(x, y);
	if (len == 0.0f)
	{
		return 0.0;
	}
	float c = SimMath::divf32(x, len);
	if (-1.0f > c)
	{
		c = -1.0f;
	}
	else if (c > 1.0f)
	{
		c = 1.0f;
	}
	const double a = SimMath::acosDet((double)c);
	return 0.0f > y ? -a : a;
}

// the middle of an end of the bridge (RW 0x85A8F4 .. 0x85A9A3)
Coord3D middleOf(const Coord3D &left, const Coord3D &right)
{
	const Coord3D half = scaled(minus(left, right), 0.5f);
	return Coord3D{ addf32(half.x, right.x), addf32(half.y, right.y), addf32(half.z, right.z) };
}

// RW 0x73A302 parseFXList: "None" -> none; any other name must be an FXList
void parseFXName(INI *ini, std::string &name)
{
	name = ini->getNextToken();
	if (AsciiStringUtil::compareNoCase(name, "None") == 0)
	{
		name.clear();
		return;
	}
	if (!TheFXListStore)
	{
		throw INIException(3, "TheFXListStore==NULL");
	}
	TheFXListStore->parseFXListRef(name);
}

// RW 0x73A368 parseObjectCreationList: a name the store does not know is NULL; onDie's update names it when its time comes
void parseOCLName(INI *ini, std::string &name)
{
	name = ini->getNextToken();
	if (AsciiStringUtil::compareNoCase(name, "None") == 0)
	{
		name.clear();
	}
}

// RW 0x8597FF: "Delay:" <msec>, then optionally "Bone:" <name>
void parseTimeAndLocation(INI *ini, void *instance, BridgeBehaviorModuleData::TimedEffect &effect)
{
	const char *token = ini->getNextToken(ini->getSepsColon());
	if (AsciiStringUtil::compareNoCase(token, "Delay") != 0)
	{
		throw INIException(3, "Expected 'Delay' token, found '%s'", token);
	}
	INI::parseDurationUnsignedInt(ini, instance, &effect.delay, nullptr);
	token = ini->getNextTokenOrNull(ini->getSepsColon());
	if (token)
	{
		if (AsciiStringUtil::compareNoCase(token, "Bone") != 0)
		{
			throw INIException(3, "Expected 'Bone' token, found '%s'", token);
		}
		effect.boneName = ini->getNextAsciiString();
	}
}

// RW 0x85B11B / 0x85B1C5: one row, one entry
template <void (*ParseName)(INI *, std::string &)>
void parseTimedEffect(INI *ini, void *instance, void *store, const void *label)
{
	const char *token = ini->getNextToken(ini->getSepsColon());
	if (AsciiStringUtil::compareNoCase(token, static_cast<const char *>(label)) != 0)
	{
		throw INIException(3, "Expected '%s' token, found '%s'", static_cast<const char *>(label), token);
	}
	BridgeBehaviorModuleData::TimedEffect effect;
	ParseName(ini, effect.name);
	parseTimeAndLocation(ini, instance, effect);
	static_cast<std::vector<BridgeBehaviorModuleData::TimedEffect> *>(store)->push_back(effect);
}

#define BB_OFF(m) (int)offsetof(BridgeBehaviorModuleData, m)
const FieldParse kBridgeBehaviorFields[] = { // RW 0xC57338
	{ "LateralScaffoldSpeed", INI::parseVelocityReal, nullptr, BB_OFF(m_lateralScaffoldSpeed) },
	{ "VerticalScaffoldSpeed", INI::parseVelocityReal, nullptr, BB_OFF(m_verticalScaffoldSpeed) },
	{ "BridgeDieFX", parseTimedEffect<parseFXName>, "FX", BB_OFF(m_dieFX) },
	{ "BridgeDieOCL", parseTimedEffect<parseOCLName>, "OCL", BB_OFF(m_dieOCL) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef BB_OFF
} // namespace

void BridgeBehaviorModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kBridgeBehaviorFields);
}

BridgeBehavior::BridgeBehavior(Thing *thing, const BridgeBehaviorModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
{
}

BridgeBehavior *BridgeBehavior::of(const Object *obj)
{
	if (obj)
	{
		for (const auto &m : obj->modules())
		{
			if (auto *bridge = dynamic_cast<BridgeBehavior *>(m.get()))
			{
				return bridge;
			}
		}
	}
	return nullptr;
}

void BridgeBehavior::setTower(BridgeTowerType type, const Object *tower)
{
	if (type >= 0 && type < BRIDGE_MAX_TOWERS)
	{
		m_towerID[type] = tower ? tower->getID() : (ObjectID)INVALID_ID;
	}
}

ObjectID BridgeBehavior::getTowerID(BridgeTowerType type) const
{
	return type >= 0 && type < BRIDGE_MAX_TOWERS ? m_towerID[type] : (ObjectID)INVALID_ID;
}

LogicBridge *BridgeBehavior::findBridge() const
{
	return getObject()->logic().bridges().findBridgeAt(*getObject()->getPosition());
}

void BridgeBehavior::destroyTowersOnDelete()
{
	GameLogic &logic = getObject()->logic();
	for (ObjectID id : m_towerID)
	{
		if (Object *tower = logic.findObjectByID(id))
		{
			logic.destroyObject(tower);
		}
	}
}

// ---- damage -------------------------------------------------------------------------------------------------------------------

void BridgeBehavior::onDamage(const DamageInfo &info)
{
	Object *us = getObject();
	BodyModuleInterface *ourBody = us->getBodyModule();
	if (!ourBody)
	{
		return;
	}
	GameLogic &logic = us->logic();
	const float share = SimMath::pc24Div(info.m_input.m_amount, ourBody->getMaxHealth());
	const Object *source = logic.findObjectByID(info.m_input.m_sourceID);
	if (source && source->isKindOfName("BRIDGE_TOWER"))
	{
		return; // the tower has shared it already
	}
	for (ObjectID id : m_towerID)
	{
		if (Object *tower = logic.findObjectByID(id))
		{
			BodyModuleInterface *towerBody = tower->getBodyModule();
			if (!towerBody)
			{
				logic.reportError("BridgeBehavior of " + us->getTemplate()->getName() + ": tower " + std::to_string(id) + " has no Body");
				continue;
			}
			DamageInfo passed;
			passed.m_input.m_amount = SimMath::pc24Mul(towerBody->getMaxHealth(), share);
			passed.m_input.m_sourceID = us->getID();
			passed.m_input.m_damageType = info.m_input.m_damageType;
			passed.m_input.m_deathType = info.m_input.m_deathType;
			tower->attemptDamage(passed);
		}
	}
}

void BridgeBehavior::onHealing(const DamageInfo &info)
{
	Object *us = getObject();
	BodyModuleInterface *ourBody = us->getBodyModule();
	if (!ourBody)
	{
		return;
	}
	GameLogic &logic = us->logic();
	const float share = SimMath::pc24Div(info.m_input.m_amount, ourBody->getMaxHealth());
	const Object *source = logic.findObjectByID(info.m_input.m_sourceID);
	if (source && source->isKindOfName("BRIDGE_TOWER"))
	{
		return;
	}
	for (ObjectID id : m_towerID)
	{
		if (Object *tower = logic.findObjectByID(id))
		{
			BodyModuleInterface *towerBody = tower->getBodyModule();
			if (!towerBody)
			{
				logic.reportError("BridgeBehavior of " + us->getTemplate()->getName() + ": tower " + std::to_string(id) + " has no Body");
				continue;
			}
			tower->attemptHealing(SimMath::pc24Mul(towerBody->getMaxHealth(), share), us);
		}
	}
}

// ---- effects ------------------------------------------------------------------------------------------------------------------

Coord3D BridgeBehavior::randomSurfacePosition(const RoadType &type, const LogicBridge &bridge)
{
	GameLogicRandom &random = getObject()->logic().random();
	const Coord3D along = scaled(minus(bridge.toLeft, bridge.fromLeft), random.getValueReal(0.0f, 1.0f, kFile, 502));
	const Coord3D across = scaled(minus(bridge.fromRight, bridge.fromLeft), random.getValueReal(0.0f, 1.0f, kFile, 511));
	Coord3D pos{ addf32(addf32(bridge.fromLeft.x, across.x), along.x), addf32(addf32(bridge.fromLeft.y, across.y), along.y),
		addf32(addf32(bridge.fromLeft.z, across.z), along.z) };
	pos.z = SimMath::pc24Add(random.getValueReal(0.0f, type.transitionEffectsHeight, kFile, 525), pos.z);
	return pos;
}

void BridgeBehavior::playFX(const char *site, const std::string &fx, const Coord3D &pos)
{
	Object *us = getObject();
	FXEvent e;
	e.kind = FXEvent::POSITION_FX; // RW 0x494615(fx, pos, null, 0, null)
	e.site = site;
	e.frame = us->logic().getFrame();
	e.fxList = &fx;
	e.primary = us->getID();
	e.position = pos;
	e.conditions = us->getModelConditionBits();
	us->logic().fxEvents().emit(e);
}

void BridgeBehavior::doAreaEffects(const RoadType &type, const LogicBridge &bridge, const std::string &ocl, const std::string &fx)
{
	const ObjectCreationList *list = !ocl.empty() && TheObjectCreationListStore ? TheObjectCreationListStore->findObjectCreationList(ocl) : nullptr;
	if (!list && fx.empty())
	{
		return;
	}
	for (int i = 0; i < type.numFXPerType; ++i)
	{
		if (!fx.empty())
		{
			playFX("BridgeBehavior transition", fx, randomSurfacePosition(type, bridge));
		}
		if (list)
		{
			list->create(getObject()->logic(), getObject(), randomSurfacePosition(type, bridge));
		}
	}
}

void BridgeBehavior::onBodyDamageStateChange(const DamageInfo *, BodyDamageType oldState, BodyDamageType newState)
{
	if (newState != BODY_RUBBLE)
	{
		m_deathFrame = 0; // back from the dead
	}
	Object *us = getObject();
	LogicBridges &bridges = us->logic().bridges();
	const LogicBridge *bridge = findBridge();
	const RoadType *type = bridge ? bridges.findTemplate(bridge->templateName) : nullptr;
	if (!m_fxResolved)
	{
		if (!type)
		{
			bridges.updateDamageStates();
			return; // RW 0x859CC0: without a bridge and its Bridge block no transition effects follow
		}
		m_fxResolved = true;
	}
	if (!bridge)
	{
		bridges.updateDamageStates();
		return;
	}
	if (type)
	{
		const bool repaired = oldState > newState;
		const std::string &sound = repaired ? type->repairedToSound[newState] : type->damageToSound[newState];
		if (!sound.empty())
		{
			us->logic().fxEvents().emit(FXEventLog::objectEvent(FXEvent::OBJECT_SOUND, "BridgeBehavior sound", us->logic().getFrame(), sound, *us));
		}
		for (int i = 0; i < RoadType::MAX_BRIDGE_BODY_FX; ++i)
		{
			if (repaired)
			{
				doAreaEffects(*type, *bridge, type->repairedToOCL[newState][i], type->repairedToFX[newState][i]);
			}
			else
			{
				doAreaEffects(*type, *bridge, type->damageToOCL[newState][i], type->damageToFX[newState][i]);
			}
		}
	}
	bridges.updateDamageStates();
}

Coord3D BridgeBehavior::effectPosition(const BridgeBehaviorModuleData::TimedEffect &effect, const RoadType *type, const LogicBridge *bridge)
{
	Object *us = getObject();
	if (!effect.boneName.empty())
	{
		// RW 0x68C5AF: the bone of the drawable, or the object's position
		ProjectileLaunchOffsets *provider = us->logic().combat().launchOffsets();
		float bone[12];
		return provider && provider->singleLogicalBone(*us, effect.boneName, bone) ? ConvertBonePosToWorldPos(*us, Coord3D{ bone[3], bone[7], bone[11] })
		                                                                           : *us->getPosition();
	}
	return type ? randomSurfacePosition(*type, *bridge) : *us->getPosition();
}

UpdateSleepTime BridgeBehavior::update()
{
	if (m_deathFrame == 0)
	{
		return UPDATE_SLEEP_NONE;
	}
	Object *us = getObject();
	GameLogic &logic = us->logic();
	const LogicBridge *bridge = findBridge();
	const RoadType *type = bridge ? logic.bridges().findTemplate(bridge->templateName) : nullptr;
	const UnsignedInt deathTime = logic.getFrame() - m_deathFrame;
	for (const BridgeBehaviorModuleData::TimedEffect &effect : m_data->m_dieFX)
	{
		if (effect.delay == deathTime)
		{
			// RW 0x859FD5..0x85A028 / BFME2 0x856F71..0x856FC4: retail computes the position (drawing randomSurfacePosition when boneless)
			// before calling FXList::doFXPos(fx, &pos, ...), which checks fx == NULL at RW 0x494618.
			const Coord3D pos = effectPosition(effect, type, bridge);
			if (!effect.name.empty())
			{
				playFX("BridgeDieFX", effect.name, pos);
			}
		}
	}
	for (const BridgeBehaviorModuleData::TimedEffect &effect : m_data->m_dieOCL)
	{
		if (effect.delay == deathTime)
		{
			// RW 0x85A0BC..0x85A110 / BFME2 0x857058..0x8570AC: "ParentObject" is no bone (list is made from the bridge object itself);
			// otherwise retail computes the position (drawing randomSurfacePosition when boneless) before checking ocl != NULL at RW 0x85A103 / BFME2 0x85709F.
			const Coord3D pos = effect.boneName == "ParentObject" ? *us->getPosition() : effectPosition(effect, type, bridge);
			const ObjectCreationList *list = TheObjectCreationListStore ? TheObjectCreationListStore->findObjectCreationList(effect.name) : nullptr;
			if (list)
			{
				list->create(logic, us, pos);
			}
			else if (!effect.name.empty())
			{
				logic.reportError("BridgeBehavior of " + us->getTemplate()->getName() + ": the ObjectCreationList '" + effect.name + "' is not defined: nothing is made");
			}
		}
	}
	return UPDATE_SLEEP_NONE;
}

void BridgeBehavior::onDie(const DieModuleInterface::Event &)
{
	GameLogic &logic = getObject()->logic();
	for (ObjectID id : m_towerID)
	{
		if (Object *tower = logic.findObjectByID(id))
		{
			tower->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
		}
	}
	m_deathFrame = logic.getFrame();
}

// ---- scaffolding --------------------------------------------------------------------------------------------------------------

bool BridgeBehavior::setScaffoldData(Object &obj, float angle, float sunkenHeight, const Coord3D &riseTo, const Coord3D &build, const Coord3D &bridgeCenter)
{
	const Coord3D sunken{ riseTo.x, riseTo.y, subf32(subf32(riseTo.z, sunkenHeight), 8.0f) };
	BridgeScaffoldBehavior *scaffold = BridgeScaffoldBehavior::of(&obj);
	obj.setPosition(&sunken);
	obj.setOrientation(angle);
	if (!scaffold)
	{
		// retail calls the null interface (RW 0x8599CC)
		obj.logic().reportError("BridgeBehavior: the scaffold object " + obj.getTemplate()->getName() + " has no BridgeScaffoldBehavior: it does not move");
		return false;
	}
	scaffold->setPositions(sunken, riseTo, build);
	scaffold->setMotion(STM_RISE);
	// all pieces arrive together: each crosses at a speed in proportion to its way
	const float toBuild = lengthOf(minus(build, riseTo));
	const float toCenter = lengthOf(minus(bridgeCenter, riseTo));
	scaffold->setLateralSpeed(mulf32(SimMath::divf32(toBuild, toCenter), m_data->m_lateralScaffoldSpeed));
	scaffold->setVerticalSpeed(m_data->m_verticalScaffoldSpeed);
	return true;
}

void BridgeBehavior::createScaffolding()
{
	if (m_scaffoldPresent)
	{
		return;
	}
	Object *us = getObject();
	GameLogic &logic = us->logic();
	const LogicBridge *bridge = findBridge();
	const RoadType *type = bridge ? logic.bridges().findTemplate(bridge->templateName) : nullptr;
	if (!type)
	{
		// retail reads the null bridge or block here (RW 0x85A7EF, 0x85A81E)
		logic.reportError("BridgeBehavior of " + us->getTemplate()->getName() + ": no roads.ini Bridge block: it gets no scaffolding");
		return;
	}
	const ThingTemplate *piece = logic.things().findTemplate(type->scaffoldObjectName);
	const ThingTemplate *support = piece ? logic.things().findTemplate(type->scaffoldSupportObjectName) : nullptr;
	if (!piece || !support)
	{
		logic.reportError("data\\ini\\roads.ini: Bridge " + type->name + ": the scaffold object '" + (piece ? type->scaffoldSupportObjectName : type->scaffoldObjectName) +
		                  "' is not a template: the bridge gets no scaffolding");
		return;
	}
	auto hasScaffoldBehavior = [](const ThingTemplate &tmpl) {
		for (const ThingTemplate::Nugget &n : tmpl.getFinalOverride()->behaviorModules().nuggets())
		{
			if (AsciiStringUtil::compareNoCase(n.name, "BridgeScaffoldBehavior") == 0)
			{
				return true;
			}
		}
		return false;
	};
	if (!hasScaffoldBehavior(*piece) || !hasScaffoldBehavior(*support))
	{
		// retail calls the null BridgeScaffoldBehavior interface (RW 0x8599CC); reject before spawning to avoid orphan objects
		const std::string &badName = !hasScaffoldBehavior(*piece) ? type->scaffoldObjectName : type->scaffoldSupportObjectName;
		logic.reportError("data\\ini\\roads.ini: Bridge " + type->name + ": the scaffold object '" + badName +
		                  "' has no BridgeScaffoldBehavior: the bridge gets no scaffolding");
		return;
	}
	auto heightOf = [](const std::vector<ObjectGeometry::Shape> &shapes) {
		return SimMath::pc24Add(ObjectGeometry::maxHeightAbovePosition(shapes), ObjectGeometry::maxHeightBelowPosition(shapes));
	};
	const std::vector<ObjectGeometry::Shape> &pieceShapes = ObjectGeometry::cachedShapesOf(*piece);
	float pieceMajor = 0.0f, pieceMinor = 0.0f;
	ObjectGeometry::halfExtents(pieceShapes, pieceMajor, pieceMinor);
	const float spacing = mulf32(ConstructionSite::geometryBounds(pieceShapes).circle, 2.0f);
	const float pieceHeight = heightOf(pieceShapes);
	const float supportHeight = heightOf(ObjectGeometry::cachedShapesOf(*support));
	// ConstructionSite::geometryBounds floors an empty or zero-extent shape at 0.01 (RW 0xAD2860), which would otherwise spawn length / 0.02 pieces
	if (pieceShapes.empty() || !(pieceMajor > 0.0f || pieceMinor > 0.0f) || !(spacing > 0.0f))
	{
		logic.reportError("data\\ini\\roads.ini: Bridge " + type->name + ": the scaffold piece '" + type->scaffoldObjectName
		                  + "' has no width: the bridge gets no scaffolding");
		return;
	}
	if (!(pieceHeight > 0.0f))
	{
		logic.reportError("data\\ini\\roads.ini: Bridge " + type->name + ": the scaffold piece '" + type->scaffoldObjectName
		                  + "' has no height: the bridge gets no scaffolding");
		return;
	}
	if (!(supportHeight > 0.0f))
	{
		// retail puts supports of no height under a piece for ever (RW 0x85AC19 .. 0x85ACCA)
		logic.reportError("data\\ini\\roads.ini: Bridge " + type->name + ": the scaffold support '" + type->scaffoldSupportObjectName + "' has no height: the bridge gets no scaffolding");
		return;
	}

	const Coord3D center = *us->getPosition();
	const Coord3D fromEnd = middleOf(bridge->fromLeft, bridge->fromRight);
	const Coord3D toEnd = middleOf(bridge->toLeft, bridge->toRight);
	const double fromAngleWide = toAngleWide(subf32(toEnd.x, fromEnd.x), subf32(toEnd.y, fromEnd.y));
	const float fromAngle = SimMath::fstpDword(fromAngleWide);
	const float toAngle = SimMath::fstpDword(SimMath::pc24AddW(fromAngleWide, kTwoPi)); // a whole turn, not half of one: both sides face alike
	const Coord3D across = minus(toEnd, fromEnd);
	const Coord3D forth = normalized(across);
	const Coord3D back = normalized(minus(fromEnd, toEnd));

	// the pieces that span the bridge, made in pairs from both ends (RW 0x85AA5D .. 0x85AAA2)
	const float pieces = SimMath::fstpDword(SimMath::ceilD(SimMath::pc24DivW(SimMath::length3d(across.x, across.y, across.z), (double)spacing)));
	const int count = SimMath::fistp32((double)pieces) + 1;
	const int pairs = SimMath::fistp32((double)SimMath::fstpDword(SimMath::ceilD(SimMath::pc24MulW((double)count, 0.5))));

	int made = 0;
	auto column = [&](const Coord3D &end, const Coord3D &dir, float angle, int step) {
		const float way = mulf32(SimMath::sseFromInt32(step), spacing);
		// 0.1 more in x, so that every piece has some way to go
		Coord3D build{ addf32(addf32(mulf32(way, dir.x), end.x), 0.1f), addf32(mulf32(way, dir.y), end.y), addf32(mulf32(way, dir.z), end.z) };
		auto place = [&](const ThingTemplate &what, float height, const Coord3D &riseTo, const Coord3D &buildAt, const Coord3D &middle) {
			if (Object *obj = logic.newObject(&what, us->getTeam(), ObjectStatusMaskType()))
			{
				if (setScaffoldData(*obj, angle, height, riseTo, buildAt, middle))
				{
					m_scaffoldIDs.push_back(obj->getID());
				}
				else
				{
					logic.destroyObject(obj);
				}
			}
		};
		place(*piece, pieceHeight, end, build, center);
		++made;
		// the supports under it, down to height 0
		Coord3D riseTo = end, middle = center;
		for (float left = end.z; left >= 0.0f; left = subf32(left, supportHeight))
		{
			riseTo.z = subf32(riseTo.z, supportHeight);
			build.z = subf32(build.z, supportHeight);
			middle.z = subf32(middle.z, supportHeight);
			place(*support, supportHeight, riseTo, build, middle);
		}
	};
	for (int i = 0; i < pairs; ++i)
	{
		column(fromEnd, forth, fromAngle, i);
		if (made < count)
		{
			column(toEnd, back, toAngle, i);
		}
	}
	m_scaffoldPresent = !m_scaffoldIDs.empty();
}

void BridgeBehavior::removeScaffolding()
{
	if (!m_scaffoldPresent)
	{
		return;
	}
	GameLogic &logic = getObject()->logic();
	for (ObjectID id : m_scaffoldIDs)
	{
		if (BridgeScaffoldBehavior *scaffold = BridgeScaffoldBehavior::of(logic.findObjectByID(id)))
		{
			scaffold->reverseMotion();
		}
	}
	m_scaffoldIDs.clear();
	m_scaffoldPresent = false;
}

bool BridgeBehavior::isScaffoldInMotion() const
{
	const GameLogic &logic = getObject()->logic();
	for (ObjectID id : m_scaffoldIDs)
	{
		const BridgeScaffoldBehavior *scaffold = BridgeScaffoldBehavior::of(logic.findObjectByID(id));
		if (scaffold && scaffold->getCurrentMotion() != STM_STILL)
		{
			return true;
		}
	}
	return false;
}

// ---- state --------------------------------------------------------------------------------------------------------------------

void BridgeBehavior::crc(StateHasher &hasher) const
{
	UpdateModule::crc(hasher);
	for (ObjectID id : m_towerID)
	{
		hasher.addU32(id);
	}
	hasher.addBool(m_scaffoldPresent);
	hasher.addU32((std::uint32_t)m_scaffoldIDs.size());
	for (ObjectID id : m_scaffoldIDs)
	{
		hasher.addU32(id);
	}
	hasher.addU32(m_deathFrame);
	hasher.addBool(m_fxResolved);
}

// RW 0x85AEE4 (BFME2 0x857E72), OpenBFME native framing (S-4190): the UpdateModule's part, the four towers, scaffolding present, its objects, the frame of the
// death, the Bridge block found. Version 1; no map of either game places an object with the module, so no save from before the port holds one
void BridgeBehavior::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	xferUpdateModule(x);
	ObjectID towers[BRIDGE_MAX_TOWERS];
	for (int i = 0; i < BRIDGE_MAX_TOWERS; ++i)
	{
		towers[i] = m_towerID[i];
		x.xferObjectID(&towers[i]);
		if (x.isLoading() && towers[i] != INVALID_ID)
		{
			if (const Object *tower = getObject()->logic().findObjectByID(towers[i]); tower && !tower->getBodyModule())
			{
				throw XferException("BridgeBehavior::xfer: tower object " + std::to_string(towers[i]) + " has no Body");
			}
		}
	}
	for (int i = 0; i < BRIDGE_MAX_TOWERS; ++i)
	{
		m_towerID[i] = towers[i];
	}
	x.xferBool(&m_scaffoldPresent);
	SnapshotXfer::ids(x, m_scaffoldIDs);
	x.xferUnsignedInt(&m_deathFrame);
	x.xferBool(&m_fxResolved);
}

void BridgeBehavior::registerClass(ModuleFactory &factory)
{
	factory.bindTypedData<BridgeBehaviorModuleData>("BridgeBehavior", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("BridgeBehavior", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const BridgeBehaviorModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("BridgeBehavior: the module data is not typed");
			}
			return std::make_unique<BridgeBehavior>(thing, typed);
		});
}

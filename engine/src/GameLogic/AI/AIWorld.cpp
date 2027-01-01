// OpenBFME. GPL-3.0.
// See GameLogic/AI/AIWorld.h for the sources and what is inference.

#include "GameLogic/AI/AIGarrisonStates.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Object/ObjectGeometry.h"
#include "GameLogic/Module/PortalModules.h"
#include "GameLogic/Module/CollideModule.h"
#include "GameLogic/Module/GateModules.h"
#include "GameLogic/Module/NotifyCrushModules.h"
#include "GameLogic/Module/SalvageCrateCollide.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/CombatQueries.h"
#include "GameLogic/Object/CollisionManager.h"
#include "GameLogic/Object/PartitionManager.h"

#include "Common/ArchiveFileSystem.h"
#include "Common/AsciiString.h"
#include "Common/JobSystem.h"
#include "Common/INI.h"
#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/Team.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/AI/AIPathfindConfig.h"
#include "GameLogic/AI/AIPathfindStops.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/SkirmishAI/SkirmishAIManager.h"
#include "GameLogic/AI/AIGroup.h"
#include "GameLogic/Combat/CombatLineOfSight.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/AI/AIStateMachine.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/SlavedUpdate.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"
#include "Common/INI/HostRealText.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace
{
const char *const kStopAI =
	"S-220 AIWorld reads the movement data of a template (Geometry*, FenceWidth, PathfindDiameter, SlopeLimitIndex, CanPathThroughGates, CrusherLevel, CrushableLevel) from the "
	"raw field slots and LocomotorSet through the real RW parser over the raw blocks; canCrushOrSquish is crusher level above crushable level (RW 0x68D524 not read); the "
	"Enhanced mode collision pass is a circle overlap over a 10-unit grid of the AI units (Original mode: CollisionManager.h; the partition's cells are not ported, S-142)";
// lane PHYS-1: what Enhanced mode's overlap pass is not (RW's collision manager, CollisionManager.h: Original mode), noted when the pass meets its first pair
const char *const kStopCollisionManager =
	"[S-780] collision, Enhanced mode only: the contact pairs are a circle overlap of the AI units' bounding circles (RotWK: the collision manager RW 0xDE4360, vtable 0xD0BF08, update "
	"vslot 0x28 RW 0xB6C420 -> 0xB6E6B0: RW 0xB6CF90 walks the contact table (0x493 buckets) and drops the entries of dead endpoints and clears the cached test of an entry "
	"with a dirty endpoint; RW 0xB6D8A0 is the broad phase (interval endpoints per collidable on up to three axes, a candidate pair table of 0x2B7B buckets, a contact "
	"entry when every axis overlaps); RW 0xB6D060 walks the contact table: the test vslot 0x20 when the cached result is invalid, then onCollide vslot 0x24 A -> B and "
	"B -> A with the normal reversed; both tables key the ordered id pair; the partition manager RW 0xDE4354, update RW 0xA3B4E0, is not read): eligibility, the pair "
	"order, the shape test (only bounding circles) and the location / normal (null) are not retail";
// lane PHYS-1 (review r1): AIUpdate::onCollide (RW 0x66E233) reacts to enemies only and PhysicsBehavior has no collide interface; allied path clearing is a separate
// mechanism (RW 0x6F503B / 0x6F53AF -> 0x66C66E -> 0x66DA5F, the move-away search RW 0x6FB231 and state 26)
const char *const kStopAlliedStack =
	"[S-781] collision: allied ground units overlap: AIUpdate::onCollide (RW 0x66E233) reacts to enemies only and PhysicsBehavior has no collide interface; RotWK's allied "
	"path clearing and crowd avoidance (RW 0x6F503B / 0x6F53AF -> 0x66C66E -> 0x66DA5F, move-away search RW 0x6FB231, AI state 26) is a separate mechanism; the cause of "
	"the measured member overlap is unverified";
// lane PATH-2 (item 2): the incremental registration of placed objects
const char *const kStopRegistration =
	"S-610 a placed structure's footprint enters the pathfinder at the creation sites the port has (map objects RW 0x62E192, starting bases RW 0x629EC9, construction, "
	"castle unpack, LiveGame::createObject as RW 0x62C98D, and OCL structures RW 0x5F1673); the other callers of RW addObjectToPathfindMap 0x6E85E9 (Object state changes "
	"RW 0x68B2A1 / 0x68BCDB / 0x6923EB / 0x694838 / 0x698BDA, RW 0x67B43B, 0x6AA755 and 39 module sites RW 0x797949 .. 0x911DB9) are not traced";

// ---- raw field readers (the object table's rows are kept as raw tokens, S-072) ------------------------------------------------
const RawTokens *rawField(const ThingTemplate &t, const char *name)
{
	const FieldValue *v = t.findField(name);
	return v ? std::get_if<RawTokens>(v) : nullptr;
}

// the first token of a field, macro-expanded as at parse time
std::string firstToken(const RawTokens &raw)
{
	if (raw.tokens.empty())
	{
		return std::string();
	}
	if (!raw.macros.empty() && raw.macros[0].isMacro)
	{
		return raw.macros[0].value;
	}
	return raw.tokens[0];
}

bool realField(const ThingTemplate &t, const char *name, float &out, std::vector<std::string> &errors)
{
	const FieldValue *v = t.findField(name);
	if (!v || std::holds_alternative<std::monostate>(*v))
	{
		return false;
	}
	if (const float *f = std::get_if<float>(v))
	{
		out = *f;
		return true;
	}
	if (const long long *n = std::get_if<long long>(v))
	{
		out = (float)*n;
		return true;
	}
	if (const RawTokens *raw = std::get_if<RawTokens>(v))
	{
		const std::string tok = firstToken(*raw);
		char *end = nullptr;
		const float f = strtofPortable(tok.c_str(), &end);
		if (!tok.empty() && end != tok.c_str())
		{
			out = f;
			return true;
		}
	}
	errors.push_back(std::string(name) + " has an unreadable value");
	return false;
}

bool intField(const ThingTemplate &t, const char *name, long long &out, std::vector<std::string> &errors)
{
	float f = 0.0f;
	if (!realField(t, name, f, errors))
	{
		return false;
	}
	out = SimMath::truncToInt32(f); // the INI integer: cvttss2si
	return true;
}

bool boolField(const ThingTemplate &t, const char *name, bool &out)
{
	const FieldValue *v = t.findField(name);
	if (!v)
	{
		return false;
	}
	if (const bool *b = std::get_if<bool>(v))
	{
		out = *b;
		return true;
	}
	if (const RawTokens *raw = std::get_if<RawTokens>(v))
	{
		const std::string tok = firstToken(*raw);
		if (tok.empty())
		{
			return false;
		}
		out = AsciiStringUtil::compareNoCase(tok, "Yes") == 0 || tok == "1" || AsciiStringUtil::compareNoCase(tok, "True") == 0;
		return true;
	}
	return false;
}

struct SetOwner : LocomotorSetOwner
{
	std::string name;
	bool hasAI = false;
	LocomotorSetTemplate set;
	const std::string &locomotorSetObjectName() const override { return name; }
	bool hasAIUpdateModule() const override { return hasAI; }
	bool aiUpdateHasLocomotorsFor(int) const override { return false; } // a later block of the same condition replaces the earlier (ChildObject semantics)
	LocomotorSetTemplate &locomotorSet() override { return set; }
};

void parseLocomotorBlocks(const ThingTemplate &tt, INIEnvironment &env, ObjectMovementInfo &out)
{
	std::string text;
	for (const RawBlock &b : tt.rawBlocks())
	{
		if (b.field != "LocomotorSet")
		{
			continue;
		}
		for (const RawLine &l : b.lines)
		{
			text += l.text;
			text += '\n';
		}
	}
	if (text.empty())
	{
		return;
	}
	SetOwner owner;
	owner.name = tt.getName();
	owner.hasAI = out.hasAIModule;
	// one private handler for the block: the INI machinery does the rest (macros, field parsers, errors) exactly as the retail load
	static SetOwner *current = nullptr;
	current = &owner;
	if (!env.blocks.contains("LocomotorSet"))
	{
		env.blocks.registerBlock("LocomotorSet", [](INI *ini) { parseLocomotorSet(ini, static_cast<LocomotorSetOwner *>(current), nullptr, nullptr); });
	}
	INI ini(env);
	try
	{
		ini.loadMemory(tt.getName() + "#LocomotorSet", std::vector<std::uint8_t>(text.begin(), text.end()), INI_LOAD_CHILD_OBJECT);
	}
	catch (const std::exception &e)
	{
		out.errors.push_back(std::string("LocomotorSet: ") + e.what());
	}
	current = nullptr;
	out.locomotorSets = std::move(owner.set);
}

void buildInfo(const ThingTemplate &tt, INIEnvironment &env, ObjectMovementInfo &out)
{
	for (const ThingTemplate::Nugget &n : tt.behaviorModules().nuggets())
	{
		if (n.data && n.data->isAiModuleData())
		{
			out.hasAIModule = true;
		}
	}
	std::vector<std::string> errs;
	float major = 0.0f, minor = 0.0f, height = 0.0f;
	realField(tt, "GeometryMajorRadius", major, errs);
	realField(tt, "GeometryMinorRadius", minor, errs);
	realField(tt, "GeometryHeight", height, errs);
	bool isSmall = false;
	boolField(tt, "GeometryIsSmall", isSmall);
	PathfindGeometryType type = PATHFIND_GEOMETRY_BOX;
	if (const RawTokens *g = rawField(tt, "Geometry"))
	{
		const std::string tok = firstToken(*g);
		if (AsciiStringUtil::compareNoCase(tok, "BOX") == 0) type = PATHFIND_GEOMETRY_BOX;
		else if (AsciiStringUtil::compareNoCase(tok, "CYLINDER") == 0) type = PATHFIND_GEOMETRY_CYLINDER;
		else if (AsciiStringUtil::compareNoCase(tok, "SPHERE") == 0) type = PATHFIND_GEOMETRY_SPHERE;
		else errs.push_back("Geometry '" + tok + "' is not BOX, CYLINDER or SPHERE");
		out.hasGeometry = true;
	}
	out.geometry.type = type;
	out.geometry.majorRadius = major;
	out.geometry.minorRadius = minor;
	out.geometry.height = height;
	out.geometry.isSmall = isSmall;
	// lane PATH-2 (S-341): the shape list the Geometry rows build in order (RW 0xAD4040 / 0xAD3BC0 and the rows that change the last shape,
	// GameLogic/Object/ObjectGeometry.h). Shape 0 gives the single-shape fields; the footprint (RW 0x936B7D) and the bounding circle / sphere
	// (RW 0xAD2860) read every shape. A template without a Geometry row keeps the fields above as its one shape.
	if (out.hasGeometry)
	{
		try
		{
			ObjectGeometry::fillPathfindGeometry(tt, out.geometry);
		}
		catch (const std::exception &e)
		{
			errs.push_back(std::string("Geometry: ") + e.what());
		}
	}
	realField(tt, "FenceWidth", out.fenceWidth, errs);
	realField(tt, "FenceXOffset", out.fenceXOffset, errs);
	realField(tt, "PathfindDiameter", out.pathfindDiameter, errs);
	long long v = 0;
	if (intField(tt, "SlopeLimitIndex", v, errs))
	{
		out.slopeLimitIndex = (int)v;
	}
	if (intField(tt, "FormationWidth", v, errs))
	{
		out.formationWidth = (int)v;
	}
	if (intField(tt, "FormationDepth", v, errs))
	{
		out.formationDepth = (int)v;
	}
	bool gates = true;
	if (boolField(tt, "CanPathThroughGates", gates))
	{
		out.canPathThroughGates = gates;
	}
	if (intField(tt, "CrusherLevel", v, errs))
	{
		out.crusherLevel = (unsigned)v;
	}
	if (intField(tt, "CrushableLevel", v, errs))
	{
		out.crushableLevel = (unsigned)v;
	}
	for (const std::string &e : errs)
	{
		out.errors.push_back(tt.getName() + ": " + e);
	}
	parseLocomotorBlocks(tt, env, out);
	for (std::string &e : out.errors)
	{
		if (e.compare(0, tt.getName().size(), tt.getName()) != 0)
		{
			e = tt.getName() + ": " + e;
		}
	}
}

// the KindOf bit of every PathfindKind, resolved against the binary's own table
struct KindBits
{
	int bit[PK_COUNT];
	int pathThroughEachOther;
	KindBits()
	{
		struct Map
		{
			PathfindKind kind;
			const char *name;
		};
		static const Map table[] = {
			{ PK_MINE, "MINE" },
			{ PK_PROJECTILE, "PROJECTILE" },
			{ PK_BRIDGE_TOWER, "BRIDGE_TOWER" },
			{ PK_DEFENSIVE_WALL, "DEFENSIVE_WALL" },
			{ PK_BLAST_CRATER, "BLAST_CRATER" },
			{ PK_STRUCTURE, "STRUCTURE" },
			{ PK_CAN_SEE_THROUGH_STRUCTURE, "CAN_SEE_THROUGH_STRUCTURE" },
			{ PK_INFANTRY, "INFANTRY" },
			{ PK_CAVALRY, "CAVALRY" },
			{ PK_MONSTER, "MONSTER" },
			{ PK_MACHINE, "MACHINE" },
			{ PK_DOZER, "DOZER" },
			{ PK_HARVESTER, "HARVESTER" },
			{ PK_AIRCRAFT, "AIRCRAFT" },
			{ PK_IMMOBILE, "IMMOBILE" },
			{ PK_HERO, "HERO" },
			{ PK_HORDE, "HORDE" },
			{ PK_SHIP, "SHIP" },
			{ PK_PATH_THROUGH_INFANTRY, "PATH_THROUGH_INFANTRY" },
			{ PK_HEAVY_MELEE_HITTER, "HEAVY_MELEE_HITTER" },
			{ PK_LARGE_RECTANGLE_PATHFIND, "LARGE_RECTANGLE_PATHFIND" },
			{ PK_WALK_ON_TOP_OF_WALL, "WALK_ON_TOP_OF_WALL" },
			{ PK_DO_NOT_CLASSIFY, "DO_NOT_CLASSIFY" },
			{ PK_SIEGE_LADDER, "SIEGE_LADDER" },
			{ PK_BLOCKING_GATE, "BLOCKING_GATE" },
			{ PK_SCALEABLE_WALL, "SCALEABLE_WALL" },
			{ PK_BASE_SITE, "BASE_SITE" },
			{ PK_WALL_UPGRADE, "WALL_UPGRADE" },
			{ PK_ATTACK_NEEDS_LINE_OF_SIGHT, "ATTACK_NEEDS_LINE_OF_SIGHT" },
			{ PK_CAN_SHOOT_OVER_WALLS, "CAN_SHOOT_OVER_WALLS" },
			{ PK_WALL_SEGMENT, "WALL_SEGMENT" },
			{ PK_WALL_GATE, "WALL_GATE" },
		};
		for (int &b : bit)
		{
			b = -1;
		}
		for (const Map &m : table)
		{
			bit[(int)m.kind] = ObjectTemplateInfoBuilder::kindOfIndex(m.name);
		}
		pathThroughEachOther = ObjectTemplateInfoBuilder::kindOfIndex("PATH_THROUGH_EACH_OTHER");
	}
};
const KindBits &kindBits()
{
	static const KindBits k;
	return k;
}

int statusIndex(const char *name)
{
	const int b = ObjectTemplateInfoBuilder::objectStatusIndex(name);
	if (b < 0)
	{
		throw std::logic_error(std::string("object status registry has no ") + name);
	}
	return b;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------------------
// config
// ---------------------------------------------------------------------------------------------------------------------------------
bool AIWorldConfigLoader::load(ArchiveFileSystem &fs, AIWorldConfig &out, std::string *error)
{
	AIWorldConfig c;
	if (!PathfindConfigLoader::load(fs, c.pathfind, error))
	{
		return false;
	}
	std::vector<std::uint8_t> bytes;
	if (!fs.readFile("data\\ini\\gamedata.ini", bytes, error))
	{
		return false;
	}
	const std::string text(bytes.begin(), bytes.end());
	std::string value;
	auto collect = [](void *user, const std::string &key, const std::string &val) {
		std::string *s = static_cast<std::string *>(user);
		if (AsciiStringUtil::compareNoCase(key, "MovementPenaltyDamageState") == 0)
		{
			*s = val;
		}
	};
	std::string err;
	if (!PathfindConfigLoader::scanBlock(text, "GameData", &err, collect, &value))
	{
		if (error)
		{
			*error = "data\\ini\\gamedata.ini: " + err;
		}
		return false;
	}
	if (value.empty())
	{
		if (error)
		{
			*error = "data\\ini\\gamedata.ini: key MovementPenaltyDamageState not found";
		}
		return false;
	}
	// ZH GlobalData: parseBodyDamageType over PRISTINE, DAMAGED, REALLYDAMAGED, RUBBLE
	static const char *const names[] = { "PRISTINE", "DAMAGED", "REALLYDAMAGED", "RUBBLE" };
	int index = -1;
	for (int i = 0; i < 4; ++i)
	{
		if (AsciiStringUtil::compareNoCase(value, names[i]) == 0)
		{
			index = i;
		}
	}
	if (index < 0)
	{
		if (error)
		{
			*error = "data\\ini\\gamedata.ini: MovementPenaltyDamageState '" + value + "' is not a body damage type";
		}
		return false;
	}
	c.movementPenaltyDamageState = index;
	out = c;
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------------------
// ObjectPathfindAdapter
// ---------------------------------------------------------------------------------------------------------------------------------
ObjectPathfindAdapter::ObjectPathfindAdapter(AIWorld &world, Object &object)
	: m_world(world)
	, m_object(&object)
{
}

AIUpdateInterface *ObjectPathfindAdapter::ai() const
{
	return m_object->getAIUpdateInterface();
}

PathfindObjectID ObjectPathfindAdapter::getID() const { return m_object->getID(); }
const Coord3D &ObjectPathfindAdapter::getPosition() const { return *m_object->getPosition(); }
float ObjectPathfindAdapter::getOrientation() const { return m_object->getOrientation(); }

// lane PATH-REBUILD: RW 0x70B9E0's vector is the object's facing; the port's transform basis holds the same cosine and sine (AIUpdateInterface::unitDirectionOf)
Coord2D ObjectPathfindAdapter::getUnitDirection2D() const
{
	// RW 0x70B9E0: the cosine and sine of the orientation (a unit vector); the transform's basis is the same for a yaw-only unit up to its rounding
	return PathfindObject::getUnitDirection2D();
}

float ObjectPathfindAdapter::getHeightAboveTerrain() const
{
	const Coord3D &p = *m_object->getPosition();
	return SimMath::subf32(p.z, m_object->logic().getGroundHeight(p.x, p.y));
}

// lane ATTACKPATH-1: RW 0x6E82C8 walks the behaviour modules (Object + 0x24C) for the first whose behaviour interface slot 0x68 (the SlavedUpdate interface) is
// not null and answers its slot 0, the slaver's id
PathfindObjectID ObjectPathfindAdapter::getSlaverID() const
{
	const SlavedUpdateInterface *s = SlavedUpdateInterface::of(*m_object);
	return s ? (PathfindObjectID)s->getSlaverID() : PATHFIND_INVALID_ID;
}

// lane ATTACKPATH-1: RW 0x70C55D -> RW 0x70C50C(0.0): not for the KindOf CAN_CLIMB_WALLS / SHIP (template + 0x11F & 0x81); else the height above the terrain
// (RW 0x70B8AE) + 0 over GlobalData Gravity (+ 0xC4) * -9 (RW 0xC1EBC0), x87 (the predicate AerialPathfinder and SlowDeathBehavior port)
bool ObjectPathfindAdapter::isSignificantlyAboveTerrain() const
{
	static const int kClimb = ObjectTemplateInfoBuilder::kindOfIndex("CAN_CLIMB_WALLS");
	static const int kShip = ObjectTemplateInfoBuilder::kindOfIndex("SHIP");
	if ((kClimb >= 0 && m_object->isKindOf((unsigned)kClimb)) || (kShip >= 0 && m_object->isKindOf((unsigned)kShip)))
	{
		return false;
	}
	const Coord3D &p = *m_object->getPosition();
	const float above = SimMath::pc24Add(SimMath::pc24Sub(p.z, m_object->logic().getGroundHeight(p.x, p.y)), 0.0f);
	return above > SimMath::pc24Mul(m_object->logic().settings().gravity, -9.0f);
}

// lane LOS-1: RW 0x68B58C(0), the attacker's current weapon (the IMMOBILE test of RW 0x6F4557 is the pathfinder's)
bool ObjectPathfindAdapter::hasCurrentWeapon() const
{
	const ObjectWeapons *w = m_object->getWeapons();
	return w && w->currentWeapon() != nullptr;
}

// lane LOS-1: RW 0x6CC6DD with the current weapon (CombatLineOfSight.h)
bool ObjectPathfindAdapter::isClearGoalFiringLineOfSightTerrain(const Coord3D &goalPos, const PathfindObject &victim) const
{
	const ObjectPathfindAdapter *v = dynamic_cast<const ObjectPathfindAdapter *>(&victim);
	const ObjectWeapons *w = m_object->getWeapons();
	const Weapon *weapon = w ? w->currentWeapon() : nullptr;
	if (!v || !weapon)
	{
		throw std::logic_error("LOS-1: the weapon terrain line (RW 0x6CC6DD) needs an object victim and the current weapon");
	}
	return CombatLineOfSight::isClearGoalFiringLineOfSightTerrain(*weapon, *m_object, goalPos, &v->object());
}

bool ObjectPathfindAdapter::isMobile() const
{
	return GarrisonRules::isMobile(*m_object); // RW 0x936B7D: RW 0x690E97 at 0x936C3E
}

bool ObjectPathfindAdapter::hasWallDrawable() const
{
	return m_world.wallMeshes() != nullptr; // RW 0x936CBB .. 0x936CC0
}

const PathfindWallGeometry *ObjectPathfindAdapter::getWallGeometry() const
{
	PathfindWallMeshSource *source = m_world.wallMeshes();
	if (!source)
	{
		return nullptr;
	}
	const Coord3D &p = *m_object->getPosition();
	const float angle = m_object->getOrientation(), scale = m_object->getInstanceScale();
	const ThingTemplate *tt = m_object->getTemplate();
	if (!m_wallLooked || tt != m_wallTemplate || p.x != m_wallPos.x || p.y != m_wallPos.y || p.z != m_wallPos.z || angle != m_wallAngle || scale != m_wallScale ||
		m_object->getModelConditionBits() != m_wallBits)
	{
		m_wallLooked = true;
		m_wallTemplate = tt;
		m_wallPos = p;
		m_wallAngle = angle;
		m_wallScale = scale;
		m_wallBits = m_object->getModelConditionBits();
		m_wallGeometry = PathfindWallGeometry();
		m_hasWall = source->wallGeometry(*m_object, m_wallGeometry) && !m_wallGeometry.empty();
	}
	return m_hasWall ? &m_wallGeometry : nullptr;
}

bool ObjectPathfindAdapter::isKindOf(PathfindKind kind) const
{
	const int bit = kindBits().bit[(int)kind];
	return bit >= 0 && m_object->isKindOf((unsigned)bit);
}

const ObjectMovementInfo &ObjectPathfindAdapter::info() const
{
	const ThingTemplate *tt = m_object->getTemplate();
	if (tt != m_infoTemplate || !m_info)
	{
		m_info = &m_world.movementInfo(*tt);
		m_infoTemplate = tt;
	}
	return *m_info;
}

const PathfindGeometry *ObjectPathfindAdapter::cachedGeometry() const
{
	if (m_object->keepsOwnGeometry())
	{
		return nullptr; // its own shape flags or another template's geometry (lane MODCOMPAT-MOD1): a copy made on first use
	}
	const ThingTemplate *tt = m_object->getTemplate();
	return tt == m_infoTemplate && m_info ? &m_info->geometry : nullptr;
}

const PathfindGeometry &ObjectPathfindAdapter::getGeometry() const
{
	// lane HUD-5: an object whose own GeometryInfo changed (Object + 0xA8, RW 0xAD3520) answers with its own shape flags (lane MODCOMPAT-MOD1: the object's
	// copy, Object::ownPathfindGeometry)
	return m_object->ownPathfindGeometry(info().geometry);
}

float ObjectPathfindAdapter::getFenceWidth() const { return info().fenceWidth; }
float ObjectPathfindAdapter::getFenceXOffset() const { return info().fenceXOffset; }
float ObjectPathfindAdapter::getPathfindDiameter() const { return info().pathfindDiameter; }
int ObjectPathfindAdapter::getSlopeLimitIndex() const { return info().slopeLimitIndex; }
bool ObjectPathfindAdapter::canPathThroughGates() const { return info().canPathThroughGates; }

bool ObjectPathfindAdapter::isRubble() const
{
	const BodyModuleInterface *body = m_object->getBodyModule();
	return body && body->getDamageState() == BODY_RUBBLE;
}

// RW 0x68B68A is the human test
bool ObjectPathfindAdapter::isComputerControlled() const
{
	const Player *p = m_object->getControllingPlayer();
	return p && p->getPlayerType() == PLAYER_COMPUTER;
}

bool ObjectPathfindAdapter::isSkirmishAIControlled() const
{
	// lane WALL-2, RW 0x6822E2 .. 0x682307: the player's skirmish AI flag (RW 0x6AAC66: player + 0x34 -> + 0x151; INFERENCE S-4851: a computer player) and
	// TheSkirmishAIManager's AI for the player (RW 0x6A950B: the port's SkirmishAIManager::findAI)
	const Player *p = m_object->getControllingPlayer();
	return p && p->getPlayerType() == PLAYER_COMPUTER && m_object->logic().skirmishAI().findAI(p->getPlayerIndex()) != nullptr;
}

unsigned ObjectPathfindAdapter::getCrusherLevel() const { return info().crusherLevel; }

PathfindRelationship ObjectPathfindAdapter::getRelationship(const PathfindObject &other) const
{
	const ObjectPathfindAdapter *o = dynamic_cast<const ObjectPathfindAdapter *>(&other);
	if (!o || !m_object->getTeam() || !o->m_object->getTeam())
	{
		return PATHFIND_NEUTRAL;
	}
	return (PathfindRelationship)(int)m_object->getTeam()->getRelationship(o->m_object->getTeam());
}

bool ObjectPathfindAdapter::canCrushOrSquish(const PathfindObject &other) const
{
	const ObjectPathfindAdapter *o = dynamic_cast<const ObjectPathfindAdapter *>(&other);
	if (!o)
	{
		return false;
	}
	return info().crusherLevel > o->info().crushableLevel; // S-220
}

const PathfindObject *ObjectPathfindAdapter::getContainer() const
{
	Object *c = m_object->getContainedBy();
	return c ? &m_world.adapterFor(*c) : nullptr;
}

const PathfindObject *ObjectPathfindAdapter::getTopContainer() const
{
	Object *top = m_object;
	while (top->getContainedBy())
	{
		top = top->getContainedBy();
	}
	return top == m_object ? this : &m_world.adapterFor(*top);
}

bool ObjectPathfindAdapter::hasContain() const { return m_object->getContain() != nullptr; }

// RW 0x68B47F: the goal slot and the position slot of the unit name the same cell
bool ObjectPathfindAdapter::isParked() const
{
	const ICoord2D g = m_world.pathfinder().pathfindGoalCell(m_object->getID());
	const ICoord2D c = m_world.pathfinder().curPathfindCell(m_object->getID());
	return g.x >= 0 && g.x == c.x && g.y == c.y;
}

bool ObjectPathfindAdapter::hasAI() const { return m_object->getAIUpdateInterface() != nullptr; }

bool ObjectPathfindAdapter::isStatusImmobile() const
{
	// lane QPATH-1: RW 0x6F5C30 .. 0x6F5C35, Object::testStatus(49) (RW 0x44DDEC); 49 = IMMOBILE (BitFlagNames.cpp:162)
	static const int immobile = CombatNames::status("IMMOBILE");
	return m_object->testStatus((unsigned)immobile);
}

bool ObjectPathfindAdapter::getAILocomotorInfo(PathfindLocomotorInfo &out) const
{
	// lane QPATH-1: RW 0x6F5C90 .. 0x6F5CCE: the AI (Object + 0x260) and its locomotor set (AI + 0x1CC)
	const AIUpdateInterface *a = m_object->getAIUpdateInterface();
	if (!a)
	{
		return false;
	}
	out = a->locomotorInfo();
	return true;
}

bool ObjectPathfindAdapter::inMoveAwaySearch() const
{
	// lane WALL-2: RW AI + 0x3CF, set only around the two getMoveAwayFromPath calls (RW 0x66DBFB / 0x66DC4B)
	const AIUpdateInterface *ai = m_object->getAIUpdateInterface();
	return ai && ai->movingAwaySearch();
}

PathfindObjectID ObjectPathfindAdapter::getIgnoredObstacleID() const
{
	AIUpdateInterface *a = ai();
	return a ? a->mover().ignoredObstacleID() : PATHFIND_INVALID_ID;
}

bool ObjectPathfindAdapter::canPathThroughUnits() const
{
	AIUpdateInterface *a = ai();
	return a && a->canPathThroughUnits();
}

bool ObjectPathfindAdapter::isAircraftThatAdjustsDestination() const
{
	AIUpdateInterface *a = ai();
	return a && a->isAircraftThatAdjustsDestination();
}

bool ObjectPathfindAdapter::isDoingGroundMovement() const
{
	AIUpdateInterface *a = ai();
	return a ? a->isDoingGroundMovement() : true;
}

int ObjectPathfindAdapter::aiPriority() const
{
	AIUpdateInterface *a = ai();
	return a ? a->pathPriority() : 0;
}

bool ObjectPathfindAdapter::hasLocomotor() const
{
	AIUpdateInterface *a = ai();
	return a && a->curLocomotor() != nullptr;
}

// RW 0x6ED21E: hypot(distance) / speed (seconds)
float ObjectPathfindAdapter::secondsToReach(float x, float y) const
{
	AIUpdateInterface *a = ai();
	if (!a || !a->curLocomotor())
	{
		return 0.0f;
	}
	const Coord3D &p = *m_object->getPosition();
	const float dist = SimMath::length2d(SimMath::subf32(x, p.x), SimMath::subf32(y, p.y));
	const float speed = a->curLocomotorSpeed();
	return speed > 0.0f ? SimMath::divf32(dist, speed) : 0.0f;
}

// lane PATHPERF-2: secondsToReach's position and speed (speed 0 without an AI or a locomotor: secondsToReach answers 0 then)
bool ObjectPathfindAdapter::reachInputs(float &x, float &y, float &speed) const
{
	const Coord3D &p = *m_object->getPosition();
	x = p.x;
	y = p.y;
	AIUpdateInterface *a = ai();
	speed = (a && a->curLocomotor()) ? a->curLocomotorSpeed() : 0.0f;
	return true;
}

// RW 0x66288A (AI vtable +0x228): false (stationary) unless the unit follows a path with a special node
bool ObjectPathfindAdapter::isStationary() const
{
	AIUpdateInterface *a = ai();
	if (!a || !a->curLocomotor())
	{
		return true;
	}
	const AIGoalType g = a->mover().goalType();
	if (g != AIGOAL_ON_PATH && g != AIGOAL_EXPLICIT_WITH_PATH)
	{
		return true;
	}
	const Path *path = a->mover().path();
	return !(path && path->hasExplicitZ());
}

// RW 0x936C57 (the footprint registration RW 0x936B7D, reached through 0x6E85E9): the one status that keeps an object out of the map is 0x58 = PHANTOM_STRUCTURE (the binary's
// status name table). An ordinary foundation (UNDER_CONSTRUCTION, status 2) is an obstacle from the moment it is placed (lane BUILD-1, review r1). The 0x4D of the earlier note
// (CAN_NOT_WALK_ON) is read by that function only for a WALK_ON_TOP_OF_WALL template (RW 0x936C8A: cannotWalkOn below).
bool ObjectPathfindAdapter::footprintSkippedByStatus() const
{
	static const int phantom = statusIndex("PHANTOM_STRUCTURE");
	return phantom >= 0 && m_object->testStatus((unsigned)phantom);
}

// RW 0x936C8A .. 0x936C95 (review of #63): RW 0x44DDEC(0x4D) = the object status CAN_NOT_WALK_ON (the binary's status name table)
bool ObjectPathfindAdapter::cannotWalkOn() const
{
	static const int cannot = statusIndex("CAN_NOT_WALK_ON");
	return cannot >= 0 && m_object->testStatus((unsigned)cannot);
}

// RW checkForMovement (0x6EBAA0), the enemy branch (BFME2 decomp PathfinderCheckForMovement.cpp): an enemy does not refuse the cell when it is the unit's
// target: the AI state machine's goal object (RW 0x8DBACE) or the current victim (RW 0x668303), or contained in one (a horde's member), or the target's own
// container (and its members). A unit without an AI, or with neither target, is refused
bool ObjectPathfindAdapter::ignoresAsTarget(const PathfindObject &other) const
{
	const ObjectPathfindAdapter *o = dynamic_cast<const ObjectPathfindAdapter *>(&other);
	AIUpdateInterface *ai = m_object->getAIUpdateInterface();
	if (!o || !ai)
	{
		return false;
	}
	const Object *unit = &o->object();
	const auto targets = [unit](const Object *t) { return t && (unit == t || unit->getContainedBy() == t); };
	const AIStateMachine *machine = ai->stateMachineOrNull(); // null before onObjectCreated or for a machineless loaded AI: no goal object
	if (const Object *goal = machine ? machine->goalObject() : nullptr)
	{
		if (targets(goal) || targets(goal->getContainedBy()))
		{
			return true;
		}
	}
	const Object *victim = ai->currentVictim();
	return victim && (targets(victim) || targets(victim->getContainedBy()));
}

bool ObjectPathfindAdapter::pathsThroughEachOther() const
{
	const int bit = kindBits().pathThroughEachOther;
	return bit >= 0 && m_object->isKindOf((unsigned)bit);
}

// lane PHYS-1 (INFERENCE S-783): RW AI + 0x16C read by RW 0x6F1C90 is taken to be the blocked-frame counter
int ObjectPathfindAdapter::aiBlockedFrames() const
{
	const AIUpdateInterface *a = ai();
	return a ? a->mover().blockedFrames() : 0;
}

// lane MOVE-3: RW 0x8E24D3's horde branch -> Object's contain (+ 0x258) slot 0x7C (the horde contain interface) -> its slot 0xC8 (RW 0x86EF13)
void ObjectPathfindAdapter::onHordeGoalChanged()
{
	ContainModuleInterface *contain = m_object->getContain();
	if (HordeContainInterface *h = contain ? contain->getHordeContainInterface() : nullptr)
	{
		h->reserveMemberGoals();
	}
}

bool ObjectPathfindAdapter::isEffectivelyDead() const
{
	return m_object->isEffectivelyDead();
}

bool ObjectPathfindAdapter::hordeFill(int &count, int &slots) const
{
	ContainModuleInterface *contain = m_object->getContain();
	HordeContainInterface *h = contain ? contain->getHordeContainInterface() : nullptr;
	if (h == nullptr || h->getSlotCapacity() <= 0)
	{
		return false;
	}
	count = (int)contain->getContainCount();
	slots = h->getSlotCapacity();
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------------------
// AIWorld
// ---------------------------------------------------------------------------------------------------------------------------------
AIWorld::AIWorld(GameLogic &logic, const AIWorldConfig &config, const INIMacroTable &macros)
	: m_logic(logic)
	, m_config(config)
	, m_env(std::make_unique<INIEnvironment>())
{
	m_env->macros = macros;
	m_pathfinder = std::make_unique<Pathfinder>(m_config.pathfind, this);
	m_moveWorld = std::make_unique<AIMoveWorld>(*m_pathfinder);
}

AIWorld::~AIWorld()
{
	detach();
}

void AIWorld::attach()
{
	if (m_attached)
	{
		return;
	}
	m_attached = true;
	m_logic.setAIWorld(this);
	m_hooksToken = m_logic.addWorldHooks([this](Object &o) { objectEnteredWorld(o); }, [this](Object &o) { objectLeftWorld(o); });
	m_hashToken = m_logic.addStateHashContributor([this](StateHasher &h) { crc(h); }, "pathfinder and AI movers", &m_hashRuns);
	m_logic.installPhaseWork("pathfinderQueue", [this]() { processPathfindQueue(); });
	m_logic.installPhaseWork("partitionAndCollision", [this]() {
		if (!m_logic.uber())
		{
			if (m_mapReady)
			{
				m_logic.collision().update(); // RW 0x62E94E
			}
			m_collisionPairs = m_logic.collision().touchingLastUpdate();
			m_collisionPairsSkipped = 0;
			return;
		}
		// the Uber profile's own passes
		processCollisions();
		processCrateContacts(); // lane MODCOMPAT-MOD1: the crates' contacts, after the AI units' pass (S-780)
		processGateContacts();  // lane GATECOLLIDE-1: the gates' contacts, after the crates' (S-1940)
	});
	// PROD-1's hand-off: what production asks the AI of a produced object (move to the rally point, follow the exit path, idle, regroup) runs here, at the call sites
	// production already has (GameLogic/AI/AICommandSink.h)
	m_logic.aiCommands().setHandler([this](Object &obj, const AICommand &c) { return executeCommand(obj, c); });
}

// the AICommandSink handler: the commands production issues (RW AICommandParms numbers, all with CMD_FROM_AI)
bool AIWorld::executeCommand(Object &obj, const AICommand &c)
{
	AIUpdateInterface *ai = obj.getAIUpdateInterface();
	if (!ai)
	{
		return false; // an object without an AI module cannot take it: counted by the sink as unexecuted
	}
	switch (c.type)
	{
		case AICMD_MOVE_TO_POSITION:
			if (c.path.empty())
			{
				return false;
			}
			ai->aiMoveToPosition(c.path.front(), c.source);
			return true;
		case AICMD_IDLE:
			ai->aiIdle(c.source);
			return true;
		case AICMD_FOLLOW_EXIT_PRODUCTION_PATH:
			if (c.path.empty())
			{
				return false;
			}
			ai->aiFollowPath(c.path, c.target != INVALID_ID ? m_logic.findObjectByID(c.target) : nullptr, c.source, true);
			return true;
		case AICMD_MOVE_TO_OBJECT:
		{
			Object *target = m_logic.findObjectByID(c.target);
			if (!target)
			{
				return false;
			}
			ai->aiMoveToObject(target, c.source);
			return true;
		}
		case AICMD_HORDE_RETURN_TO_FORMATION:
		{
			ContainModuleInterface *contain = obj.getContain();
			HordeContainInterface *horde = contain ? contain->getHordeContainInterface() : nullptr;
			if (!horde)
			{
				return false;
			}
			horde->updateFormation(); // the members walk back to their slots (the member pass runs again)
			return true;
		}
	}
	return false;
}

void AIWorld::detach()
{
	if (!m_attached)
	{
		return;
	}
	m_attached = false;
	m_logic.aiCommands().setHandler(AICommandSink::Handler());
	m_logic.removeWorldHooks(m_hooksToken); // the registrations capture this: they go with the world, never outlive it
	m_logic.removeStateHashContributor(m_hashToken);
	m_hooksToken = m_hashToken = 0;
	m_logic.installPhaseWork("pathfinderQueue", std::function<void()>());
	m_logic.installPhaseWork("partitionAndCollision", std::function<void()>());
	if (m_logic.aiWorld() == this)
	{
		m_logic.setAIWorld(nullptr);
	}
	// the world hooks stay installed in the logic (they are append only) but do nothing once detached
}

void AIWorld::reportMovementFailure(const Object &obj, const std::string &text)
{
	const std::string key = obj.getTemplate()->getName() + ": " + text;
	if (++m_failures[key] == 1)
	{
		m_errors.push_back("movement failure of " + key);
	}
}

void AIWorld::noteStop(const char *stop)
{
	// performance (diagnostics only): every ordinary AI update notes kStopUpdate. The text was looked up in the set (keys of ~300 characters sharing long
	// prefixes) each time; a text seen before is found by its address, its content compared once more (an address may be reused for another text)
	const auto fast = m_notedFast.find(stop);
	if (fast != m_notedFast.end() && std::strcmp(fast->second->c_str(), stop) == 0)
	{
		return;
	}
	const std::string_view text(stop);
	auto it = m_noted.find(text);
	if (it == m_noted.end())
	{
		it = m_noted.emplace(text).first;
	}
	if (m_notedFast.size() >= kNotedFastMax)
	{
		m_notedFast.clear(); // a caller that notes a temporary string brings a new address each time
	}
	m_notedFast[stop] = &*it;
}

std::vector<std::string> AIWorld::allStops()
{
	// every stop line of the movement lane: the world's own (S-220), the AI module's (S-221, S-222), the group commands' (S-223; lane MOVE-3: the group manager's
	// move order S-1831) and the horde's (S-224)
	std::vector<std::string> out{ kStopAI };
	for (const std::string &s : AIUpdateInterface::allStops())
	{
		out.push_back(s);
	}
	out.push_back(AIGroup::stopLine());
	out.push_back(AIGroup::planningStopLine());
	out.push_back(HordeContain::movementStop());
	return out;
}

std::string AIWorld::registrationStop()
{
	return kStopRegistration;
}

std::vector<std::string> AIWorld::stops() const
{
	std::vector<std::string> out;
	out.push_back(kStopAI);
	out.push_back(kStopRegistration);
	for (const std::string &s : m_noted)
	{
		if (std::find(out.begin(), out.end(), s) == out.end())
		{
			out.push_back(s);
		}
	}
	for (const std::string &s : m_pathfinder->stops())
	{
		if (std::find(out.begin(), out.end(), s) == out.end())
		{
			out.push_back(s);
		}
	}
	for (const auto &kv : m_ais)
	{
		for (const std::string &s : kv.second->stopsRaised())
		{
			if (std::find(out.begin(), out.end(), s) == out.end())
			{
				out.push_back(s);
			}
		}
	}
	return out;
}

// ---- the map ----------------------------------------------------------------------------------------------------------------------
void AIWorld::newMap(const PathfindTerrain &terrain)
{
	m_cratesValid = false; // lane MODCOMPAT-MOD1: the crate list is rebuilt from the objects by the next crate pass
	// RW 0x6EA1F2: classify the terrain, then every object's footprint, then the zones
	std::vector<PathfindObject *> structures;
	for (Object *o = m_logic.getFirstObject(); o; o = o->getNextObject())
	{
		if (o->isDestroyed())
		{
			continue;
		}
		ObjectPathfindAdapter &a = adapterFor(*o);
		if (a.isKindOf(PK_STRUCTURE) || a.getFenceWidth() > 0.0f)
		{
			structures.push_back(&a);
		}
	}
	m_pathfinder->setUberLimits(m_logic.uber()); // lane PATHPERF-4: selected profile must gate map-time reservations too
	m_pathfinder->newMap(terrain, &structures);
	m_mapReady = m_pathfinder->isMapReady();
}

// ---- objects ----------------------------------------------------------------------------------------------------------------------
ObjectPathfindAdapter &AIWorld::adapterFor(Object &obj)
{
	const size_t id = obj.getID();
	if (id >= m_adapters.size())
	{
		m_adapters.resize(id + 1);
	}
	std::unique_ptr<ObjectPathfindAdapter> &slot = m_adapters[id];
	if (!slot)
	{
		slot = std::make_unique<ObjectPathfindAdapter>(*this, obj);
	}
	return *slot;
}

ObjectPathfindAdapter *AIWorld::findAdapter(PathfindObjectID id) const
{
	if ((size_t)id >= m_adapters.size())
	{
		return nullptr;
	}
	return m_adapters[(size_t)id].get();
}

PathfindLayerEnum AIWorld::objectLayer(const Object &obj)
{
	if (const AIWorld *w = obj.logic().aiWorld())
	{
		if (const ObjectPathfindAdapter *a = w->findAdapter(obj.getID()))
		{
			return a->getLayer();
		}
	}
	return LAYER_GROUND;
}

Object *AIWorld::findObject(PathfindObjectID id) const
{
	return m_logic.findObjectByID(id);
}

PathfindObject *AIWorld::findObjectByID(PathfindObjectID id) const
{
	Object *o = m_logic.findObjectByID(id);
	if (!o)
	{
		return nullptr;
	}
	return &const_cast<AIWorld *>(this)->adapterFor(*o);
}

unsigned AIWorld::getFrame() const
{
	return m_logic.getFrame();
}

// lane UBER-MT (Enhanced only): searches on the job pool read the views of any object, so none may be made or filled there. A view and its movement info last
// as long as the object (its template never changes), so only the objects made since the last call are looked at
void AIWorld::prepareParallelSearches() const
{
	AIWorld &self = const_cast<AIWorld &>(*this);
	const PathfindObjectID end = m_logic.getNextObjectID();
	for (PathfindObjectID id = m_searchViewsTo; id < end; ++id)
	{
		if (Object *o = m_logic.findObjectByID(id))
		{
			self.adapterFor(*o).getCrushableLevel(); // reads info()
		}
	}
	m_searchViewsTo = end;
}

// lane WALL-2: RW 0x668AF8 AIUpdateInterface::notifyPathHasInvalidPortals (BFME2 WB 0xe599c0 the same body):
//   * a unit that is not a HORDE inside a container (RW 0x693A1A) passes it on to the container's AI when that has a path, else its path goes (RW 0x66276B);
//   * else the waypoint of the point ahead on its path (RW 0x766173, (node's next optimised ?: node) + 0x20): none, or still there -> the path goes; gone ->
//     a unit that is not a HORDE dies (RW 0x698EC3 kill(8, 0)); a HORDE classifies its members before / on / after the portal (the horde contain's slot 0x21C,
//     HordeContain::ClassifyBeforeOnAfterInvalidPortal), kills the ones on it (and the smaller side), clears the others' paths and stands past the portal
//     when more were after it: NOT PORTED (stop S-4852, reported): the horde's and its members' paths go;
//   * the path goes.
static void notifyPathHasInvalidPortals(AIWorld &world, AIUpdateInterface &ai)
{
	Object &obj = ai.adapter().object();
	if (!obj.isKindOfName("HORDE"))
	{
		if (Object *top = obj.getContainedBy())
		{
			AIUpdateInterface *cai = world.aiOf(*top);
			if (!cai)
			{
				return;
			}
			if (cai->mover().path())
			{
				notifyPathHasInvalidPortals(world, *cai);
			}
			else
			{
				ai.mover().destroyPath();
			}
			return;
		}
	}
	Path *path = ai.mover().path();
	if (!path)
	{
		return;
	}
	const LocomotorPathPoint pt = path->computePointAhead(ai.locomotor() ? ai.locomotor()->speed() : 40.0f);
	const PathNode *node = path->lastAheadNode();
	const PathNode *n = node ? (node->getNextOptimized() ? node->getNextOptimized() : node) : nullptr;
	(void)pt;
	const int id = n ? n->getWaypointID() : PathNode::NO_WAYPOINT;
	if (id != PathNode::NO_WAYPOINT && world.pathfinder().findWaypoint(id) == nullptr)
	{
		if (!obj.isKindOfName("HORDE"))
		{
			obj.kill(DAMAGE_UNRESISTABLE, 0); // RW 0x668D6E: kill(8, 0)
			return;
		}
		world.pathfinder().noteStop(pathstops::kPortalLostHorde);
		for (Object *o = world.logic().getFirstObject(); o; o = o->getNextObject())
		{
			if (o->getContainedBy() == &obj)
			{
				if (AIUpdateInterface *mai = world.aiOf(*o))
				{
					mai->mover().destroyPath();
				}
			}
		}
	}
	ai.mover().destroyPath();
}

std::function<bool(const PathfindObject &)> AIWorld::portalFilterOf(PathfindObjectID owner) const
{
	Object *o = m_logic.findObjectByID((ObjectID)owner);
	const DynamicPortalBehaviour *p = o ? DynamicPortalBehaviour::of(*o) : nullptr;
	return p ? p->waypointFilter() : std::function<bool(const PathfindObject &)>();
}

void AIWorld::onPathsLostPortals() const
{
	AIWorld &self = const_cast<AIWorld &>(*this);
	// RW 0x6E8454: TheGameLogic's objects (first RW 0x97338F, next + 0x8C), those with an AI (+ 0x260) whose path (+ 0x140) has invalid portals (RW 0x76573F)
	for (Object *o = m_logic.getFirstObject(); o; o = o->getNextObject())
	{
		AIUpdateInterface *ai = aiOf(*o);
		if (ai && ai->mover().path() && ai->mover().path()->hasInvalidPortals())
		{
			notifyPathHasInvalidPortals(self, *ai);
		}
	}
}

const ObjectMovementInfo &AIWorld::movementInfo(const ThingTemplate &tt)
{
	const ThingTemplate *key = tt.getFinalOverride();
	auto it = m_info.find(key);
	if (it == m_info.end())
	{
		std::unique_ptr<ObjectMovementInfo> info = std::make_unique<ObjectMovementInfo>();
		buildInfo(*key, *m_env, *info);
		info->geometry.cacheRadii(); // lane UBER-2B: a template's geometry never changes after buildInfo (see PathfindGeometry::cacheRadii)
		for (const std::string &e : info->errors)
		{
			if (std::find(m_errors.begin(), m_errors.end(), e) == m_errors.end())
			{
				m_errors.push_back(e);
			}
		}
		it = m_info.emplace(key, std::move(info)).first;
	}
	return *it->second;
}

void AIWorld::objectEnteredWorld(Object &obj)
{
	// a structure's footprint enters the map with newMap (the live game) or addObjectToPathfindMap (construction); nothing to do for the seam itself
	// lane MODCOMPAT-MOD1: a crate joins the crate contact pass (RW 0x68E31F registers it with the collision manager); a stale list is rebuilt whole
	if (m_cratesValid && CrateCollide::isCrate(obj))
	{
		const auto it = std::lower_bound(m_crates.begin(), m_crates.end(), obj.getID());
		if (it == m_crates.end() || *it != obj.getID())
		{
			m_crates.insert(it, obj.getID());
		}
	}
}

void AIWorld::objectLeftWorld(Object &obj)
{
	// lane MODCOMPAT-MOD1: RW 0x68C18F unregisters it from the collision manager
	const auto crate = std::lower_bound(m_crates.begin(), m_crates.end(), obj.getID());
	if (crate != m_crates.end() && *crate == obj.getID())
	{
		m_crates.erase(crate);
	}
	if (!m_attached)
	{
		return;
	}
	ObjectPathfindAdapter *a = findAdapter(obj.getID());
	if (!a)
	{
		return;
	}
	if (m_mapReady)
	{
		// ZH Object::~Object: removeObjectFromPathfindMap (a structure's footprint, a unit's reservations)
		if (a->isKindOf(PK_STRUCTURE) || a->getFenceWidth() > 0.0f)
		{
			m_pathfinder->removeObjectFromPathfindMap(*a);
		}
		m_pathfinder->removeUnitFromPathfindMap(*a);
	}
	m_adapters[(size_t)obj.getID()].reset();
}

void AIWorld::addObjectToPathfindMap(Object &obj)
{
	if (m_mapReady)
	{
		if (m_pathfinder->uberLimits() != m_logic.uber())
		{
			m_pathfinder->setUberLimits(m_logic.uber());
		}
		m_pathfinder->addObjectToPathfindMap(adapterFor(obj));
	}
}

void AIWorld::removeObjectFromPathfindMap(Object &obj)
{
	if (m_mapReady)
	{
		m_pathfinder->removeObjectFromPathfindMap(adapterFor(obj));
	}
}

void AIWorld::removeObjectFromPathfindMapKeepGateFlag(Object &obj)
{
	if (m_mapReady)
	{
		m_pathfinder->removeObjectFromPathfindMapKeepGateFlag(adapterFor(obj));
	}
}

AIUpdateInterface *AIWorld::aiOf(PathfindObjectID id) const
{
	auto it = m_ais.find(id);
	return it == m_ais.end() ? nullptr : it->second;
}

AIUpdateInterface *AIWorld::aiOf(const Object &obj) const
{
	return aiOf((PathfindObjectID)obj.getID());
}

void AIWorld::registerAI(AIUpdateInterface &ai)
{
	const PathfindObjectID id = (PathfindObjectID)ai.getObject()->getID();
	m_ais[id] = &ai;
	if (!m_aiOrderDirty)
	{
		if (m_aiOrder.empty() || id > m_aiOrder.back().first)
		{
			m_aiOrder.emplace_back(id, &ai);
		}
		else
		{
			m_aiOrderDirty = true;
		}
	}
}

void AIWorld::unregisterAI(AIUpdateInterface &ai)
{
	auto it = m_ais.find((PathfindObjectID)ai.getObject()->getID());
	if (it != m_ais.end() && it->second == &ai)
	{
		m_ais.erase(it);
		if (!m_aiOrderDirty)
		{
			const PathfindObjectID id = (PathfindObjectID)ai.getObject()->getID();
			auto at = std::lower_bound(m_aiOrder.begin(), m_aiOrder.end(), id, [](const std::pair<PathfindObjectID, AIUpdateInterface *> &e, PathfindObjectID v) { return e.first < v; });
			if (at != m_aiOrder.end() && at->first == id && at->second == &ai)
			{
				at->second = nullptr;
				++m_aiOrderHoles;
			}
			else
			{
				m_aiOrderDirty = true;
			}
		}
	}
}

void AIWorld::crc(StateHasher &h)
{
	h.addBool(m_mapReady);
	m_pathfinder->crc(h); // grid, occupancy, reservations, zones, queues
	h.addU32((std::uint32_t)m_ais.size());
	if (m_nextFormationId != 1)
	{
		h.addI32(m_nextFormationId); // lane BACKLOG-8: only once a formation was made (a game without one keeps its hash)
	}
}

// ---- per frame -------------------------------------------------------------------------------------------------------------------
void AIWorld::processPathfindQueue()
{
	if (m_mapReady)
	{
		if (m_pathfinder->uberLimits() != m_logic.uber())
		{
			m_pathfinder->setUberLimits(m_logic.uber()); // lane PATHPERF-4: a profile set after the map
		}
		const size_t queued = m_pathfinder->queuedRequests() + m_pathfinder->queuedBlockedRepaths();
		m_moveWorld->processQueues();
		// diagnostics only (not logic state, not hashed): the cells one tick allocated and the deepest queue a tick found
		const int cells = m_pathfinder->cumulativeCellsAllocated();
		m_peakTickCells = cells > m_peakTickCells ? cells : m_peakTickCells;
		m_peakQueued = queued > m_peakQueued ? queued : m_peakQueued;
	}
}

// the overlap pass: every pair of AI units that overlap meets in onCollide, both ways, in id order. The units go into a grid of 10-unit cells, in id order; a
// pair is found once through the cell of the lower id's neighbourhood.
void AIWorld::processCollisions()
{
	m_collisionPairs = 0;
	m_collisionPairsSkipped = 0;
	if (!m_mapReady || m_ais.size() < 2)
	{
		return;
	}
	// lane PERF-1: the same pass on arrays kept between frames (no allocation per frame or per bucket); the buckets are a counting sort of the units
	// (each bucket lists its units in index order, as the per-bucket vectors that were filled in index order did), so every unit meets the same
	// candidates in the same sorted order and the pairs are handled exactly as before
	std::vector<CollisionUnit> &units = m_collisionUnits;
	units.clear();
	const bool uberFacts = m_logic.uber();
	// performance (every profile, the same units in the same order): the AIs in id order are kept in a vector (m_aiOrder: appended, holed, compacted or
	// rebuilt as registerAI / unregisterAI say); the job pool reads each one's tests, final template, geometry and position (each job writes only its own entries). The adapter's movement info is a
	// lazily filled cache shared by template, so a unit whose geometry is not cached yet is resolved below, on this thread, as before
	constexpr size_t kUnitsPerJob = 64, kScansPerJob = 256;
	JobSystem &jobs = JobSystem::logic();
	if (m_aiOrderDirty)
	{
		m_aiOrder.assign(m_ais.begin(), m_ais.end());
		m_aiOrderDirty = false;
		m_aiOrderHoles = 0;
	}
	else if (m_aiOrderHoles > m_aiOrder.size() / 8)
	{
		m_aiOrder.erase(std::remove_if(m_aiOrder.begin(), m_aiOrder.end(), [](const std::pair<PathfindObjectID, AIUpdateInterface *> &e) { return e.second == nullptr; }), m_aiOrder.end());
		m_aiOrderHoles = 0;
	}
	m_collisionScan.resize(m_aiOrder.size());
	jobs.parallelFor(m_aiOrder.size(), kScansPerJob, [this](size_t, size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i)
		{
			AIUpdateInterface *ai = m_aiOrder[i].second;
			CollisionScan &c = m_collisionScan[i];
			if (!ai)
			{
				c.keep = false; // removed since the last compaction
				continue;
			}
			const Object *o = ai->getObject();
			// lane GARRISON-1: a contain's rider out of the world (RW 0x68C18F) is not in the partition (ZH PartitionManager::processCollisions); lane
			// MODCOMPAT-MOD1: nor an object whose collision manager record was removed (RW 0xB6C480, CritterEmitterUpdate RW 0x8CD1F6)
			c.keep = !(o->isDestroyed() || ai->isImmobile() || !o->isInWorld() || o->isOutOfCollisionManager());
			if (!c.keep)
			{
				continue;
			}
			c.finalTemplate = static_cast<const ThingTemplate *>(o->getTemplate())->getFinalOverride();
			c.geometry = ai->adapter().cachedGeometry();
			const Coord3D &p = *o->getPosition();
			c.x = p.x;
			c.y = p.y;
			c.r = c.geometry ? c.geometry->boundingCircleRadius() : 0.0f;
		}
	});
	const ThingTemplate *crushWarm = nullptr;
	for (size_t i = 0; i < m_aiOrder.size(); ++i)
	{
		const CollisionScan &c = m_collisionScan[i];
		if (!c.keep)
		{
			continue;
		}
		AIUpdateInterface *ai = m_aiOrder[i].second;
		CollisionUnit u{ m_aiOrder[i].first, ai, c.x, c.y, c.r, 0, c.geometry };
		if (!u.geometry)
		{
			u.geometry = &ai->adapter().getGeometry();
			u.r = u.geometry->boundingCircleRadius();
		}
		units.push_back(u);
		if (uberFacts && c.finalTemplate != crushWarm)
		{
			// lane UBER-3W: the crush info of every unit's template is in GameLogic's cache before the facts are taken on the job pool (below); a horde's
			// soldiers have consecutive ids and one template, so this is one lookup per horde
			m_logic.crushInfo(c.finalTemplate);
			crushWarm = c.finalTemplate;
		}
	}
	if (units.size() < 2)
	{
		return;
	}
	// uniform grid over the units' own extent, 40-unit buckets (a bucket spans several footprints); buckets are visited in index order
	float minX = units[0].x, minY = units[0].y, maxX = units[0].x, maxY = units[0].y;
	for (const CollisionUnit &u : units)
	{
		minX = std::min(minX, u.x);
		maxX = std::max(maxX, u.x);
		minY = std::min(minY, u.y);
		maxY = std::max(maxY, u.y);
	}
	const float cell = 40.0f;
	const int w = SimMath::truncToInt32(SimMath::divf32(SimMath::subf32(maxX, minX), cell)) + 1, h = SimMath::truncToInt32(SimMath::divf32(SimMath::subf32(maxY, minY), cell)) + 1;
	const size_t bucketCount = (size_t)w * (size_t)h;
	std::vector<int> &start = m_collisionBucketStart, &fill = m_collisionBucketFill, &items = m_collisionBucketUnits;
	start.assign(bucketCount + 1, 0);
	for (CollisionUnit &u : units)
	{
		const int cx = SimMath::truncToInt32(SimMath::divf32(SimMath::subf32(u.x, minX), cell)), cy = SimMath::truncToInt32(SimMath::divf32(SimMath::subf32(u.y, minY), cell));
		u.bucket = cy * w + cx;
		++start[(size_t)u.bucket + 1];
	}
	for (size_t b = 0; b < bucketCount; ++b)
	{
		start[b + 1] += start[b];
	}
	fill.assign(start.begin(), start.end() - 1);
	items.resize(units.size());
	for (size_t i = 0; i < units.size(); ++i)
	{
		items[(size_t)fill[(size_t)units[i].bucket]++] = (int)i;
	}
	float maxRadius = 0.0f;
	for (const CollisionUnit &u : units)
	{
		maxRadius = u.r > maxRadius ? u.r : maxRadius;
	}
	// lane PERF-2: the pair search is a pure function of the snapshot above (positions, radii, buckets): the logic job pool searches fixed runs of
	// kUnitsPerJob units, each run listing its overlapping pairs in the serial order (by the lower index, then the partner's index); the pairs then
	// meet in onCollide on this thread, run after run, exactly in the order of the single-threaded pass (whatever the thread count)
	const size_t chunkCount = JobSystem::chunkCount(units.size(), kUnitsPerJob);
	if (m_collisionChunks.size() < chunkCount)
	{
		m_collisionChunks.resize(chunkCount);
	}
	jobs.parallelFor(units.size(), kUnitsPerJob, [&](size_t chunk, size_t first, size_t last) {
		std::vector<int> &candidates = m_collisionChunks[chunk].candidates;
		std::vector<std::pair<int, int>> &pairs = m_collisionChunks[chunk].pairs;
		pairs.clear();
		for (size_t i = first; i < last; ++i)
		{
			const CollisionUnit &a = units[i];
			// a partner overlaps when its centre is within a.r + b.r <= a.r + maxRadius on each axis (the float overlap test below cannot pass with |dx| or |dy|
			// at or beyond a.r + b.r). lane UBER-3W: the buckets that box reaches (one unit wider against rounding), not a whole bucket ring each way around a's
			// bucket: a soldier's box touches 1 to 4 buckets instead of 9; the overlapping set is the same, so the pairs and their order are too
			const float reachR = SimMath::addf32(SimMath::addf32(a.r, maxRadius), 1.0f);
			const auto bucketOf = [&](float v, float lo, int count) {
				const int c = SimMath::truncToInt32(SimMath::divf32(SimMath::subf32(v, lo), cell)); // truncation: a negative offset above -cell gives 0, clamped anyway
				return c < 0 ? 0 : (c > count - 1 ? count - 1 : c);
			};
			const int x0 = bucketOf(SimMath::subf32(a.x, reachR), minX, w), x1 = bucketOf(SimMath::addf32(a.x, reachR), minX, w);
			const int y0 = bucketOf(SimMath::subf32(a.y, reachR), minY, h), y1 = bucketOf(SimMath::addf32(a.y, reachR), minY, h);
			candidates.clear();
			for (int ny = y0; ny <= y1; ++ny)
			{
				for (int nx = x0; nx <= x1; ++nx)
				{
					const size_t b = (size_t)ny * (size_t)w + (size_t)nx;
					// a bucket lists its units in index order: the partners above i are its tail (lane UBER-3W: walked from the end, the candidates are sorted below)
					for (int k = start[b + 1] - 1; k >= start[b]; --k)
					{
						const int j = items[(size_t)k];
						if ((size_t)j <= i) // the pair is handled from the lower index
						{
							break;
						}
						// lane UBER-2C: the overlap test before the sort (it judges each partner on its own, so the overlapping set and its id order are
						// the same): a melee's neighbour buckets hold dozens of units a unit does not touch, and sorting them all was 9% of a 30,000-troop
						// clash's logic frame
						const CollisionUnit &b = units[(size_t)j];
						const float dx = SimMath::subf32(a.x, b.x), dy = SimMath::subf32(a.y, b.y), rr = SimMath::addf32(a.r, b.r);
						if (SimMath::addf32(SimMath::mulf32(dx, dx), SimMath::mulf32(dy, dy)) >= SimMath::mulf32(rr, rr))
						{
							continue;
						}
						candidates.push_back(j);
					}
				}
			}
			std::sort(candidates.begin(), candidates.end()); // the pairs of one unit meet in id order, whatever the bucket layout
			for (int j : candidates)
			{
				pairs.emplace_back((int)i, j);
			}
		}
	});
	// lane UBER-2B (Uber only): the facts every pair's handlers test first, once per unit and pass. A pair whose handlers would all return at those tests is
	// counted and skipped: AIMover::onCollide returns for a contained unit or a contained other (both ways), the collide modules as ObjectCollide::pairIsInert
	// says. lane UBER-3W: the facts of every unit with a pair are taken before the first pair meets, on the logic job pool (each job writes only its own
	// units' facts; the physics module is kept by Object since buildModules; the one shared lazy cache, GameLogic::crushInfo, was filled above on this thread). They
	// were taken on this thread at the unit's first pair, 5% of a one-thread 30,000-troop clash frame. Uber rule change (snapshot semantics): a unit's facts
	// are those from before the pass's first pair (UBER-2B: before its own first pair), so a pair after a crush or a stun in the same pass reads them from before it
	const bool filter = m_logic.uber();
	if (filter)
	{
		m_collisionFacts.resize(units.size());
		m_collisionFactState.assign(units.size(), 0);
		for (size_t chunk = 0; chunk < chunkCount; ++chunk)
		{
			for (const std::pair<int, int> &pair : m_collisionChunks[chunk].pairs)
			{
				m_collisionFactState[(size_t)pair.first] = 3; // 3: wanted
				m_collisionFactState[(size_t)pair.second] = 3;
			}
		}
		jobs.parallelFor(units.size(), kUnitsPerJob, [this, &units](size_t, size_t begin, size_t end) {
			for (size_t i = begin; i < end; ++i)
			{
				if (m_collisionFactState[i] == 3)
				{
					AIUpdateInterface *ai = units[i].ai;
					m_collisionFacts[i] = ObjectCollide::pairFacts(*ai->getObject());
					m_collisionFactState[i] = ai->isContained() ? 2 : 1; // 2: AIUpdateInterface::isContained
				}
			}
		});
	}
	// performance (the same decisions): the facts are the pass start's, so the pairs the Uber filter skips are found on the job pool; the serial loop below
	// meets the others in their order (all of them without the filter). The allied-pair test (it only reads, for a diagnostic stop) is taken there too,
	// with the teams of the pass start
	jobs.parallelFor(chunkCount, 1, [this, &units, filter](size_t, size_t begin, size_t end) {
		for (size_t chunk = begin; chunk < end; ++chunk)
		{
			CollisionChunk &c = m_collisionChunks[chunk];
			c.live.clear();
			c.allied = false;
			for (const std::pair<int, int> &pair : c.pairs)
			{
				const CollisionUnit &a = units[(size_t)pair.first], &b = units[(size_t)pair.second];
				c.allied = c.allied || a.ai->adapter().getRelationship(b.ai->adapter()) != PATHFIND_ENEMIES;
				if (filter)
				{
					const bool aContained = m_collisionFactState[(size_t)pair.first] == 2, bContained = m_collisionFactState[(size_t)pair.second] == 2;
					const ObjectCollide::PairFacts &fa = m_collisionFacts[(size_t)pair.first], &fb = m_collisionFacts[(size_t)pair.second];
					const bool moverInert = (aContained || fb.container != nullptr) && (bContained || fa.container != nullptr);
					if (moverInert && ObjectCollide::pairIsInert(fa, fb))
					{
						continue;
					}
					// lane UBER-MT: both handlers let units pass that are not enemies (RW 0x66E233; SquishCollide unless the one crushes its allies)
					const Object &oa = *a.ai->getObject(), &ob = *b.ai->getObject();
					const bool aHatesB = oa.getRelationship(ob) == ENEMIES, bHatesA = ob.getRelationship(oa) == ENEMIES;
					if ((moverInert || !(aHatesB || bHatesA)) && ObjectCollide::pairIsInert(fa, fb, aHatesB, bHatesA))
					{
						continue;
					}
				}
				if (filter)
				{
					c.live.push_back(pair);
				}
			}
		}
	});
	bool alliedPair = false;
	for (size_t chunk = 0; chunk < chunkCount; ++chunk)
	{
		const CollisionChunk &c = m_collisionChunks[chunk];
		m_collisionPairs += c.pairs.size();
		const std::vector<std::pair<int, int>> &live = filter ? c.live : c.pairs;
		m_collisionPairsSkipped += c.pairs.size() - live.size();
		alliedPair = alliedPair || c.allied;
		for (const std::pair<int, int> &pair : live)
		{
			const CollisionUnit &a = units[(size_t)pair.first], &b = units[(size_t)pair.second];
			a.ai->onCollide(b.ai->adapter());
			b.ai->onCollide(a.ai->adapter());
			// lane HORDE-2: the collide modules of both objects (ZH Object::onCollide: SquishCollide, HordeMemberCollide, ...), the lower id first (inference, S-581)
			ObjectCollide::onCollide(*a.ai->getObject(), *b.ai->getObject());
			ObjectCollide::onCollide(*b.ai->getObject(), *a.ai->getObject());
		}
	}
	// lane PHYS-1: the stops are noted once a frame at most (no string per pair)
	if (m_collisionPairs > 0)
	{
		m_logic.noteStop(kStopCollisionManager);
	}
	if (alliedPair)
	{
		m_logic.noteStop(kStopAlliedStack);
	}
}

// lane MODCOMPAT-MOD1 (S-260 / S-780): the crates' contacts (see the header). The candidates are the projectile pass's (CombatState::processProjectileContacts):
// the partition's objects within the crate's bounding sphere, then each pair's narrow test from its lower ObjectID's side with each object's own
// GeometryInfo (RW 0xB6D060 -> 0x68C7B2 -> RW 0xAD2CE0)
void AIWorld::processCrateContacts()
{
	if (!m_mapReady)
	{
		return;
	}
	if (!m_cratesValid)
	{
		m_crates.clear();
		for (Object *o = m_logic.getFirstObject(); o; o = o->getNextObject())
		{
			if (!o->isDestroyed() && o->isInWorld() && CrateCollide::isCrate(*o))
			{
				m_crates.push_back(o->getID());
			}
		}
		std::sort(m_crates.begin(), m_crates.end());
		m_cratesValid = true;
	}
	if (m_crates.empty())
	{
		return;
	}
	static const int kNoCollide = CombatNames::kindOf("NO_COLLIDE"), kHorde = CombatNames::kindOf("HORDE");
	static const unsigned kNoCollisions = (unsigned)CombatNames::statuses().noCollisions;
	const auto registered = [&](const Object &o) {
		// RW 0x68E31F: no collision manager record for NO_COLLIDE (template + 0x108 bit 30) or INERT, a HORDE (+ 0x115 bit 5) only with AIData
		// HordesWaitForHordes (retail Yes: this pass leaves the hordes out and does not test INERT, S-780); RW 0xB6C480 removed records
		return o.isInWorld() && !o.isDestroyed() && !o.isKindOf((unsigned)kNoCollide) && !o.isKindOf((unsigned)kHorde) && !o.testStatus(kNoCollisions) &&
			!o.isOutOfCollisionManager();
	};
	m_crateScratch.assign(m_crates.begin(), m_crates.end()); // a contact destroys crates and can make objects: walk a copy
	for (PathfindObjectID id : m_crateScratch)
	{
		Object *crate = m_logic.findObjectByID(id);
		if (!crate || crate->isDestroyed())
		{
			const auto it = std::lower_bound(m_crates.begin(), m_crates.end(), id);
			if (it != m_crates.end() && *it == id)
			{
				m_crates.erase(it);
			}
			continue;
		}
		if (!registered(*crate) || crate->geometryShapes().empty())
		{
			continue;
		}
		PartitionFilterFn candidate([&](Object &o) { return &o != crate && o.getAIUpdateInterface() && registered(o); });
		const PartitionHits hits =
			m_logic.partition().iterateObjectsInRange(*crate->getPosition(), CombatQueries::boundingSphereRadius(*crate), FROM_BOUNDINGSPHERE_3D, { &candidate }, ITER_FASTEST);
		m_crateHits.clear();
		for (const PartitionHit &h : hits)
		{
			m_crateHits.push_back(h.object->getID());
		}
		std::sort(m_crateHits.begin(), m_crateHits.end());
		for (PathfindObjectID otherId : m_crateHits)
		{
			if (crate->isDestroyed())
			{
				break; // collected by an earlier contact
			}
			Object *o = m_logic.findObjectByID(otherId);
			if (!o || o->isDestroyed())
			{
				continue;
			}
			const bool crateFirst = crate->getID() < o->getID();
			Object &first = crateFirst ? *crate : *o;
			Object &second = crateFirst ? *o : *crate;
			if (!NotifyCrushModules::geometriesOverlap(first.geometryShapes(), *first.getPosition(), first.getOrientation(), second.geometryShapes(), *second.getPosition(),
			                                           second.getOrientation()))
			{
				continue;
			}
			++m_crateContacts;
			ObjectCollide::onCollide(first, second);
			ObjectCollide::onCollide(second, first);
		}
	}
}

// lane GATECOLLIDE-1 (S-1940 / S-581): see the header. The candidates and the narrow test are the crates' (processCrateContacts): the partition's objects within
// the gate's bounding sphere, then each pair's overlap of the two objects' active shapes (a gate's OpenLeft / OpenRight or Closed boxes) from its lower ObjectID's side
void AIWorld::processGateContacts()
{
	if (!m_mapReady)
	{
		return;
	}
	const std::vector<GateOpenAndCloseBehavior *> &gates = m_logic.skirmishAI().gates();
	if (gates.empty())
	{
		return;
	}
	m_gateScratch.clear();
	for (GateOpenAndCloseBehavior *g : gates)
	{
		if (g && g->getObject())
		{
			m_gateScratch.push_back(g->getObject()->getID());
		}
	}
	std::sort(m_gateScratch.begin(), m_gateScratch.end());
	m_gateScratch.erase(std::unique(m_gateScratch.begin(), m_gateScratch.end()), m_gateScratch.end()); // an object with two gate modules: one pass
	static const int kNoCollide = CombatNames::kindOf("NO_COLLIDE"), kHorde = CombatNames::kindOf("HORDE");
	static const int kImmobile = CombatNames::kindOf("IMMOBILE"), kInert = CombatNames::kindOf("INERT");
	static const unsigned kNoCollisions = (unsigned)CombatNames::statuses().noCollisions;
	const bool hordesRegistered = m_logic.settings().hordesWaitForHordes;
	const auto registered = [&](const Object &o) {
		// RW 0x68E31F (BFME2 0x68DCC4): no collision manager record for INERT (RW 0x68E32A) or NO_COLLIDE, nor for HORDE unless AIData HordesWaitForHordes
		// (AIData + 0xB9, RW 0x68E3C7 .. 0x68E3FD; retail aidata.ini: Yes); RW 0xB6C480 removed records. INFERENCE: a global byte that also blocks the
		// registration (BFME2 0x68DCC4's g_00DFE7A8, role unknown) is 0 in a game
		return o.isInWorld() && !o.isDestroyed() && !o.isKindOf((unsigned)kInert) && !o.isKindOf((unsigned)kNoCollide) &&
			(hordesRegistered || !o.isKindOf((unsigned)kHorde)) && !o.testStatus(kNoCollisions) && !o.isOutOfCollisionManager();
	};
	for (PathfindObjectID id : m_gateScratch)
	{
		Object *gate = m_logic.findObjectByID(id);
		if (!gate || !registered(*gate) || gate->geometryShapes().empty())
		{
			continue;
		}
		// the pass assumes the gate's collision group 1 (IMMOBILE, RW 0x68EEA5); a mod's gate without IMMOBILE (retail: its own group, paired with every
		// object) meets no contact here and notes the collision manager's stop
		if (!gate->isKindOf((unsigned)kImmobile))
		{
			m_logic.noteStop(kStopCollisionManager);
			continue;
		}
		// RW 0xB6D730: a pair whose collision groups are equal and non-zero is skipped; a gate's group is 1 (IMMOBILE, RW 0x68EEA5), so an IMMOBILE object
		// meets no gate. INFERENCE: only objects with an AI (as the crates' pass): the projectiles have their own pass (CombatState::processProjectileContacts)
		PartitionFilterFn candidate([&](Object &o) { return &o != gate && o.getAIUpdateInterface() && !o.isKindOf((unsigned)kImmobile) && registered(o); });
		const PartitionHits hits =
			m_logic.partition().iterateObjectsInRange(*gate->getPosition(), CombatQueries::boundingSphereRadius(*gate), FROM_BOUNDINGSPHERE_3D, { &candidate }, ITER_FASTEST);
		m_gateHits.clear();
		for (const PartitionHit &h : hits)
		{
			m_gateHits.push_back(h.object->getID());
		}
		std::sort(m_gateHits.begin(), m_gateHits.end());
		for (PathfindObjectID otherId : m_gateHits)
		{
			if (gate->isDestroyed())
			{
				break;
			}
			Object *o = m_logic.findObjectByID(otherId);
			if (!o || o->isDestroyed())
			{
				continue;
			}
			const bool gateFirst = gate->getID() < o->getID();
			Object &first = gateFirst ? *gate : *o;
			Object &second = gateFirst ? *o : *gate;
			if (!NotifyCrushModules::geometriesOverlap(first.geometryShapes(), *first.getPosition(), first.getOrientation(), second.geometryShapes(), *second.getPosition(),
			                                           second.getOrientation()))
			{
				continue;
			}
			++m_gateContacts;
			ObjectCollide::onCollide(first, second);
			if (registered(first) && registered(second)) // RW 0xB6D141 .. 0xB6D156: both records still there for the second call (a stand-in)
			{
				ObjectCollide::onCollide(second, first);
			}
		}
	}
}

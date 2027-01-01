// OpenBFME. GPL-3.0.
// See GameLogic/Module/FireWeaponCollide.h for the target facts, the donors and what is inference.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/FireWeaponCollide.h"

#include "Common/AsciiString.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/Xfer.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SnapshotXfer.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/WeaponState.h"

#include <cstddef>
#include <stdexcept>

namespace
{
typedef FireWeaponCollideModuleData Data;

// stop S-7591: the inferences of FireWeaponCollide.h's WHAT IS INFERENCE, noted when the module fires
const char kStop[] =
	"[S-7591] FireWeaponCollide (RW 0x8BF96B) fires at a contact of the collision manager (RW 0xB6D060; Enhanced mode: of the port's own passes, "
	"AIWorld::processCollisions); a missing CollideWeapon is a reported error (retail reads the null template, computeBonus RW 0x6CA7E8); an object without a WeaponSet fires "
	"through an own weapon host (S-924)";

// RW 0x73AE79: a weapon template name; "None" (stricmp) stores none (the template is looked up by the module's constructor)
void parseWeaponName(INI *ini, void *, void *store, const void *)
{
	const std::string name = ini->getNextToken();
	*static_cast<std::string *>(store) = AsciiStringUtil::compareNoCase(name, "None") == 0 ? std::string() : name;
}

// RW 0xC70E48
const FieldParse kFields[] = {
	{ "CollideWeapon", parseWeaponName, nullptr, (int)offsetof(Data, m_collideWeapon) },               // + 0x08, RW 0x73AE79
	{ "FireOnce", INI::parseBool, nullptr, (int)offsetof(Data, m_fireOnce) },                           // + 0x2C, RW 0x42E558
	{ "RequiredStatus", ParseObjectStatusMask, nullptr, (int)offsetof(Data, m_requiredStatus) },        // + 0x0C, RW 0x7B1E5C
	{ "ForbiddenStatus", ParseObjectStatusMask, nullptr, (int)offsetof(Data, m_forbiddenStatus) },      // + 0x1C, RW 0x7B1E5C
	{ nullptr, nullptr, nullptr, 0 },
};

// RW 0x75CDC4: true when the two 128-bit masks share a bit
bool testForAny(const ObjectStatusMaskType &mask, const ObjectStatusMaskType &bits)
{
	for (size_t i = 0; i < mask.size(); ++i)
	{
		if ((mask[i] & bits[i]) != 0)
		{
			return true;
		}
	}
	return false;
}
} // namespace

// RW 0x8BFA61
void FireWeaponCollideModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kFields);
}

void FireWeaponCollide::registerClass(ModuleFactory &modules)
{
	static const char kName[] = "FireWeaponCollide";
	modules.bindTypedData<Data>(kName, MODULETYPE_BEHAVIOR); // createData RW 0x6547E0
	modules.bindModuleProc(kName, MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		const Data *typed = dynamic_cast<const Data *>(data);
		if (!typed)
		{
			throw std::logic_error(std::string(kName) + ": the module data is not typed (FireWeaponCollideModuleData)");
		}
		return std::make_unique<FireWeaponCollide>(thing, typed); // create RW 0x650D4C
	});
}

// RW 0x8BF8E3
FireWeaponCollide::FireWeaponCollide(Thing *thing, const Data *data)
	: BehaviorModule(thing, data)
	, m_data(data)
{
	makeWeapon();
	m_everFired = false; // RW 0x8BF93D
}

FireWeaponCollide::~FireWeaponCollide() = default; // RW 0x8BF7F0: the weapon is deleted

// RW 0x8BF91E .. 0x8BF937: allocateNewWeapon(data + 8, slot 0) (RW 0x68B150, a null template too), the weapon's owner = the object's id
void FireWeaponCollide::makeWeapon()
{
	Object *obj = getObject();
	const WeaponTemplate *tmpl = (!m_data->m_collideWeapon.empty() && TheWeaponStore) ? TheWeaponStore->findWeaponTemplate(m_data->m_collideWeapon) : nullptr;
	m_collideWeapon = std::make_unique<Weapon>(tmpl, PRIMARY_WEAPON, obj->logic().getFrame());
	m_collideWeapon->setOwnerID(obj->getID());
}

ObjectWeapons &FireWeaponCollide::weaponHost()
{
	if (ObjectWeapons *own = getObject()->getWeapons())
	{
		return *own;
	}
	if (!m_ownHost)
	{
		m_ownHost = std::make_unique<ObjectWeapons>(*getObject()); // S-924 (inference, as FireWeaponUpdate)
	}
	return *m_ownHost;
}

// RW 0x8BFA03
bool FireWeaponCollide::shouldFireWeapon() const
{
	ObjectStatusMaskType status = getObject()->getStatusBits(); // + 0x94, copied (RW 0x6CFD47)
	if (testForAny(m_data->m_forbiddenStatus, status))          // RW 0x8BFA28
	{
		return false;
	}
	for (std::uint32_t &w : status) // RW 0x8BFA33: not, four dwords
	{
		w = ~w;
	}
	if (testForAny(m_data->m_requiredStatus, status)) // RW 0x8BFA44: a required bit the object lacks
	{
		return false;
	}
	if (m_everFired && m_data->m_fireOnce) // RW 0x8BFA4D / 0x8BFA52
	{
		return false;
	}
	return true;
}

// RW 0x8BF96B
void FireWeaponCollide::onCollide(Object *other, const Coord3D *, const Coord3D *)
{
	if (!other)
	{
		return;
	}
	if (!shouldFireWeapon()) // vslot 0x30
	{
		return;
	}
	Object *obj = getObject();
	if (!m_collideWeapon->getTemplate())
	{
		// RW 0x8BF98B -> loadAmmoNow 0x6CEE0F -> computeBonus 0x6CA7AC reads the null template's + 0xE0 (RW 0x6CA7E8): retail crashes here
		++m_missingTemplate;
		obj->logic().reportError("FireWeaponCollide of " + obj->getTemplate()->getName() + ": CollideWeapon " +
			(m_data->m_collideWeapon.empty() ? std::string("names no weapon (unset or None)") : "'" + m_data->m_collideWeapon + "' is not a weapon") +
			"; retail's loadAmmoNow reads the null template (computeBonus RW 0x6CA7E8) at this contact (S-7591)");
		return;
	}
	obj->logic().noteStop(kStop);
	ObjectWeapons &host = weaponHost();
	host.loadExtraWeapon(*m_collideWeapon);           // RW 0x8BF98B: Weapon::loadAmmoNow(object) RW 0x6CEE0F
	host.fireExtraWeapon(*m_collideWeapon, *other);   // RW 0x8BF99A: Weapon::fireWeapon(object, other's id, other, 0) RW 0x6CF328
	++m_shots;
	// RW writes no ever-fired here (see the header: + 0x18 is only cleared by the constructor and loaded by xfer)
}

void FireWeaponCollide::crc(StateHasher &hasher) const
{
	m_collideWeapon->crc(hasher);
	hasher.addBool(m_everFired);
	hasher.addBool(m_ownHost != nullptr);
	if (m_ownHost)
	{
		m_ownHost->crc(hasher);
	}
	hasher.addU64(m_shots);
	hasher.addU64(m_missingTemplate);
}

// RW 0x8BF9A5's fields (OpenBFME native snapshot, S-4190). Version 2: BehaviorModule's xfer (RW 0x9933FE), the present flag (RW 0x8BF9C7: the weapon is
// never null, the constructor makes one for a null template too), the weapon's snapshot (RW 0x8BF9EC), ever-fired (RW 0x8BF9F7), then the OpenBFME
// counters and the own weapon host (S-924). Version 1 is the pre-port UnportedBehaviorModule shell (BehaviorModule::xfer only): it loads the base and
// resets the module to its constructor's state (a fresh weapon, ever-fired false, no shots).
void FireWeaponCollide::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	xferBehaviorModule(x);
	if (v.current < 2)
	{
		makeWeapon();
		m_everFired = false;
		m_ownHost.reset();
		m_shots = 0;
		m_missingTemplate = 0;
		return;
	}
	bool present = true;
	x.xferBool(&present);
	if (!present)
	{
		throw XferException(std::string("the snapshot's FireWeaponCollide of ") + getObject()->getTemplate()->getName() +
			" has no collide weapon (RW 0x8BF8E3 always makes one)");
	}
	m_collideWeapon->xfer(x);
	x.xferBool(&m_everFired);
	SnapshotXfer::u64(x, m_shots);
	SnapshotXfer::u64(x, m_missingTemplate);
	bool ownHost = !x.isLoading() && m_ownHost != nullptr;
	x.xferBool(&ownHost);
	if (x.isLoading() && ownHost != (m_ownHost != nullptr))
	{
		m_ownHost.reset();
		if (ownHost)
		{
			m_ownHost = std::make_unique<ObjectWeapons>(*getObject());
		}
	}
	if (m_ownHost)
	{
		m_ownHost->xfer(x);
	}
}

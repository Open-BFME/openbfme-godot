// OpenBFME. GPL-3.0. Update: RW 0x0088B09A / BFME2 0x00887DEE. BFME2 data parse: 0x0088735E.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/BoneFXUpdate.h"

#include "Common/AsciiString.h"
#include "Common/INIException.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/Combat/CombatState.h"
#include "GameLogic/Combat/WeaponDelivery.h"
#include "GameLogic/Damage.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectCreationList.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
const INITypeFlagListSpec kDamageFlags{ TheDamageNames, 1 };
enum RowKind
{
	ROW_FX,
	ROW_OCL,
	ROW_PARTICLE
};

const void *rowCode(int kind, int state, int index)
{
	return (const void *)(std::uintptr_t)(kind * 32 + state * 8 + index);
}

bool isWord(const char *token, const char *word)
{
	return token && AsciiStringUtil::compareNoCase(token, word) == 0;
}

float nextLogicDelay(GameLogic &logic, const BoneFXEntry &entry)
{
	if (!(entry.maxDelayFrames > entry.minDelayFrames))
	{
		return entry.maxDelayFrames;
	}
	return logic.random().getValueReal(entry.minDelayFrames, entry.maxDelayFrames, "BoneFXUpdate.cpp", 0x153);
}

std::vector<FieldParse> buildTable()
{
	static std::vector<std::string> names;
	names.reserve(96);
	std::vector<FieldParse> fields;
	fields.reserve(100);
	fields.push_back({ "DamageFXTypes", INI::parseTypeFlagList, &kDamageFlags, (int)offsetof(BoneFXUpdateModuleData, damageFXTypes) });
	fields.push_back({ "DamageOCLTypes", INI::parseTypeFlagList, &kDamageFlags, (int)offsetof(BoneFXUpdateModuleData, damageOCLTypes) });
	fields.push_back({ "DamageParticleTypes", INI::parseTypeFlagList, &kDamageFlags, (int)offsetof(BoneFXUpdateModuleData, damageParticleTypes) });
	static const char *const states[] = { "Pristine", "Damaged", "ReallyDamaged", "Rubble" };
	static const char *const kinds[] = { "FXList", "OCL", "ParticleSystem" };
	for (int kind = 0; kind < 3; ++kind)
	{
		for (int state = 0; state < BODYDAMAGETYPE_COUNT; ++state)
		{
			for (int index = 0; index < 8; ++index)
			{
				names.push_back(std::string(states[state]) + kinds[kind] + std::to_string(index + 1));
				fields.push_back({ names.back().c_str(), BoneFXUpdateModuleData::parseEntry, rowCode(kind, state, index), 0 });
			}
		}
	}
	fields.push_back({ nullptr, nullptr, nullptr, 0 });
	return fields;
}
} // namespace

void BoneFXUpdateModuleData::parseEntry(INI *ini, void *instance, void *, const void *userData)
{
	auto *data = static_cast<BoneFXUpdateModuleData *>(instance);
	const unsigned code = (unsigned)(std::uintptr_t)userData;
	const int kind = (int)(code / 32);
	const int state = (int)(code / 8 % 4);
	const int index = (int)(code % 8);
	BoneFXEntry &entry = kind == ROW_FX ? data->fx[(size_t)state][(size_t)index] : kind == ROW_OCL ? data->ocl[(size_t)state][(size_t)index] : data->particles[(size_t)state][(size_t)index];
	if (!isWord(ini->getNextToken(ini->getSepsColon()), "bone"))
	{
		throw INIException(3, "'bone' expected");
	}
	entry.bone = ini->getNextToken();
	if (!isWord(ini->getNextToken(ini->getSepsColon()), "onlyonce"))
	{
		throw INIException(3, "'onlyonce' expected");
	}
	INI::parseBool(ini, instance, &entry.onlyOnce, nullptr);
	INI::parseDurationReal(ini, instance, &entry.minDelayFrames, nullptr);
	INI::parseDurationReal(ini, instance, &entry.maxDelayFrames, nullptr);
	const char *expected = kind == ROW_FX ? "fxlist" : kind == ROW_OCL ? "ocl" : "psys";
	if (!isWord(ini->getNextToken(ini->getSepsColon()), expected))
	{
		throw INIException(3, "unexpected BoneFXUpdate effect kind");
	}
	entry.name = ini->getNextToken();
	// RW 0x73A302 (FXList) / RW 0x73AECB (ParticleSystemTemplate): None stores NULL (matches TransitionDamageFX; client stores validate names under S-686).
	if ((kind == ROW_FX || kind == ROW_PARTICLE) && !FXEventLog::isFXName(entry.name))
	{
		entry.name.clear();
	}
	if (kind == ROW_OCL && (!TheObjectCreationListStore || !TheObjectCreationListStore->findObjectCreationList(entry.name)))
	{
		entry.name.clear();
	}
}

void BoneFXUpdateModuleData::buildFieldParse(MultiIniFieldParse &parse)
{
	static const std::vector<FieldParse> fields = buildTable();
	parse.add(fields.data());
}

BoneFXUpdate::BoneFXUpdate(Thing *thing, const BoneFXUpdateModuleData *data)
	: UpdateModule(thing, data), m_data(data)
{
	for (size_t state = 0; state < BODYDAMAGETYPE_COUNT; ++state)
	{
		m_nextFXFrames[state].fill(-1);
		m_nextOCLFrames[state].fill(-1);
		m_nextParticleFrames[state].fill(-1);
	}
}

void BoneFXUpdate::onObjectCreated()
{
	if (!getObject()->findModule("BoneFXDamage"))
	{
		throw INIException(3, "BoneFXUpdate requires BoneFXDamage");
	}
	for (const auto &stateEntries : m_data->particles)
	{
		for (const BoneFXEntry &entry : stateEntries)
		{
			if (!entry.name.empty() && entry.minDelayFrames != entry.maxDelayFrames)
			{
				getObject()->logic().noteStop("[S-7796] BoneFXUpdate: ranged-delay particle systems are not attached by the client");
				return;
			}
		}
	}
}

std::uint32_t BoneFXUpdate::particleSlot(int state, int index) const
{
	const auto &modules = getObject()->modules();
	std::uint32_t moduleIndex = 0;
	while (moduleIndex < modules.size() && modules[moduleIndex].get() != this)
	{
		++moduleIndex;
	}
	// Disjoint high-bit tag from TransitionDamageFX's 48*index + 0..47 slot namespace so an object carrying
	// both modules never collides on LiveFX's (ObjectID, slot) particle-system map.
	return 0x40000000u | (moduleIndex * (std::uint32_t)(BODYDAMAGETYPE_COUNT * 8) + (std::uint32_t)(state * 8 + index));
}

void BoneFXUpdate::initTimes()
{
	const std::int32_t now = (std::int32_t)getObject()->logic().getFrame();
	const size_t state = (size_t)m_state;
	for (size_t i = 0; i < 8; ++i)
	{
		const BoneFXEntry &fx = m_data->fx[state][i];
		const BoneFXEntry &ocl = m_data->ocl[state][i];
		const BoneFXEntry &particle = m_data->particles[state][i];
		m_nextFXFrames[state][i] = fx.name.empty() ? -1 : now + SimMath::truncToInt32(nextLogicDelay(getObject()->logic(), fx));
		m_nextOCLFrames[state][i] = ocl.name.empty() ? -1 : now + SimMath::truncToInt32(nextLogicDelay(getObject()->logic(), ocl));
		m_nextParticleFrames[state][i] = particle.name.empty() ? -1 : now + SimMath::truncToInt32(particle.minDelayFrames);
	}
}

void BoneFXUpdate::stopStateParticles(int state)
{
	Object *object = getObject();
	for (size_t i = 0; i < 8; ++i)
	{
		const BoneFXEntry &entry = m_data->particles[(size_t)state][i];
		if (!entry.name.empty())
		{
			FXEvent event = FXEventLog::objectEvent(FXEvent::DESTROY_PARTICLE_SYSTEM, "BoneFXUpdate", object->logic().getFrame(), entry.name, *object);
			event.slot = particleSlot(state, (int)i);
			object->logic().fxEvents().emit(event);
		}
	}
}

void BoneFXUpdate::changeBodyDamageState(BodyDamageType oldState, BodyDamageType newState)
{
	stopStateParticles((int)oldState);
	m_state = newState;
	initTimes();
}

UpdateSleepTime BoneFXUpdate::update()
{
	Object *object = getObject();
	const BodyModuleInterface *body = object->getBodyModule();
	const BodyDamageType current = body ? body->getDamageState() : BODY_PRISTINE;
	if (!m_active)
	{
		m_state = current;
		initTimes();
		m_active = true;
	}
	else if (current != m_state)
	{
		changeBodyDamageState(m_state, current);
	}
	const std::int32_t now = (std::int32_t)object->logic().getFrame();
	int damageType = 0;
	const bool haveDamageType = body && body->lastDamageRecordType(damageType);
	auto allowed = [haveDamageType, damageType](std::uint32_t mask) { return !haveDamageType || ((mask >> ((unsigned)(damageType - 1) & 31u)) & 1u) != 0; };
	const size_t state = (size_t)m_state;
	for (size_t i = 0; i < 8; ++i)
	{
		const BoneFXEntry &fx = m_data->fx[state][i];
		if (m_nextFXFrames[state][i] >= 0 && m_nextFXFrames[state][i] <= now)
		{
			if (!fx.name.empty() && allowed(m_data->damageFXTypes))
			{
				float bone[12]{};
				ProjectileLaunchOffsets *provider = object->logic().combat().launchOffsets();
				if (provider && provider->singleLogicalBone(*object, fx.bone, bone))
				{
					const Coord3D pos = ConvertBonePosToWorldPos(*object, Coord3D{ bone[3], bone[7], bone[11] });
					FXEvent event;
					event.kind = FXEvent::POSITION_FX;
					event.site = "BoneFXUpdate";
					event.frame = object->logic().getFrame();
					event.fxList = &fx.name;
					event.primary = object->getID();
					event.position = pos;
					event.conditions = object->getModelConditionBits();
					object->logic().fxEvents().emit(event);
				}
			}
			m_nextFXFrames[state][i] = fx.onlyOnce ? -1 : now + SimMath::truncToInt32(nextLogicDelay(object->logic(), fx));
		}
		const BoneFXEntry &ocl = m_data->ocl[state][i];
		if (m_nextOCLFrames[state][i] >= 0 && m_nextOCLFrames[state][i] <= now)
		{
			if (!ocl.name.empty() && allowed(m_data->damageOCLTypes))
			{
				// RW 0x0088A72C..0x0088A79D (BoneFXUpdate::doOCLAtBone): OCL creation always executes in simulation;
				// when no bone offset is available, local offset {0,0,0} maps to *object->getPosition() (like TransitionDamageFX).
				Coord3D pos = *object->getPosition();
				float bone[12]{};
				ProjectileLaunchOffsets *provider = object->logic().combat().launchOffsets();
				if (provider && provider->singleLogicalBone(*object, ocl.bone, bone))
				{
					pos = ConvertBonePosToWorldPos(*object, Coord3D{ bone[3], bone[7], bone[11] });
				}
				if (const ObjectCreationList *list = TheObjectCreationListStore ? TheObjectCreationListStore->findObjectCreationList(ocl.name) : nullptr)
				{
					list->create(object->logic(), object, pos);
				}
			}
			m_nextOCLFrames[state][i] = ocl.onlyOnce ? -1 : now + SimMath::truncToInt32(nextLogicDelay(object->logic(), ocl));
		}
		const BoneFXEntry &particle = m_data->particles[state][i];
		if (m_nextParticleFrames[state][i] >= 0 && m_nextParticleFrames[state][i] <= now)
		{
			if (!particle.name.empty() && allowed(m_data->damageParticleTypes) && particle.minDelayFrames == particle.maxDelayFrames)
			{
				float bone[12]{};
				ProjectileLaunchOffsets *provider = object->logic().combat().launchOffsets();
				if (provider && provider->singleLogicalBone(*object, particle.bone, bone))
				{
					FXEvent event = FXEventLog::objectEvent(FXEvent::ATTACH_PARTICLE_SYSTEM, "BoneFXUpdate", object->logic().getFrame(), particle.name, *object);
					event.position = Coord3D{ bone[3], bone[7], bone[11] };
					event.hasTransform = false;
					event.slot = particleSlot((int)state, (int)i);
					object->logic().fxEvents().emit(event);
				}
			}
			m_nextParticleFrames[state][i] = particle.onlyOnce ? -1 : now + SimMath::truncToInt32(particle.minDelayFrames);
		}
	}
	return UPDATE_SLEEP_NONE;
}

void BoneFXUpdate::crc(StateHasher &hasher) const
{
	UpdateModule::crc(hasher);
	hasher.addU32((std::uint32_t)m_state);
	for (size_t state = 0; state < BODYDAMAGETYPE_COUNT; ++state)
	{
		for (size_t i = 0; i < 8; ++i)
		{
			hasher.addI32(m_nextFXFrames[state][i]);
			hasher.addI32(m_nextOCLFrames[state][i]);
			hasher.addI32(m_nextParticleFrames[state][i]);
		}
	}
	hasher.addBool(m_active);
}

void BoneFXUpdate::xfer(Xfer &x)
{
	// Saves all three per-state effect timers, the current body state, the active flag, and UpdateModule scheduler state.
	SnapshotXfer::version(x, 1, 1);
	xferUpdateModule(x);
	for (size_t state = 0; state < BODYDAMAGETYPE_COUNT; ++state)
	{
		for (size_t i = 0; i < 8; ++i)
		{
			x.xferInt(&m_nextFXFrames[state][i]);
			x.xferInt(&m_nextOCLFrames[state][i]);
			x.xferInt(&m_nextParticleFrames[state][i]);
		}
	}
	SnapshotXfer::enumIn(x, m_state, BODY_PRISTINE, BODY_RUBBLE, "BoneFXUpdate body state");
	x.xferBool(&m_active);
}

void BoneFXUpdate::registerClass(ModuleFactory &factory)
{
	factory.bindTypedData<BoneFXUpdateModuleData>("BoneFXUpdate", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("BoneFXUpdate", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const BoneFXUpdateModuleData *>(data);
			if (!typed) throw std::logic_error("BoneFXUpdate: the module data is not typed");
			return std::make_unique<BoneFXUpdate>(thing, typed);
		});
}

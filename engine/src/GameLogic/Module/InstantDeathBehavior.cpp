// OpenBFME. GPL-3.0.
// See GameLogic/Module/InstantDeathBehavior.h for target facts (RotWK 2.01) and donor facts (BFME2 1.06 / Zero Hour).

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/InstantDeathBehavior.h"
#include "GameLogic/SnapshotXfer.h"

#include "Common/AsciiString.h"
#include "Common/RandomValue.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/ContainParseHooks.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectCreationList.h"
#include "GameLogic/Weapon.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
// RW 0x73AA94 (parseAudioEventRTS): "NoSound" (any case) clears; otherwise TheAudio must know the event, else INIException 3 "Invalid Sound '%s'"
// (RW 0xC2500C). Without an audio lookup installed the name cannot be resolved: an error, never a silent accept (PLAN rule 10).
std::string audioEventName(const std::string &name)
{
	if (AsciiStringUtil::compareNoCase(name, "NoSound") == 0)
	{
		return std::string();
	}
	const ContainParseHooks &hooks = TheContainParseHooks();
	if (!hooks.audioEventExists)
	{
		throw INIException(8, "audio event '%s' cannot be resolved: no TheAudio lookup is installed (acceptance stop S-083)", name.c_str());
	}
	if (!hooks.audioEventExists(name))
	{
		throw INIException(3, "Invalid Sound '%s'", name.c_str());
	}
	return name;
}

void parseStringListTokens(INI *ini, void *, void *store, const void *)
{
	auto *vec = static_cast<std::vector<std::string> *>(store);
	for (const char *tok = ini->getNextTokenOrNull(); tok; tok = ini->getNextTokenOrNull())
	{
		vec->emplace_back(tok);
	}
}

// RW 0x860324: every token through parseAudioEventRTS (RW 0x73AA94); "NoSound" pushes an empty entry, which still counts in the draw
void parseSoundList(INI *ini, void *, void *store, const void *)
{
	auto *vec = static_cast<std::vector<std::string> *>(store);
	for (const char *tok = ini->getNextTokenOrNull(); tok; tok = ini->getNextTokenOrNull())
	{
		vec->push_back(audioEventName(tok));
	}
}

// RW 0x8601EB / 0x86022E push NULL for a name the store does not know, and onDie skips a NULL pick (RW 0x860071 / 0x8600A4). "None" is the
// data's way to say so; any other unknown name is reported, never silent
void reportUnknown(GameLogic &logic, const Object &obj, const char *kind, const std::string &name)
{
	if (AsciiStringUtil::compareNoCase(name, "None") != 0)
	{
		logic.reportError("InstantDeathBehavior of " + obj.getTemplate()->getName() + ": the " + kind + " '" + name + "' is not defined: nothing is made");
	}
}

#define IDB_OFF(m) (int)offsetof(InstantDeathBehaviorModuleData, m)
const FieldParse kInstantDeathBehaviorParse[] = { // RW 0xC76BD8 + RW 0xC587A8
	{ "DeathTypes", ParseDeathTypeFlags, nullptr, IDB_OFF(m_dieMux.m_deathTypes) },
	{ "ExemptStatus", ParseObjectStatusMask, nullptr, IDB_OFF(m_dieMux.m_exemptStatus) },
	{ "RequiredStatus", ParseObjectStatusMask, nullptr, IDB_OFF(m_dieMux.m_requiredStatus) },
	{ "DamageAmountRequired", INI::parseReal, nullptr, IDB_OFF(m_dieMux.m_damageAmountRequired) },
	{ "MinKillerAngle", INI::parseAngleReal, nullptr, IDB_OFF(m_dieMux.m_minKillerAngle) },
	{ "MaxKillerAngle", INI::parseAngleReal, nullptr, IDB_OFF(m_dieMux.m_maxKillerAngle) },
	{ "FX", parseStringListTokens, nullptr, IDB_OFF(m_fx) },
	{ "OCL", parseStringListTokens, nullptr, IDB_OFF(m_ocls) },
	{ "Weapon", parseStringListTokens, nullptr, IDB_OFF(m_weapons) },
	{ "Sound", parseSoundList, nullptr, IDB_OFF(m_sounds) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef IDB_OFF
} // namespace

void InstantDeathBehaviorModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kInstantDeathBehaviorParse);
}

void InstantDeathBehavior::onDie(const DieModuleInterface::Event &event)
{
	// RW 0x85FFC9 (BFME2 0x85CF9B)
	Object *obj = getObject();
	if (!obj || !m_data->m_dieMux.isDieApplicable(*obj, event))
	{
		return;
	}
	if (AIUpdateInterface *ai = obj->getAIUpdateInterface())
	{
		if (ai->isAiInDeadState())
		{
			return;
		}
		ai->onDie(); // RW 0x66264E markAsDead
	}

	GameLogic &logic = obj->logic();
	static const char kFile[] = "InstantDeathBehavior.cpp";

	if (!m_data->m_fx.empty())
	{
		const int pick = logic.random().getValue(0, static_cast<int>(m_data->m_fx.size()) - 1, kFile, 135);
		FXEvent e = FXEventLog::objectEvent(FXEvent::OBJECT_FX, "InstantDeathBehavior", logic.getFrame(), m_data->m_fx[static_cast<size_t>(pick)], *obj);
		logic.fxEvents().emit(e);
	}

	if (!m_data->m_ocls.empty())
	{
		const int pick = logic.random().getValue(0, static_cast<int>(m_data->m_ocls.size()) - 1, kFile, 145);
		if (const ObjectCreationList *ocl = TheObjectCreationListStore ? TheObjectCreationListStore->findObjectCreationList(m_data->m_ocls[static_cast<size_t>(pick)]) : nullptr)
		{
			ocl->create(logic, obj, *obj->getPosition());
		}
		else
		{
			reportUnknown(logic, *obj, "ObjectCreationList", m_data->m_ocls[static_cast<size_t>(pick)]);
		}
	}

	if (!m_data->m_weapons.empty())
	{
		const int pick = logic.random().getValue(0, static_cast<int>(m_data->m_weapons.size()) - 1, kFile, 155);
		if (const WeaponTemplate *wt = TheWeaponStore ? TheWeaponStore->findWeaponTemplate(m_data->m_weapons[static_cast<size_t>(pick)]) : nullptr)
		{
			ObjectWeapons::createAndFireTempWeapon(wt, obj, *obj->getPosition());
		}
		else
		{
			reportUnknown(logic, *obj, "Weapon", m_data->m_weapons[static_cast<size_t>(pick)]);
		}
	}

	if (!m_data->m_sounds.empty())
	{
		const int pick = logic.random().getValue(0, static_cast<int>(m_data->m_sounds.size()) - 1, kFile, 169);
		const std::string &sound = m_data->m_sounds[static_cast<size_t>(pick)];
		if (!sound.empty()) // RW 0x8600F2: a cleared entry plays nothing
		{
			FXEvent e = FXEventLog::objectEvent(FXEvent::OBJECT_SOUND, "InstantDeathBehavior Sound", logic.getFrame(), sound, *obj);
			logic.fxEvents().emit(e);
		}
	}

	logic.destroyObject(obj);
}

void InstantDeathBehavior::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	xferBehaviorModule(x);
}

void InstantDeathBehavior::registerClass(ModuleFactory &factory)
{
	// RW 0x657ED2 / create RW 0x64AEC4 / createData RW 0x64AEFC
	factory.bindTypedData<InstantDeathBehaviorModuleData>("InstantDeathBehavior", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("InstantDeathBehavior", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const InstantDeathBehaviorModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("InstantDeathBehavior: the module data is not typed");
			}
			return std::make_unique<InstantDeathBehavior>(thing, typed);
		});
}

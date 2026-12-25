// OpenBFME. GPL-3.0.
// See GameLogic/Module/OilSpillUpdate.h for the target facts (RotWK 2.01, BFME2 1.06).

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/OilSpillUpdate.h"
#include "GameLogic/SnapshotXfer.h"

#include "Common/AsciiString.h"
#include "Common/INIException.h"
#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingFactory.h"
#include "GameClient/FXList.h"
#include "GameLogic/Construction.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
// RW 0x73A302 (parseFXList): "None" -> none; any other name must be an FXList
void parseFX(INI *ini, void *, void *store, const void *)
{
	const std::string name = ini->getNextToken();
	if (AsciiStringUtil::compareNoCase(name, "None") == 0)
	{
		static_cast<std::string *>(store)->clear();
		return;
	}
	if (!TheFXListStore)
	{
		throw INIException(3, "TheFXListStore==NULL");
	}
	TheFXListStore->parseFXListRef(name);
	*static_cast<std::string *>(store) = name;
}

#define OSU_OFF(m) (int)offsetof(OilSpillUpdateModuleData, m)
const FieldParse kOilSpillUpdateFields[] = { // RW 0xC62AD8
	{ "BreadcrumbName", INI::parseAsciiString, nullptr, OSU_OFF(m_breadcrumbName) },
	{ "IgnitionWeaponName", INI::parseAsciiString, nullptr, OSU_OFF(m_ignitionWeaponName) },
	{ "IgnitionWeaponSpacing", INI::parseReal, nullptr, OSU_OFF(m_ignitionWeaponSpacing) },
	{ "OilSpillFX", parseFX, nullptr, OSU_OFF(m_oilSpillFX) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef OSU_OFF
} // namespace

void OilSpillUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	FireWeaponUpdateModuleData::buildFieldParse(p); // RW 0xC62A40
	p.add(kOilSpillUpdateFields);
}

// RW 0x88F863: FireWeaponUpdate's constructor wakes the module next frame (RW 0x850C32(obj, 1)), as this one does again
OilSpillUpdate::OilSpillUpdate(Thing *thing, const OilSpillUpdateModuleData *data)
	: FireWeaponUpdate(thing, data)
	, m_oilData(data)
{
}

// RW 0x88F97A
UpdateSleepTime OilSpillUpdate::update()
{
	FireWeaponUpdate::update(); // RW 0x88F984: its sleep is dropped
	Object *obj = getObject();
	if (!m_oilData || !obj)
	{
		return UPDATE_SLEEP_FOREVER; // RW 0x88F997: 0x3FFFFFFF
	}
	const Coord3D pos = *obj->getPosition(); // + 0x38
	if (!m_points.empty())
	{
		// RW 0x88F9DA .. 0x88FA11: (pos - last) in scalar SSE, then RW 0x405482: x87 sqrt(y * y + x * x), compared with the spacing as loaded
		// (fld / fcomip / jb): the spacing below it, or unordered, skips
		const Coord3D &last = m_points.back();
		const float dx = SimMath::subf32(pos.x, last.x);
		const float dy = SimMath::subf32(pos.y, last.y);
		const double sum = NumericState::pc24AddW(NumericState::pc24MulW(dy, dy), NumericState::pc24MulW(dx, dx));
		if (!(NumericState::sqrtPC24(sum) >= (double)m_oilData->m_ignitionWeaponSpacing))
		{
			return UPDATE_SLEEP(1);
		}
	}
	GameLogic &logic = obj->logic();
	if (const ThingTemplate *tt = logic.things().findTemplate(m_oilData->m_breadcrumbName)) // RW 0x6D1305
	{
		if (Player *owner = obj->getControllingPlayer()) // RW 0x68B678
		{
			Construction::buildObjectNow(logic, obj, *tt, pos, 0.0f, *owner); // RW 0x88FA52 (TheBuildAssistant slot 0x38), the result unused
		}
		else
		{
			// retail passes the player on unchecked; the port names it and lays no crumb
			logic.reportError("OilSpillUpdate of " + obj->getTemplate()->getName() + ": the object has no controlling player; no crumb is laid");
		}
		if (!m_oilData->m_oilSpillFX.empty())
		{
			FXEvent ev; // RW 0x88FA66: FXList::doFXPos(OilSpillFX, pos, null, 0, null) (RW 0x494615)
			ev.kind = FXEvent::POSITION_FX;
			ev.site = "OilSpillUpdate";
			ev.frame = logic.getFrame();
			ev.fxList = &m_oilData->m_oilSpillFX;
			ev.primary = obj->getID();
			ev.position = pos;
			ev.conditions = obj->getModelConditionBits();
			logic.fxEvents().emit(ev);
		}
	}
	else
	{
		// RW 0x88FA27 (je) skips silently and still keeps the point; the port names the bad data (reportError keeps one of each text)
		logic.reportError("OilSpillUpdate of " + obj->getTemplate()->getName() + ": BreadcrumbName '" + m_oilData->m_breadcrumbName + "' is not a template; no crumb is laid");
	}
	m_points.push_back(pos); // RW 0x88FA74 (RW 0x66E1D3)
	return UPDATE_SLEEP(1);
}

void OilSpillUpdate::crc(StateHasher &h) const
{
	FireWeaponUpdate::crc(h);
	h.addU32((std::uint32_t)m_points.size());
	for (const Coord3D &p : m_points)
	{
		h.addFloat(p.x);
		h.addFloat(p.y);
		h.addFloat(p.z);
	}
}

// RW 0x88FA81 keeps version (1, 1), FireWeaponUpdate's and the points. OpenBFME native snapshot (S-4190): version 2 is that order. Version 1 is the block an
// OpenBFME build wrote while the class was an unported shell (UnportedUpdateModule::xfer: the UpdateModule block, asleep for good, and the shell's call
// count, a report counter that is dropped): such a module laid and fired nothing, so it loads in the constructor's state and keeps the shell's sleep
void OilSpillUpdate::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferUpdateModule(x);
		std::uint32_t shellCalls = 0;
		x.xferUnsignedInt(&shellCalls);
		resetWeapons();
		m_points.clear();
		return;
	}
	FireWeaponUpdate::xfer(x);
	SnapshotXfer::coords(x, m_points);
}

void OilSpillUpdate::registerClass(ModuleFactory &factory)
{
	// RW 0x659072 / create RW 0x64CC80 / createData RW 0x64CCB8
	factory.bindTypedData<OilSpillUpdateModuleData>("OilSpillUpdate", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("OilSpillUpdate", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const OilSpillUpdateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("OilSpillUpdate: the module data is not typed");
			}
			return std::make_unique<OilSpillUpdate>(thing, typed);
		});
}

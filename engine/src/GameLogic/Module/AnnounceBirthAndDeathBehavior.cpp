// OpenBFME. GPL-3.0.
// See GameLogic/Module/AnnounceBirthAndDeathBehavior.h for sources, donor facts, and inference notes.

#include "GameLogic/Module/AnnounceBirthAndDeathBehavior.h"

#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SnapshotXfer.h"

#include <memory>
#include <stdexcept>
#include <string>

void AnnounceBirthAndDeathBehaviorModuleData::buildFieldParse(MultiIniFieldParse &)
{
}

AnnounceBirthAndDeathBehavior::AnnounceBirthAndDeathBehavior(Thing *thing, const AnnounceBirthAndDeathBehaviorModuleData *data)
	: BehaviorModule(thing, data)
{
}

void AnnounceBirthAndDeathBehavior::onCreate()
{
	Object *obj = getObject(); // RW 0x888439
	if (obj && !obj->logic().creatingSnapshotObjects()) // a loaded save's hero is the neutral player's here in retail (RW 0x630BEC): no notice
	{
		if (ObjectClientHooks *hooks = obj->logic().clientHooks())
		{
			hooks->announceBirth(*obj);
		}
	}
}

void AnnounceBirthAndDeathBehavior::onDie(const DieModuleInterface::Event &)
{
	if (Object *obj = getObject())
	{
		if (ObjectClientHooks *hooks = obj->logic().clientHooks())
		{
			hooks->announceDeath(*obj);
		}
	}
}

void AnnounceBirthAndDeathBehavior::crc(StateHasher &h) const
{
	BehaviorModule::crc(h);
}

void AnnounceBirthAndDeathBehavior::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferBehaviorModule(x);
		return;
	}
	xferBehaviorModule(x);
}

void AnnounceBirthAndDeathBehavior::registerClass(ModuleFactory &modules)
{
	static const char kName[] = "AnnounceBirthAndDeathBehavior"; // registration RW 0x6587E7
	modules.bindTypedData<AnnounceBirthAndDeathBehaviorModuleData>(kName, MODULETYPE_BEHAVIOR);
	modules.bindModuleProc(kName, MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const AnnounceBirthAndDeathBehaviorModuleData *typed = dynamic_cast<const AnnounceBirthAndDeathBehaviorModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error(std::string(kName) + ": the module data is not typed");
			}
			return std::make_unique<AnnounceBirthAndDeathBehavior>(thing, typed);
		});
}

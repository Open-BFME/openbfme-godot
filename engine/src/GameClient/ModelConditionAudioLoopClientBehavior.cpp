// OpenBFME. GPL-3.0.
// See GameClient/ModelConditionAudioLoopClientBehavior.h for the target facts. Client presentation: no simulation state.

#include "GameClient/ModelConditionAudioLoopClientBehavior.h"

#include "Common/AsciiString.h"
#include "Common/Audio/GameAudio.h"
#include "Common/INIException.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameClient/Drawable.h"
#include "GameLogic/ContainParseHooks.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <stdexcept>
#include <utility>

namespace
{
typedef ModelConditionAudioLoopClientBehaviorModuleData Data;

bool same(const char *a, const char *b)
{
	return AsciiStringUtil::compareNoCase(a, b) == 0; // _strcmpi (RW 0xBD051C)
}

// RW 0x8D07CF
void parseModelCondition(INI *ini, void *instance, void *, const void *)
{
	const char *seps = ini->getSepsColon(); // INI + 0x420
	Data::Entry e;
	const char *tok = ini->getNextTokenOrNull(seps);
	while (tok)
	{
		ModelConditionFlags *mask = same(tok, "Required") ? &e.required : same(tok, "Excluded") ? &e.excluded : nullptr;
		if (mask)
		{
			for (tok = ini->getNextTokenOrNull(seps); tok; tok = ini->getNextTokenOrNull(seps))
			{
				const int bit = ModelCondition::indexOf(tok); // RW 0x4B5DA2
				if (bit < 0)
				{
					break; // RW 0x8D0864: the next label
				}
				mask->set(bit);
			}
			continue;
		}
		if (!same(tok, "Sound"))
		{
			throw INIException(5, "Expected one of %s, %s, or %s next", "Required", "Excluded", "Sound"); // RW 0x8D09B3
		}
		tok = ini->getNextToken(seps);
		if (same(tok, "NoSound"))
		{
			continue; // RW 0x8D08FB: tested as a label
		}
		const std::function<bool(const std::string &)> &exists = TheContainParseHooks().audioEventExists;
		if (!exists)
		{
			throw INIException(8, "ModelConditionAudioLoopClientBehavior: TheAudio's event table is not installed");
		}
		const std::string sound = tok;
		if (!exists(sound))
		{
			throw INIException(3, "Unknown sound %s", sound.c_str()); // RW 0x8D099D
		}
		e.sound = sound;
		tok = ini->getNextTokenOrNull(seps);
	}
	static_cast<Data *>(instance)->m_entries.push_back(e); // RW 0x8D0977
}
} // namespace

void ModelConditionAudioLoopClientBehaviorModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	static const FieldParse table[] = { // RW 0xC761A4
		{ "ModelCondition", parseModelCondition, nullptr, 0 },
		{ nullptr, nullptr, nullptr, 0 }
	};
	p.add(table);
}

const std::string &ModelConditionAudioLoopClientBehaviorModuleData::eventFor(const ModelConditionFlags &flags) const
{
	static const std::string none;
	for (const Entry &e : m_entries)
	{
		if (flags.testForAll(e.required) && flags.testForNone(e.excluded)) // RW 0x5DF56A
		{
			return e.sound;
		}
	}
	return none;
}

ModelConditionAudioLoopClientBehavior::ModelConditionAudioLoopClientBehavior(Thing *thing, const ModelConditionAudioLoopClientBehaviorModuleData *data)
	: DrawableModule(thing, data)
	, m_data(data)
	, m_loops(getDrawable() ? getDrawable()->drawServices().audioLoops : nullptr)
	, m_handle(AHSV_NoSound)
{
	if (m_loops)
	{
		m_loops->m_modules.push_back(this);
	}
}

ModelConditionAudioLoopClientBehavior::~ModelConditionAudioLoopClientBehavior()
{
	stop();
	if (m_loops)
	{
		std::vector<ModelConditionAudioLoopClientBehavior *> &v = m_loops->m_modules;
		v.erase(std::remove(v.begin(), v.end(), this), v.end());
	}
}

void ModelConditionAudioLoopClientBehavior::replaceModelConditionState(const ModelConditionFlags &flags)
{
	const std::string &next = m_data->eventFor(flags);
	if (AsciiStringUtil::compareNoCase(next, m_event) == 0)
	{
		return; // RW 0x8D0451
	}
	stop();
	m_event = next;
	if (!m_event.empty())
	{
		play();
	}
}

void ModelConditionAudioLoopClientBehavior::becameAudible()
{
	replaceModelConditionState(getDrawable()->getModelConditionFlags());
}

void ModelConditionAudioLoopClientBehavior::play()
{
	if (AudioManager *audio = m_loops ? m_loops->audio() : nullptr)
	{
		const Drawable &d = *getDrawable();
		m_handle = audio->playSoundForDrawable(m_event, (std::uint32_t)d.getID(), m_loops->ownerIndex(d.getObjectID())); // RW 0x8D047D .. 0x8D049E
	}
}

void ModelConditionAudioLoopClientBehavior::stop()
{
	AudioManager *audio = m_loops ? m_loops->audio() : nullptr;
	if (audio && m_handle >= AHSV_FirstHandle)
	{
		audio->removeAudioEvent(m_handle);
		m_handle = AHSV_NoSound;
		m_event.clear();
	}
}

void ModelConditionAudioLoops::attach(AudioManager &audio, const void *attachment, std::function<int(ObjectID)> owner)
{
	release();
	m_audio = &audio;
	m_alive = audio.lifetimeToken();
	m_attachment = attachment;
	m_owner = std::move(owner);
	for (ModelConditionAudioLoopClientBehavior *m : m_modules)
	{
		if (!m->m_event.empty())
		{
			m->play();
		}
	}
}

void ModelConditionAudioLoops::detach(const void *attachment)
{
	if (attachment == m_attachment)
	{
		release();
	}
}

void ModelConditionAudioLoops::release()
{
	AudioManager *live = audio();
	for (ModelConditionAudioLoopClientBehavior *m : m_modules)
	{
		if (live && m->m_handle >= AHSV_FirstHandle)
		{
			live->removeAudioEvent(m->m_handle);
		}
		m->m_handle = AHSV_NoSound;
	}
	m_audio = nullptr;
	m_alive.reset();
	m_attachment = nullptr;
	m_owner = nullptr;
}

void ModelConditionAudioLoopClientBehavior::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<Data>("ModelConditionAudioLoopClientBehavior", MODULETYPE_CLIENT_BEHAVIOR);
	modules.bindModuleProc("ModelConditionAudioLoopClientBehavior", MODULETYPE_CLIENT_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const Data *typed = dynamic_cast<const Data *>(data);
			if (!typed)
			{
				throw std::logic_error("ModelConditionAudioLoopClientBehavior: the module data is not typed");
			}
			return std::make_unique<ModelConditionAudioLoopClientBehavior>(thing, typed);
		});
}

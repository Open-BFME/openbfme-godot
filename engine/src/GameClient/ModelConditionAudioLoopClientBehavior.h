// OpenBFME. GPL-3.0.
//
// ModelConditionAudioLoopClientBehavior: a ClientBehavior module that keeps one sound going on its drawable while a set of model conditions holds (rubble,
// flag raising, taunts and cheers, a gate's collapse). Client presentation: no simulation state.
//
// TARGET FACTS (RotWK 2.01 game.dat, caveat S-001; BFME2 1.06 has the same code, its addresses after the RotWK ones):
//   * Registration RW 0x65BBF2 (type 3, interface mask 0x1000): create RW 0x652B03 (0x1C bytes), data RW 0x652B3B (0x14 bytes, constructor RW 0x8D0668);
//     field table RW 0xC761A4: ModelCondition (RW 0x8D07CF / BFME2 0x8CC371), any number of lines, appended to a vector at + 8 (0x9C-byte entries: the
//     event's info, the required flags + 4, the excluded flags + 0x50).
//   * A ModelCondition line: labels compared with _strcmpi, in any order and number, tokens split at the colon separators too: `Required:<flags>`,
//     `Excluded:<flags>` (each name set in the entry's mask by RW 0x4B5DA2 until one is no model condition: that token is the next label),
//     `Sound:<event>`. Any other token: INIException 5 "Expected one of %s, %s, or %s next". An event TheAudio does not know (vslot 0x12C): INIException 3
//     "Unknown sound %s". "NoSound" (RW 0x8D08F5) goes back to the label test as the next token, which refuses it. A line without Sound is an entry
//     without an event.
//   * Module (constructor RW 0x8D033D / BFME2 0x8CBECA): + 0x14 the audio handle = 1 (none), + 0x18 the current event's info = null.
//   * The drawable's constructor collects the draw and client modules that answer vslot 0x28 (here RW 0x4CE965: the interface at + 0x10) in a list
//     (Drawable + 0x158, RW 0x67A265). A flush of the model conditions (RW 0x67449C when the dirty byte + 0x443 is set, or the immediate form RW 0x6795FD)
//     hands every one of them the drawable's flags (interface slot 0, RW 0x8D04CA). The constructor sets the dirty byte (RW 0x679E31), so a new drawable
//     asks once with the flags it was made with.
//   * RW 0x8D0425 / BFME2 0x8CBFC7 (the flags): the first entry with every required and none of the excluded flags (RW 0x8D02D9, RW 0x5DF56A) gives the
//     event, none when no entry passes. The same event as the current one: nothing. Else the current one stops (RW 0x8D03F8), the new one is kept and,
//     when there is one, played attached to the drawable (RW 0x6DB62D, TheAudio vslot 0x64), its handle kept.
//   * The stop RW 0x8D03F8 / BFME2 0x8CBF9A: with TheAudio and a real handle (>= 5) the sound is removed (vslot 0x6C), the handle is 1 and the event null;
//     otherwise nothing changes.
//   * The second interface (vslot 0x30, + 0xC): slot 0 (RW 0x8D04D9, the object became audible: RW 0x67896F) runs the flags again, slot 1 (RW 0x8D04EB,
//     inaudible: RW 0x674727) stops. The port never makes an object INAUDIBLE (S-1463), so they have no caller yet.
//   * The destructor RW 0x8D055C stops.
// WHAT IS INFERENCE (OpenBFME): retail's TheAudio exists before any drawable; the port's audio manager attaches to a running game, so a module whose
// event was chosen before keeps it and plays it when the audio arrives (ModelConditionAudioLoops::attach). Events are compared by name, retail compares
// the shared info. Retail's new drawable asks at its first flush, here when the object is bound: only conditions changed in between could differ.
// BFME1 left out: its module factory has no such class, so BFME1 data cannot name it.
#pragma once

#include "Common/INI.h"
#include "Common/ModelState.h"
#include "Common/Module.h"
#include "GameLogic/ObjectTypes.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

class AudioManager;
class ModuleFactory;

class ModelConditionAudioLoopClientBehaviorModuleData : public ModuleData
{
public:
	struct Entry
	{
		std::string sound;                      ///< + 0 ("": no event)
		ModelConditionFlags required, excluded; ///< + 4 / + 0x50
	};
	std::vector<Entry> m_entries; ///< + 8
	// RW 0x8D02D9: the event of the first entry `flags` pass ("" when none does)
	const std::string &eventFor(const ModelConditionFlags &flags) const;
	static void buildFieldParse(MultiIniFieldParse &p);
};

class ModelConditionAudioLoops;

class ModelConditionAudioLoopClientBehavior : public DrawableModule
{
public:
	ModelConditionAudioLoopClientBehavior(Thing *thing, const ModelConditionAudioLoopClientBehaviorModuleData *data);
	~ModelConditionAudioLoopClientBehavior() override; ///< RW 0x8D055C

	void replaceModelConditionState(const ModelConditionFlags &flags) override; ///< RW 0x8D04CA -> 0x8D0425
	void becameAudible();                                                       ///< RW 0x8D04D9
	void becameInaudible() { stop(); }                                          ///< RW 0x8D04EB

	const std::string &currentEvent() const { return m_event; }
	std::uint32_t handle() const { return m_handle; }
	static void registerClass(ModuleFactory &modules);

private:
	friend class ModelConditionAudioLoops;
	void play();
	void stop(); ///< RW 0x8D03F8

	const ModelConditionAudioLoopClientBehaviorModuleData *m_data;
	ModelConditionAudioLoops *m_loops;
	std::uint32_t m_handle; ///< + 0x14
	std::string m_event;    ///< + 0x18
};

// The audio the modules of one game's drawables play on (DrawServices::audioLoops)
class ModelConditionAudioLoops
{
public:
	// the events chosen before the audio came start now, in the order the modules were made. `owner`: an object's controlling player's index (-1: none), what
	// the event's owner answers the manager's player filter with (RW 0x6DB566: the drawable's object's player)
	// `attachment` names the caller for detach; an earlier attachment ends here, its sounds stop on its own manager
	void attach(AudioManager &audio, const void *attachment, std::function<int(ObjectID)> owner);
	void detach(const void *attachment); ///< nothing when another attachment took over; the events stay for the next attach
	AudioManager *audio() const { return m_alive.expired() ? nullptr : m_audio; } ///< null once the manager is destroyed
	int ownerIndex(ObjectID object) const { return m_owner ? m_owner(object) : -1; }

private:
	friend class ModelConditionAudioLoopClientBehavior;
	void release();
	AudioManager *m_audio = nullptr;
	std::weak_ptr<const int> m_alive; ///< AudioManager::lifetimeToken()
	const void *m_attachment = nullptr;
	std::function<int(ObjectID)> m_owner;
	std::vector<ModelConditionAudioLoopClientBehavior *> m_modules;
};

// OpenBFME. GPL-3.0.
//
// AudioRequests (lane AUDIO-2): the part of the audio entry points (AudioEntryPoints.h) that simulation code calls. Fire-and-forget requests only: the
// logic posts them and never reads an audio result into its state. This header includes no audio type on purpose: the audio headers carry client float
// arithmetic, and a simulation translation unit must not pull them into the simulation audit. An AudioHandle is the std::uint32_t returned here.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

struct Coord3D;
class SpecialPowerTemplate;

namespace AudioApi
{
// lane CAMP-1H: an Eva event by name at a position (or none) for TheEva (RW 0x5DD9EE); from the logic worker it is queued for the audio owner (S-814).
// false: unknown / no Eva / dropped (the logic never reads it). Also declared in AudioEntryPoints.h
bool reportEva(const std::string &eventName, const Coord3D *position);
// `position`: where the voice comes from; `where`: where it happened, the jump-to location (RW 0x5DD9EE's third argument)
bool reportEva(const std::string &eventName, const Coord3D *position, const Coord3D *where);
// Parsed EvaEventStore index (RW 0x5DD9EE); -1 is None. Uses the same audio-owner queue as named reports.
bool reportEva(int eventIndex, const Coord3D *position);
std::uint32_t playSoundForObject(const std::string &eventName, std::uint32_t objectId, int owningPlayerIndex = -1);
std::uint32_t playMiscSoundForObject(const std::string &miscFieldName, std::uint32_t objectId, int owningPlayerIndex = -1);
// a MiscAudio field's event at a world position, with no player (HealCrateCollide RW 0x8C0A02: RW 0x6DA67E the position, TheAudio slot 25)
std::uint32_t playMiscSoundAtPosition(const std::string &miscFieldName, const Coord3D &position);
std::uint32_t playSoundForDrawable(const std::string &eventName, std::uint32_t drawableId, int owningPlayerIndex = -1);
// lane SPELL-3: an event at a world position with the player it belongs to (SpecialPowerModule::aboutToDoSpecialPower RW 0x89713F: the
// InitiateAtLocationSound, RW 0x6DA67E position, RW 0x66ECE1 player index, TheAudio slot 25)
std::uint32_t playSoundAtPositionForPlayer(const std::string &eventName, const Coord3D &position, int owningPlayerIndex);
// PORT-113: an event with no position and no object, with the player it belongs to (Player RW 0x6AB148: the template's LightPointsUpSound
// copied RW 0x6DA95E, RW 0x66ECE1 the player index, TheAudio slot 25). Who hears it is the manager's local-player test of the event's type (RW 0x4533A9)
std::uint32_t playSoundForPlayer(const std::string &eventName, int owningPlayerIndex);
// the same for a MiscAudio field's event (Player::addRadar RW 0x6AB311: RadarNotifyOnlineSound); a NoSound field plays nothing
std::uint32_t playMiscSoundForPlayer(const std::string &miscFieldName, int owningPlayerIndex);
// true when the event exists (the "Invalid Sound" check of the INI field parsers and Lua's audio lookups)
bool isValidEvent(const std::string &eventName);
// the logic's unit voice events (see AudioEntryPoints.h installUnitVoiceHandler)
void postUnitVoice(int voiceEvent, std::uint32_t objectId, std::uint32_t producerId = 0);
void postUnitVoice(int voiceEvent, std::uint32_t objectId, const SpecialPowerTemplate *powerTemplate, std::uint32_t targetId = 0, const Coord3D *pos = nullptr);
// a weapon's FireSound for the shooter (RW FiringTracker::shotFired 0x8E3411): loopFrames 0 = one shot; else the sound loops (re-added when it stopped)
// until `frame + loopFrames` passes without another shot (stopped by updateWeaponFireSounds, which the client calls once per logic frame)
void postWeaponFireSound(const std::string &eventName, std::uint32_t objectId, std::uint32_t loopFrames, std::uint32_t frame);
// lane AUDIO-3: a looping sound a logic module keeps the handle of (retail stores the AudioHandle in the module; here the handle lives on the audio side,
// keyed by the slot and the holder's object id, one per holder and slot). postHeldSound removes the holder's sound of that slot, then adds `eventName` for
// `objectId` (the object the sound plays on) and keeps its handle (an empty name or NoSound only removes); stopHeldSound removes it.
//   HELD_BUILDING_LOOP: GettingBuiltBehavior's Self*Loop (RW 0x8566DF adds, module + 0x24; RW 0x856644 / 0x856992 / 0x85750D remove; holder = the structure)
//                       and the dozer's building sound (startBuildingSound RW 0x88C4A3 / finishBuildingSound RW 0x88BFA9; holder = the dozer, sound on the site)
//   HELD_MOVE_LOOP:     AIInternalMoveToState's move loop (startMoveSound RW 0x748C0B keeps it at state + 0x40; onEnter RW 0x74DAE4 / onExit RW 0x748E06 remove)
//   HELD_UPGRADE_LOOP:  AudioLoopUpgrade's SoundToPlay (RW 0x8BBE71 adds, module + 0x2C; RW 0x8BBEFE / 0x8BBCB6 / 0x8BBF5A remove; holder = the module's own
//                       key, AudioLoopUpgrade::soundKey: an object can carry several, e.g. IsengardFortressCitadel four)
//   HELD_ABILITY_LOOP:  SpecialAbilityUpdate's ActiveLoopSound (data + 0x34; RW 0x854008 .. 0x85405B starts it at the trigger, module + 0x38; RW 0x85311B ..
//                       0x853131 removes it in finishAbility; holder = the module's own key, one ability of one object)
//   HELD_GATE_LOOP:     GateOpenAndCloseBehavior's SoundOpeningGateLoop / SoundClosingGateLoop (RW 0x89C261 adds, module + 0x44; RW 0x89C1BD / 0x89CD4A
//                       remove; holder = the gate)
enum HeldSoundSlot
{
	HELD_BUILDING_LOOP = 0,
	HELD_MOVE_LOOP = 1,
	HELD_UPGRADE_LOOP = 2,
	HELD_ABILITY_LOOP = 3,
	HELD_GATE_LOOP = 4,
	HELD_SOUND_SLOTS = 5
};
void postHeldSound(int slot, const std::string &eventName, std::uint32_t holderId, std::uint32_t objectId, int owningPlayerIndex = -1);
// lane PORT-93: RW 0x854008 .. 0x85405B (the trigger of every special ability): when the data's ActiveLoopSound (data + 0x34) is set and the manager says the
// kept handle (module + 0x38) is not playing (RW 0xDE42FC vslot 0xD0), the event is added for the object (RW 0x6DB5B3) through the manager's vslot 0x64 and its
// handle kept at + 0x38 (RW 0x854054). Already playing: nothing is added, so one active ability sounds once. Mirrors postHeldSound's holder bookkeeping.
void resumeHeldSound(int slot, const std::string &eventName, std::uint32_t holderId, std::uint32_t objectId, int owningPlayerIndex = -1);
void stopHeldSound(int slot, std::uint32_t holderId);
// the sounds of a slot that are still kept (the report, the tests); the handle `holderId` keeps in `slot` (0: none)
size_t heldSounds(int slot);
std::uint32_t heldSound(int slot, std::uint32_t holderId);
} // namespace AudioApi

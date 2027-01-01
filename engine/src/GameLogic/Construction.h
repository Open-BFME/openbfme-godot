// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// Construction (lane BUILD-1): the shared pieces of building a structure: the foundation object a plot or a dozer makes, the progress to completion, the player
// notifications. The module classes (FoundationAIUpdate, DozerAIUpdate, GettingBuiltBehavior) and the command dispatcher call these.
//
// TARGET FACTS (RotWK game.dat, S-001 caveat; static disassembly):
//   FoundationAIUpdate::construct RW 0x858701 (vtable of the +0x20 interface RW 0xC30DE8 slot 7), reached from BuildAssistant slot 0x38 RW 0x797796 when the builder
//   is a BASE_FOUNDATION (a build plot) and from the dispatcher RW 0x77A91B (MSG_FOUNDATION_CONSTRUCT). In order:
//     * refused (null) when an argument is missing or the plot is destroyed (status bit 0), and, unless `instant`, when the plot's CastleMemberBehavior already records
//       an occupant (RW 0x79A09D);
//     * the object: newObject(tmpl, the owner's default team, empty status mask) (RW 0x6D165E), producer = the plot (RW 0x68B6A1);
//     * the angle: with KindOf FACE_AWAY_FROM_CASTLE_KEEP the direction from the castle keep to the plot (atan2, normalised) plus PlacementViewAngle, unless the castle
//       has DisableStructureRotation; else with NEED_BASE_FOUNDATION PlacementViewAngle plus the plot's own orientation;
//     * not instant, NEED_BASE_FOUNDATION and not BASE_FOUNDATION: construction percent 0.0 (RW 0x858924), status UNDER_CONSTRUCTION (RW 0x62684D), model conditions
//       clearAndSet(clear AWAITING_CONSTRUCTION, set PARTIALLY_CONSTRUCTED | ACTIVELY_BEING_CONSTRUCTED) (RW 0x68D607);
//     * the plot's BuildVariation 1 / 2 sets BUILD_VARIATION_ONE / TWO on the new object;
//     * the object is out of the world (RW 0x68C18F) from its creation until it stands at its place: teleportTo (RW 0x696E63), setOrientation, teleportTo again, then
//       back in the world (RW 0x68E31F) and Player::onStructureCreated (RW 0x6AAF3B);
//     * instant: the under-construction status clears, the percent is -1 and the object enters the pathfinder map (RW 0x6E85E9);
//     * onMapPlacement (RW 0x694692), then the pathfinder map unless WALK_ON_TOP_OF_WALL;
//     * when the plot and the new object both have a CastleMemberBehavior the plot's keep and castle ids are copied to the new object's (RW 0x858ADC .. 0x858AE5), and
//       a build that is not instant is paid (lane BACKLOG2): calcCostToBuild(tmpl, owner, plot) (RW 0x73C25F, money RW 0x7B17EF, the score RW 0x79DFC2), the object
//       keeps the price paid (RW + 0x33C);
//     * the plot's upgrades are added to the object's (RW 0x68CC6C) and its upgrade modules updated (RW 0x6936FE); an instant build runs onBuildComplete (RW 0x68D252).
//   BFME2 1.06 0x85569D does the same in the same order. A castle makes its members with the same function, itself as the plot (constructOnFoundation).
//   BuildAssistant slot 0x38 for any other builder with no AI path builds the object at once (RW 0x7978A1 ff): newObject with the status mask 4 (UNDER_CONSTRUCTION)
//   when the template is a STRUCTURE, producer, position, orientation, the pathfinder map, Player::onStructureCreated + onStructureConstructionComplete (RW 0x6AAF3B /
//   0x6AA72B), onBuildComplete.
// TARGET (lane BUILD-2, RW 0x857E77 / 0x88DE43; see GettingBuiltBehavior and DozerAIUpdate): a plot's rising foundation starts at 1.0 health (RW 0x85895D:
// internalChangeHealth(1.0 - health)). Its GettingBuiltBehavior runs from its constructor: without a WorkerName it builds itself (heals max health / calcTimeToBuild per
// frame through attemptHealingFromSoleBenefactor, RW 0x690584; the percent is health / max * 100), else it spawns the worker, whose dozer AI adds 100 / calcTimeToBuild
// to the percent and max health / that to the health per frame of work and completes the structure at 100; a Porter's foundation is built the same way by the
// Porter. The open parts are stops S-650 .. S-656.
//
// Simulation maths goes through SimMath.

#pragma once

#include "Common/INIDataTypes.h"
#include "GameLogic/ObjectTypes.h"

#include <string>
#include <vector>

class FoundationAIUpdate;
class GameLogic;
class Object;
class Player;
class ThingTemplate;

namespace Construction
{
// RW 0x6AAF3B: the structure joined its player (a foundation, a map structure); nothing counts yet (command points count at completion, or at creation for a map
// object that is complete at birth: Object::friend_initObject)
void onStructureCreated(Player &player, Object *builder, Object &structure);
// RW 0x6AA72B -> 0x6AA7A8 -> 0x68E0C2: the structure is complete: its command points join the player's pool
void onStructureConstructionComplete(Player &player, Object *builder, Object &structure, bool fromRebuild);

// completes an under-construction structure: percent -1, status cleared, model conditions (clear AWAITING_CONSTRUCTION; clear or, when CastleBehavior is
// present per RW 0x88DEFD / BFME2 0x88AC08, hold PARTIALLY_CONSTRUCTED & ACTIVELY_BEING_CONSTRUCTED for 5 frames; set CONSTRUCTION_COMPLETE), player notification, onBuildComplete
void completeConstruction(Object &structure, Object *builder);

// RW 0x858701: a plot makes a building (see the file comment). `instant` builds it complete at once. Null when refused (reasons go to GameLogic::reportError for the
// ones that are not the plain "plot busy / no money" refusals).
Object *constructOnPlot(Object &plot, const ThingTemplate &what, const Coord3D &pos, float angle, Player &owner, bool instant);
// the part of RW 0x858701 a castle runs for its layout's members too (RW 0x7987EE -> 0x859198 / BFME2 0x796311 -> 0x856134, the castle as the foundation): the
// structure is made, placed and told to its player, without the port's refusals, occupancy and presentation of a plot
Object *constructOnFoundation(Object &plot, const FoundationAIUpdate &foundation, const ThingTemplate &what, const Coord3D &pos, float angle, Player &owner, bool instant);

// DozerAIUpdate::construct (the builder's vslot 0x1F8, RW 0x797796 for a DOZER builder; slot 0x64 RW 0x88D272): the structure is made as an inert phantom (PENDING_CONSTRUCTION,
// PHANTOM_STRUCTURE, effectively dead, out of the world) with the builder as producer, the owner pays the price now; null when refused. lane FBSIM-1
// isRebuild (the dozer's + 0x4D0, the interface's + 0x28 byte, lane BFME2CAMP1): nothing is withdrawn and no paid cost set (RW 0x88D2F9)
Object *constructByDozer(Object &dozer, const ThingTemplate &what, const Coord3D &pos, float angle, Player &owner, bool isRebuild = false);
// slot 0x68 RW 0x88D44F: the dozer reached its phantom: false when the site is no longer legal (the caller removes it), else the structure is in the world, UNDER_CONSTRUCTION
// at 1 hit point with its pathfinder footprint (lane FBSIM-1)
// isRebuild (+ 0x4D0): no legality test, and the structure also gets RECONSTRUCTING (status 21, RW 0x88D5F0 .. 0x88D601)
bool placePhantomStructure(Object &dozer, Object &structure, bool isRebuild = false);
// BuildAssistant slot 0x38 for a builder that is neither a dozer nor a plot (the script engine, the AI): the structure appears complete at once (RW 0x7978A1 ff)
Object *buildObjectNow(GameLogic &logic, Object *builder, const ThingTemplate &what, const Coord3D &pos, float angle, Player &owner);

// lane POSTERNPLOT-1: the FoundationAIUpdate interface's slot 2 (RW 0x8582DE, tier A = BFME2 0x85527A, decomp FoundationAIUpdate.cpp
// FoundationAIUpdate::rva0045527A; reached through the this - 0x20 thunks RW 0x79AA54 (CastleBehavior's interface vtable RW 0xC30DE8 + 8) and RW 0x8583DA):
// the foundation's occupant (RW + 0x28) becomes `id`; an unchanged id does nothing. With an id: a foundation that is no WALL_UPGRADE (template + 0x11A bit 6)
// gets the status UNSELECTABLE (3, RW 0x62684D) and its drawable fades out over 10 frames (RW 0x670A50); a WALL_UPGRADE one leaves the local player's
// selection (MSG_REMOVE_FROM_SELECTED_GROUP 0x3ED + InGameUI::deselectDrawable, client). With 0: a foundation that is no WALL_UPGRADE loses UNSELECTABLE and
// fades in over 30 frames (RW 0x670AA2). INFERENCE (S-952): the port keeps the occupant on the foundation's CastleMemberBehavior (what
// CastleBehavior::occupantOf reads); a foundation without one, or a castle (whose occupant is its keep), keeps none: false (the caller reports it, S-4855) and nothing changes; true otherwise
bool setFoundationOccupant(Object &foundation, ObjectID id);

// the model condition flag index by the binary's name (-1: not in the table; a logic error to ask for such a name)
int modelConditionIndex(const char *name);
void setModelConditions(Object &obj, const std::vector<const char *> &clear, const std::vector<const char *> &set);

std::vector<std::string> stopLines();
} // namespace Construction

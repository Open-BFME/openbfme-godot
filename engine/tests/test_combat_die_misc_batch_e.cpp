// OpenBFME unit tests for the eleven Batch E modules and their shared prerequisites.

#include "doctest.h"

#include "CombatTestUtil.h"
#include "ObjectTestUtil.h"

#include "Common/Recorder.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/CrateSystem.h"
#include "LogicTestUtil.h"
#include "GameLogic/ObjectCreationList.h"
#include "GameLogic/Module/AssistedTargetingUpdate.h"
#include "GameLogic/Module/AutoFindHealingUpdate.h"
#include "GameLogic/Module/BoneFXUpdate.h"
#include "GameLogic/Module/CallHelpOnDamage.h"
#include "GameLogic/Module/CreateCrateDie.h"
#include "GameLogic/Module/FloatUpdate.h"
#include "GameLogic/Module/HeightDieUpdate.h"
#include "GameLogic/Module/LogicModules.h"
#include "GameLogic/Module/RadiusDecalUpdate.h"
#include "GameLogic/Module/SpecialPowerCompletionDie.h"
#include "GameNetwork/LANLobby.h"
#include "GameNetwork/NetPacket.h"

#include <array>
#include <string>

namespace
{
struct BatchEWorld : objtest::World
{
	BatchEWorld() { LogicModules::registerAll(modules); }
};

const ThingTemplate::Nugget *nugget(const ThingTemplate &thing, const std::string &name)
{
	for (const ThingTemplate::Nugget &entry : thing.behaviorModules().nuggets())
	{
		if (entry.name == name)
		{
			return &entry;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("Batch E: all eleven non-Horde modules have registered runtimes")
{
	BatchEWorld world;
	const std::array<const char *, 11> names = { "AssistedTargetingUpdate", "AutoFindHealingUpdate", "BoneFXDamage", "BoneFXUpdate", "CallHelpOnDamage",
		"CreateCrateDie", "FloatUpdate", "HeightDieUpdate", "PreorderCreate", "RadiusDecalUpdate", "SpecialPowerCompletionDie" };
	for (const char *name : names)
	{
		const ModuleFactory::ModuleTemplate *module = world.modules.findModuleTemplate(name, MODULETYPE_BEHAVIOR);
		REQUIRE(module != nullptr);
		CHECK(module->portedModule == true);
	}
	const ModuleFactory::ModuleTemplate *horde = world.modules.findModuleTemplate("HordeTransportContainDamage", MODULETYPE_BEHAVIOR);
	REQUIRE(horde != nullptr);
	CHECK(horde->portedModule == false);
}

TEST_CASE("Batch E: module field tables parse and CrateData overrides preserve their base")
{
	BatchEWorld world;
	const std::string error = world.load(R"ini(
CrateData DefaultCrate
  CreationChance = 0.25
  CrateObject = DefaultDrop 0.25
  KillerScience = None
End
CrateData BatchCrate
  CreationChance = 0.75
  VeterancyLevel = VETERAN
  KilledByType = INFANTRY
  CrateObject = BatchDrop 0.75
End
Object BatchEFields
  Behavior = AssistedTargetingUpdate ModuleTag_Assisted
    AssistingClipSize = 3
    AssistingWeaponSlot = PRIMARY
    LaserFromAssisted = BatchLaserFrom
    LaserToTarget = BatchLaserTo
  End
  Behavior = AutoFindHealingUpdate ModuleTag_Healing
    ScanRate = 600
    ScanRange = 240
    NeverHeal = 0.6
    AlwaysHeal = 0.2
  End
  Behavior = BoneFXDamage ModuleTag_BoneDamage
  End
  Behavior = BoneFXUpdate ModuleTag_BoneUpdate
    PristineFXList1 = Bone:ROOT OnlyOnce:Yes 0 0 FXList:BatchDamageFX
    DamagedFXList1 = Bone:ROOT OnlyOnce:Yes 0 0 FXList:BatchDamageFX
    DamageFXTypes = -SLASH
  End
  Behavior = CallHelpOnDamage ModuleTag_CallHelp
    DamageTypes = -SLASH
    CallRadius = 180
    CallDelay = 600
    MoveToAttacker = Yes
  End
  Behavior = CreateCrateDie ModuleTag_CrateDie
    CrateData = BatchCrate
  End
  Behavior = FloatUpdate ModuleTag_Float
    Enabled = No
  End
  Behavior = HeightDieUpdate ModuleTag_HeightDie
    TargetHeight = 24
    TargetHeightIncludesStructures = Yes
    OnlyWhenMovingDown = Yes
    DestroyAttachedParticlesAtHeight = 12
    SnapToGroundOnDeath = Yes
    InitialDelay = 600
  End
  Behavior = PreorderCreate ModuleTag_Preorder
  End
  Behavior = RadiusDecalUpdate ModuleTag_Radius
  End
  Behavior = SpecialPowerCompletionDie ModuleTag_PowerDie
    SpecialPowerTemplate = BatchPower
  End
End
Object BatchEDefaults
  Behavior = AssistedTargetingUpdate ModuleTag_Assisted
  End
  Behavior = FloatUpdate ModuleTag_Float
  End
End
)ini");
	REQUIRE_MESSAGE(error.empty(), error);

	const ThingTemplate *thing = world.get("BatchEFields");
	REQUIRE(thing != nullptr);
	const auto *assisted = dynamic_cast<const AssistedTargetingUpdateModuleData *>(nugget(*thing, "AssistedTargetingUpdate")->data.get());
	REQUIRE(assisted != nullptr);
	CHECK(assisted->m_clipSize == 3);
	CHECK(assisted->m_weaponSlot == 0);
	CHECK(assisted->m_laserFromAssisted == "BatchLaserFrom");
	CHECK(assisted->m_laserToTarget == "BatchLaserTo");

	const auto *healing = dynamic_cast<const AutoFindHealingUpdateModuleData *>(nugget(*thing, "AutoFindHealingUpdate")->data.get());
	REQUIRE(healing != nullptr);
	CHECK(healing->m_scanFrames == 3);
	CHECK(healing->m_scanRange == 240.0f);
	CHECK(healing->m_neverHeal == 0.6f);
	CHECK(healing->m_alwaysHeal == 0.2f);

	const auto *bone = dynamic_cast<const BoneFXUpdateModuleData *>(nugget(*thing, "BoneFXUpdate")->data.get());
	REQUIRE(bone != nullptr);
	CHECK(bone->fx[BODY_PRISTINE][0].bone == "ROOT");
	CHECK(bone->fx[BODY_DAMAGED][0].bone == "ROOT");
	CHECK(bone->fx[BODY_DAMAGED][0].onlyOnce == true);
	CHECK(bone->damageFXTypes == (0xFFFFFFFFu & ~(1u << 1)));

	const auto *callHelp = dynamic_cast<const CallHelpOnDamageModuleData *>(nugget(*thing, "CallHelpOnDamage")->data.get());
	REQUIRE(callHelp != nullptr);
	CHECK(callHelp->m_damageTypes == (0xFFFFFFFFu & ~(1u << 1)));
	CHECK(callHelp->m_radius == 180.0f);
	CHECK(callHelp->m_delay == 3);
	CHECK(callHelp->m_moveToAttacker == true);

	const auto *crateDie = dynamic_cast<const CreateCrateDieModuleData *>(nugget(*thing, "CreateCrateDie")->data.get());
	REQUIRE(crateDie != nullptr);
	REQUIRE(crateDie->m_crateNames.size() == 1);
	CHECK(crateDie->m_crateNames[0] == "BatchCrate");

	const auto *floating = dynamic_cast<const FloatUpdateModuleData *>(nugget(*thing, "FloatUpdate")->data.get());
	REQUIRE(floating != nullptr);
	CHECK(floating->m_enabled == false);
	const ThingTemplate *defaulted = world.get("BatchEDefaults");
	REQUIRE(defaulted != nullptr);
	const auto *assistedDefaults = dynamic_cast<const AssistedTargetingUpdateModuleData *>(nugget(*defaulted, "AssistedTargetingUpdate")->data.get());
	REQUIRE(assistedDefaults != nullptr);
	CHECK(assistedDefaults->m_clipSize == 1);
	CHECK(assistedDefaults->m_weaponSlot == 0);
	const auto *floatDefaults = dynamic_cast<const FloatUpdateModuleData *>(nugget(*defaulted, "FloatUpdate")->data.get());
	REQUIRE(floatDefaults != nullptr);
	CHECK(floatDefaults->m_enabled == false);

	const auto *height = dynamic_cast<const HeightDieUpdateModuleData *>(nugget(*thing, "HeightDieUpdate")->data.get());
	REQUIRE(height != nullptr);
	CHECK(height->m_targetHeight == 24.0f);
	CHECK(height->m_targetHeightIncludesStructures == true);
	CHECK(height->m_onlyWhenMovingDown == true);
	CHECK(height->m_destroyAttachedParticlesAtHeight == 12.0f);
	CHECK(height->m_snapToGroundOnDeath == true);
	CHECK(height->m_initialDelay == 3);

	const auto *powerDie = dynamic_cast<const SpecialPowerCompletionDieModuleData *>(nugget(*thing, "SpecialPowerCompletionDie")->data.get());
	REQUIRE(powerDie != nullptr);
	CHECK(powerDie->m_specialPowerName == "BatchPower");

	const CrateTemplateData *base = world.things.crates().find("BatchCrate");
	REQUIRE(base != nullptr);
	CHECK(world.things.crates().find("batchcrate") == base);
	CHECK(base->creationChance == 0.75f);
	CHECK(base->veterancyLevel == 1);
	REQUIRE(base->possibleCrates.size() == 2);
	CHECK(base->possibleCrates[0].crateName == "DefaultDrop");
	CHECK(base->possibleCrates[0].chance == 0.25f);
	CHECK(base->possibleCrates[1].crateName == "BatchDrop");
	CHECK(base->possibleCrates[1].chance == 0.75f);
	const CrateTemplateData *defaultCrate = world.things.crates().find("DefaultCrate");
	REQUIRE(defaultCrate != nullptr);
	CHECK(defaultCrate->veterancyLevel == 5);

	const std::string continuedError = world.load("CrateData BatchCrate\n  CreationChance = 0.5\nEnd\n", INI_LOAD_MULTIFILE, "additional.ini");
	REQUIRE_MESSAGE(continuedError.empty(), continuedError);
	const CrateTemplateData *continued = world.things.crates().find("BatchCrate");
	REQUIRE(continued != nullptr);
	CHECK(continued->creationChance == 0.5f);
	REQUIRE(continued->possibleCrates.size() == 2);
	CHECK(continued->possibleCrates[1].crateName == "BatchDrop");

	const std::string overrideError = world.load("CrateData BatchCrate\n  OwnedByMaker = Yes\nEnd\n", INI_LOAD_CREATE_OVERRIDES, "map.ini");
	REQUIRE_MESSAGE(overrideError.empty(), overrideError);
	const CrateTemplateData *overridden = world.things.crates().find("BatchCrate");
	REQUIRE(overridden != nullptr);
	CHECK(overridden->creationChance == 0.5f);
	CHECK(overridden->ownedByMaker == true);
	REQUIRE(overridden->possibleCrates.size() == 2);
	const std::string childOverrideError = world.load("CrateData BatchCrate\n  OwnedByMaker = No\nEnd\n", INI_LOAD_CHILD_OBJECT, "child.ini");
	REQUIRE_MESSAGE(childOverrideError.empty(), childOverrideError);
	const CrateTemplateData *childOverridden = world.things.crates().find("BatchCrate");
	REQUIRE(childOverridden != nullptr);
	CHECK(childOverridden->creationChance == 0.5f);
	CHECK(childOverridden->ownedByMaker == false);
	REQUIRE(childOverridden->possibleCrates.size() == 2);
	world.things.crates().reset();
	const CrateTemplateData *reset = world.things.crates().find("BatchCrate");
	REQUIRE(reset != nullptr);
	CHECK(reset->creationChance == 0.5f);
	CHECK(reset->ownedByMaker == false);
	REQUIRE(reset->possibleCrates.size() == 2);
	const std::string childFirstError = world.load("CrateData ChildFirst\n  OwnedByMaker = Yes\nEnd\n", INI_LOAD_CHILD_OBJECT, "child-first.ini");
	REQUIRE_MESSAGE(childFirstError.empty(), childFirstError);
	REQUIRE(world.things.crates().find("ChildFirst") != nullptr);
	world.things.crates().reset();
	const CrateTemplateData *childFirst = world.things.crates().find("childfirst");
	REQUIRE(childFirst != nullptr);
	CHECK(childFirst->ownedByMaker == true);
}

TEST_CASE("Batch E: OCL Attack dispatches its position command and radius decal to their modules")
{
	struct OCLWorld : combattest::CombatWorld
	{
		ObjectCreationListStore store{ w.keys };
		ObjectCreationListStore *savedStore = TheObjectCreationListStore;
		OCLWorld()
		{
			TheObjectCreationListStore = &store;
			RadiusDecalUpdate::registerClass(w.modules);
			w.fx.env.blocks.registerBlock("ObjectCreationList", [](INI *ini) { ObjectCreationListStore::parseObjectCreationListDefinitionGlobal(ini); });
			std::string error = w.load("ObjectCreationList BatchAttack\n  Attack\n    NumberOfShots = 2\n    WeaponSlot = SECONDARY\n    DeliveryDecal = BatchDecal\n    DeliveryDecalRadius = 64\n  End\nEnd\n");
			REQUIRE_MESSAGE(error.empty(), error);
			error = w.load("Object BatchAttackSource\n  KindOf = INFANTRY CAN_ATTACK SELECTABLE\n  Geometry = CYLINDER\n  GeometryMajorRadius = 8\n  GeometryMinorRadius = 8\n  GeometryHeight = 20\n  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n  Behavior = AIUpdateInterface ModuleTag_AI\n  End\n  Behavior = RadiusDecalUpdate ModuleTag_Radius\n  End\nEnd\n");
			REQUIRE_MESSAGE(error.empty(), error);
		}
		~OCLWorld() { TheObjectCreationListStore = savedStore; }
	};

	OCLWorld world;
	const ObjectCreationList *list = world.store.findObjectCreationList("BatchAttack");
	REQUIRE(list != nullptr);
	REQUIRE(list->nuggets().size() == 1);
	const OCLNugget &attack = list->nuggets()[0];
	CHECK(attack.kind == OCLNugget::ATTACK);
	CHECK(attack.numberOfShots == 2);
	CHECK(attack.weaponSlot == 1);
	CHECK(attack.deliveryDecal == "BatchDecal");
	CHECK(attack.deliveryDecalRadius == 64.0f);

	Object *source = world.unit("BatchAttackSource", 'A', 200.0f, 200.0f);
	REQUIRE(source != nullptr);
	REQUIRE(source->getControllingPlayer() != nullptr);
	REQUIRE(dynamic_cast<RadiusDecalUpdate *>(source->findModule("RadiusDecalUpdate")) != nullptr);
	const Coord3D destination{ 300.0f, 240.0f, 0.0f };
	CHECK(list->create(*world.logic, source, *source->getPosition(), &destination).empty());
	CHECK(list->m_unportedUses == 0);
	bool sawRadiusStop = false;
	for (const std::string &stop : world.logic->report().stops)
	{
		sawRadiusStop = sawRadiusStop || stop.find("[S-7796] RadiusDecalUpdate:") == 0;
	}
	CHECK(sawRadiusStop == true);
}

TEST_CASE("Batch E: preorder entitlement survives versioned GameInfo, LANLobby START, and Replay headers")
{
	SkirmishGameInfo setup;
	setup.mapName = "maps/test/test.map";
	setup.slots[0].state = SLOT_PLAYER;
	setup.slots[0].name = u"Host";
	setup.slots[0].isPreorder = true;
	setup.slots[1].state = SLOT_EASY_AI;
	setup.slots[1].name = u"AI";

	// Legacy GameInfo (slotPreorder = false) omits preorder bytes and decodes isPreorder as false.
	{
		NetByteWriter legacyWriter;
		NetPacket::writeGameInfo(legacyWriter, setup, false, false, false);
		SkirmishGameInfo legacyDecoded;
		std::string error;
		NetByteReader legacyReader(legacyWriter.data());
		REQUIRE_MESSAGE(NetPacket::readGameInfo(legacyReader, legacyDecoded, &error, false, true, true, false, false, false), error);
		CHECK(legacyReader.atEnd());
		CHECK(legacyDecoded.slots[0].isPreorder == false);
		CHECK(legacyDecoded.slots[1].isPreorder == false);
	}

	// Versioned GameInfo (slotPreorder = true) preserves preorder flags.
	{
		NetByteWriter writer;
		NetPacket::writeGameInfo(writer, setup, true, true, true);
		SkirmishGameInfo decoded;
		std::string error;
		NetByteReader reader(writer.data());
		REQUIRE_MESSAGE(NetPacket::readGameInfo(reader, decoded, &error, false, true, true, true, true, true), error);
		CHECK(reader.atEnd());
		CHECK(decoded.slots[0].isPreorder == true);
		CHECK(decoded.slots[1].isPreorder == false);
	}

	// LANLobby START v16 preserves preorder flags.
	{
		LobbyStart start;
		start.game.game = setup;
		start.networkSlot[0] = true;
		const std::vector<std::uint8_t> bytes = LANLobby::encodeStart(start);
		CHECK(bytes[3] == 16);
		LobbyStart out;
		std::string error;
		REQUIRE_MESSAGE(LANLobby::decodeStart(bytes, out, &error), error);
		CHECK(out.game.game.slots[0].isPreorder == true);
		CHECK(out.game.game.slots[1].isPreorder == false);
	}

	// Replay header writes v11 when no slot has preorder and v15 when a slot has preorder.
	{
		ReplayHeader h;
		h.profile = ProfileIdentity::fromText("test profile\n");
		h.game.game = setup;
		h.recordingSlot = 0;
		h.game.game.slots[0].isPreorder = false;
		ReplayWriter wOff;
		wOff.setKeepCopy(true);
		std::string error;
		REQUIRE_MESSAGE(wOff.open("", h, &error), error);
		wOff.recordHash(0, 7);
		std::vector<std::uint8_t> bytesOff;
		REQUIRE_MESSAGE(wOff.logUpTo(0, 7, bytesOff, &error), error);
		CHECK(bytesOff[8] == 11);
		ReplayFile parsedOff;
		REQUIRE_MESSAGE(ReplayFile::parse(bytesOff, parsedOff, &error), error);
		CHECK(parsedOff.header.game.game.slots[0].isPreorder == false);

		h.game.game.slots[0].isPreorder = true;
		ReplayWriter wOn;
		wOn.setKeepCopy(true);
		REQUIRE_MESSAGE(wOn.open("", h, &error), error);
		wOn.recordHash(0, 7);
		std::vector<std::uint8_t> bytesOn;
		REQUIRE_MESSAGE(wOn.logUpTo(0, 7, bytesOn, &error), error);
		CHECK(bytesOn[8] == 15);
		ReplayFile parsedOn;
		REQUIRE_MESSAGE(ReplayFile::parse(bytesOn, parsedOn, &error), error);
		CHECK(parsedOn.header.game.game.slots[0].isPreorder == true);
		CHECK(parsedOn.header.game.game.slots[1].isPreorder == false);
	}
}

TEST_CASE("Batch E: CreateCrateDie reports named errors on unknown CrateData and unknown CrateObject templates")
{
	combattest::CombatWorld world;
	std::string error = world.w.load(
		"CrateData MissingTemplateCrate\n"
		"  CreationChance = 1.0\n"
		"  CrateObject = NoSuchCrateTemplate 1.0\n"
		"End\n"
		"Object CrateErrorVictim\n"
		"  KindOf = INFANTRY\n"
		"  Geometry = CYLINDER\n"
		"  GeometryMajorRadius = 5\n"
		"  GeometryMinorRadius = 5\n"
		"  GeometryHeight = 10\n"
		"  Body = ActiveBody ModuleTag_Body\n"
		"    MaxHealth = 10\n"
		"  End\n"
		"  Behavior = CreateCrateDie ModuleTag_Die\n"
		"    CrateData = NoSuchCrateData\n"
		"    CrateData = MissingTemplateCrate\n"
		"  End\n"
		"End\n");
	REQUIRE_MESSAGE(error.empty(), error);
	Object *victim = world.unit("CrateErrorVictim", 'A', 200.0f, 200.0f);
	REQUIRE(victim != nullptr);
	victim->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	bool sawUnknownData = false;
	bool sawUnknownTemplate = false;
	for (const std::string &err : world.logic->report().errors)
	{
		sawUnknownData = sawUnknownData || err == "CreateCrateDie: unknown CrateData 'NoSuchCrateData'";
		sawUnknownTemplate = sawUnknownTemplate || err == "CreateCrateDie: unknown CrateObject template 'NoSuchCrateTemplate'";
	}
	CHECK(sawUnknownData == true);
	CHECK(sawUnknownTemplate == true);
}

TEST_CASE("Batch E: BoneFXUpdate spawns OCL at object position deterministically when launch offsets are absent")
{
	struct BoneOCLWorld : combattest::CombatWorld
	{
		ObjectCreationListStore store{ w.keys };
		ObjectCreationListStore *savedStore = TheObjectCreationListStore;
		BoneOCLWorld()
		{
			TheObjectCreationListStore = &store;
			w.fx.env.blocks.registerBlock("ObjectCreationList", [](INI *ini) { ObjectCreationListStore::parseObjectCreationListDefinitionGlobal(ini); });
			std::string error = w.load(
				"Object BoneOCLChild\n"
				"  KindOf = INFANTRY\n"
				"  Geometry = CYLINDER\n"
				"  GeometryMajorRadius = 4\n"
				"  GeometryMinorRadius = 4\n"
				"  GeometryHeight = 8\n"
				"  Body = ActiveBody ModuleTag_Body\n"
				"    MaxHealth = 10\n"
				"  End\n"
				"End\n"
				"ObjectCreationList BatchBoneOCL\n"
				"  CreateObject\n"
				"    ObjectNames = BoneOCLChild\n"
				"    Count = 1\n"
				"  End\n"
				"End\n"
				"Object BoneOCLHost\n"
				"  KindOf = STRUCTURE\n"
				"  Geometry = CYLINDER\n"
				"  GeometryMajorRadius = 10\n"
				"  GeometryMinorRadius = 10\n"
				"  GeometryHeight = 20\n"
				"  Body = ActiveBody ModuleTag_Body\n"
				"    MaxHealth = 100\n"
				"  End\n"
				"  Behavior = BoneFXDamage ModuleTag_BoneDamage\n"
				"  End\n"
				"  Behavior = BoneFXUpdate ModuleTag_BoneUpdate\n"
				"    PristineOCL1 = Bone:MISSINGBONE OnlyOnce:Yes 0 0 OCL:BatchBoneOCL\n"
				"    PristineParticleSystem1 = Bone:MISSINGBONE OnlyOnce:Yes 0 0 PSys:None\n"
				"  End\n"
				"End\n");
			REQUIRE_MESSAGE(error.empty(), error);
		}
		~BoneOCLWorld() { TheObjectCreationListStore = savedStore; }
	};

	BoneOCLWorld world;
	REQUIRE(world.logic->combat().launchOffsets() == nullptr);
	const ThingTemplate *hostTmpl = world.w.things.findTemplate("BoneOCLHost");
	REQUIRE(hostTmpl != nullptr);
	const auto *boneData = dynamic_cast<const BoneFXUpdateModuleData *>(nugget(*hostTmpl, "BoneFXUpdate")->data.get());
	REQUIRE(boneData != nullptr);
	CHECK(boneData->particles[0][0].name.empty() == true);
	Object *host = world.unit("BoneOCLHost", 'A', 210.0f, 220.0f);
	REQUIRE(host != nullptr);
	for (int phase = 1; phase <= 6; ++phase)
	{
		world.logic->update(phase);
	}
	CHECK(world.logic->fxEvents().total() == 0u);
	int spawned = 0;
	for (Object *obj = world.logic->getFirstObject(); obj; obj = obj->getNextObject())
	{
		if (obj && obj->getTemplate() && obj->getTemplate()->getName() == "BoneOCLChild")
		{
			++spawned;
			CHECK(obj->getPosition()->x == 210.0f);
			CHECK(obj->getPosition()->y == 220.0f);
		}
	}
	CHECK(spawned == 1);
}

TEST_CASE("Batch E: preorder entitlement survives player snapshots and affects the state hash")
{
	logictest::LogicWorld world;
	Player *player = world.players.findPlayerWithName("Alice");
	REQUIRE(player != nullptr);
	StateHasher initialHasher;
	player->crc(initialHasher);
	const std::uint32_t initialHash = initialHasher.value();

	XferSave oldSave;
	player->xfer(oldSave, world.teams);
	REQUIRE_FALSE(oldSave.data().empty());
	CHECK(oldSave.data()[0] == 2);
	player->setPlayerPreorder(true);
	XferLoad oldLoad(oldSave.data());
	player->xfer(oldLoad, world.teams);
	CHECK(player->didPlayerPreorder() == false);

	player->setPlayerPreorder(true);
	StateHasher preorderHasher;
	player->crc(preorderHasher);
	CHECK(preorderHasher.value() != initialHash);
	XferSave preorderSave;
	player->xfer(preorderSave, world.teams);
	REQUIRE_FALSE(preorderSave.data().empty());
	CHECK(preorderSave.data()[0] == 8);
	CHECK(preorderSave.data().back() == 1);

	player->setPlayerPreorder(false);
	XferLoad preorderLoad(preorderSave.data());
	player->xfer(preorderLoad, world.teams);
	CHECK(player->didPlayerPreorder() == true);
	XferSave roundTrip;
	player->xfer(roundTrip, world.teams);
	CHECK(roundTrip.data() == preorderSave.data());
}

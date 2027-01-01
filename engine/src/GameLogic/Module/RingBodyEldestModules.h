// OpenBFME. GPL-3.0.
//
// Ring, body, weather, stealth-broadcast, spawned-model-condition and eldest-module behavior ports.
// Retail behavior was checked in BFME2 1.06 and RotWK 2.01. The cited function pairs below are
// the entry points used by the implementations (BFME2 1.06 addresses are RVAs from ImageBase 0x00400000;
// RotWK 2.01 addresses are VAs); edition behavior is shared for these eight modules.

#pragma once

#include "Common/INI.h"
#include "Common/INIDataTypes.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Module/DestroyEnvironmentUpdate.h"
#include "GameLogic/Module/ExtraDieModules.h"
#include "GameLogic/Module/InvisibilityModules.h"
#include "GameLogic/Module/StructureModules.h"
#include "GameLogic/Module/UpgradeModuleClasses.h"
#include "GameLogic/ObjectFilter.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class ModuleFactory;
class Object;

class OneRingPenaltyUpdateModuleData : public ModuleData
{
public:
	std::string m_specialObjectName;
	std::uint32_t m_ringTimeBeforeSpawning = 0;
	std::uint32_t m_timeSpentRoamingAround = 0;
	std::uint32_t m_timeRingPowerSuppressed = 0;
	float m_startingDistanceFromMe = 0.0f;
	std::uint32_t m_timeFrozenFromPenalty = 0; // parsed into +0x1C (RW 0x0089D41B / BFME2 RVA 0x00499C6C startPenalty and update never read it in either retail binary)
	std::string m_discoveredSound;
	static void buildFieldParse(MultiIniFieldParse &p);
};

// Both retail game.dat files were inspected: BFME2 0x00499E98 / RW 0x0089D647 update and
// BFME2 0x0049995A / RW 0x0089D109 xfer. The matching constructors and die callback were also
// checked in each binary; their pair is not cited because the function map has no verified row.
class OneRingPenaltyUpdate : public UpdateModule, public DieModuleInterface
{
public:
	OBFME_MODULE_XFER(OneRingPenaltyUpdate)
	OneRingPenaltyUpdate(Thing *thing, const OneRingPenaltyUpdateModuleData *data);
	DieModuleInterface *getDie() override { return this; }
	UpdateSleepTime update() override;
	void onDie(const DieModuleInterface::Event &event) override;
	void crc(StateHasher &hasher) const override;
	static void registerClass(ModuleFactory &modules);
	ObjectID specialObject() const { return m_specialObject; }
	std::uint32_t ringActiveFrame() const { return m_ringActiveFrame; }
	std::uint32_t penaltyStartFrame() const { return m_penaltyStartFrame; }

private:
	void spawnSpecialObject();
	void updateSpecialObject();
	void startPenalty();
	void endPenalty();
	void killSpecialObject();
	const OneRingPenaltyUpdateModuleData *m_data;
	ObjectID m_specialObject = INVALID_ID;
	std::uint32_t m_ringActiveFrame = 0;
	float m_roamAngle = 0.0f;
	std::uint32_t m_penaltyStartFrame = 0;
};

// BFME2 0x004C1EC7 / RW 0x008C6076 constructor; BFME2 0x004C1F71 / RW 0x008C6125 attemptDamage.
class OathbreakerBody : public ActiveBody
{
public:
	OBFME_MODULE_XFER(OathbreakerBody)
	OathbreakerBody(Thing *thing, const ActiveBodyModuleData *data) : ActiveBody(thing, data) {}
	void attemptDamage(DamageInfo &info) override;
	static void registerClass(ModuleFactory &modules);
};

class FreeLifeBodyModuleData : public RespawnBodyModuleData
{
public:
	float m_freeLifeHealthPercent = 0.0f;
	std::uint32_t m_freeLifeTime = 0;
	bool m_freeLifeInvincible = false;
	int m_freeLifeAnimCondition = -1;
	std::uint32_t m_freeLifeAnimFrames = 0;
	std::uint32_t m_freeLifeTriggerFrames = 0;
	std::string m_freeLifePrerequisiteUpgrade;
	static void buildFieldParse(MultiIniFieldParse &p);
};

// BFME2 0x004C18CA / RW 0x008C5A74 constructor; BFME2 0x004C193C / RW 0x008C5AE6 attemptDamage;
// BFME2 0x004C19DC / RW 0x008C5B86 health hook; BFME2 0x004C1974 / RW 0x008C5B1E xfer.
class FreeLifeBody : public RespawnBody
{
public:
	OBFME_MODULE_XFER(FreeLifeBody)
	FreeLifeBody(Thing *thing, const FreeLifeBodyModuleData *data);
	void attemptDamage(DamageInfo &info) override;
	void internalChangeHealth(float delta) override;
	void crc(StateHasher &hasher) const override;
	static void registerClass(ModuleFactory &modules);
	bool hasUsedFreeLife() const { return m_hasUsedFreeLife; }
	std::uint32_t lastFreeLifeFrame() const { return m_lastFreeLifeFrame; }

private:
	const FreeLifeBodyModuleData *m_data;
	bool m_ignoreDamageWithModelCondition = false;
	float m_freeLifeHealthRatio = 0.0f;
	bool m_hasUsedFreeLife = false;
	std::uint32_t m_lastFreeLifeFrame = 0xFFFFFFFFu;
	std::uint32_t m_freeLifeCooldownFrames = 0;
};

class RainOfFireUpdateModuleData : public ModuleData
{
public:
	std::uint32_t m_startRainTime = 150;
	std::uint32_t m_darknessFadeTime = 120;
	float m_rainEmitterHeight = 100.0f;
	float m_darknessLevel = 0.25f;
	float m_jitterRadius = 0.0f;
	float m_dpsMin = 1.0f;
	float m_dpsMax = 1.0f;
	float m_dpsRampupTime = 0.0f;
	Coord2D m_rainOffset{};
	static void buildFieldParse(MultiIniFieldParse &p);
};

// BFME2 0x004AC0A8 / RW 0x008AF712 constructor; BFME2 entry 0x004AC296 / RW 0x008AF912 update;
// BFME2 0x004AC1CB / RW 0x008AF835 xfer. Strike placement is reported as an explicit stop because
// retail reads TheTacticalView from simulation; OpenBFME simulation cannot read render state.
class RainOfFireUpdate : public UpdateModule, public RainOfFireUpdateInterface
{
public:
	OBFME_MODULE_XFER(RainOfFireUpdate)
	RainOfFireUpdate(Thing *thing, const RainOfFireUpdateModuleData *data);
	UpdateSleepTime update() override;
	void setScale(float scale) override;
	void addScale(float delta) override;
	void crc(StateHasher &hasher) const override;
	static void registerClass(ModuleFactory &modules);
	float intensity() const { return m_intensity; }
	float darkness() const { return m_darkness; }
	float lightScale() const;
	float rampup() const { return m_rampup; }
	float pendingDrops() const { return m_pendingDrops; }
	static std::vector<std::string> stopLines();

private:
	void setDarkness(float level);
	const RainOfFireUpdateModuleData *m_data;
	std::uint32_t m_startFrame = UPDATE_SLEEP_FOREVER;
	float m_darkness = 0.0f;
	float m_intensity = 1.0f;
	float m_pendingDrops = 0.0f;
	float m_rampup = 0.0f;
};

class BroadcastStealthUpdateModuleData : public UpgradeModuleData
{
public:
	KindOfMaskType m_allowKindOf{};
	float m_radius = 100.0f;
	int m_delayBetweenUpdates = 0;
	std::uint32_t m_persistantConditions = 0;
	static void buildFieldParse(MultiIniFieldParse &p);
};

// BFME2 0x004A342E / RW 0x008A6AA7 constructor; BFME2 0x004A35C9 / RW 0x008A6C42 update;
// BFME2 0x004A3752 / RW 0x008A6DCB xfer; clear overrides at BFME2 0x004A33EE / RW 0x008A6A67.
class BroadcastStealthUpdate : public UpdateModule, public UpgradeMux
{
public:
	OBFME_MODULE_XFER(BroadcastStealthUpdate)
	BroadcastStealthUpdate(Thing *thing, const BroadcastStealthUpdateModuleData *data);
	~BroadcastStealthUpdate() override;
	UpgradeMux *getUpgrade() override { return this; }
	UpdateSleepTime update() override;
	void onDelete() override;
	void crc(StateHasher &hasher) const override;
	static void registerClass(ModuleFactory &modules);
	const std::vector<ObjectID> &stealthedObjects() const { return m_stealthedObjects; }

protected:
	void upgradeImplementation() override;
	void processUpgradeRemoval() override;

private:
	void clearStealthOverrides();
	void applyStealthOverride(Object &obj);
	const BroadcastStealthUpdateModuleData *m_data;
	std::vector<ObjectID> m_stealthedObjects;
};

struct SpawnerModelConditionTrigger
{
	std::string unit;
	std::string fx;
	std::array<std::uint32_t, 19> newModelCondition{};
	std::array<std::uint32_t, 19> spawnerModelCondition{};
};

class SpawnedModelConditionCreateModuleData : public ModuleData
{
public:
	std::vector<SpawnerModelConditionTrigger> m_spawnerTriggers;
	static void buildFieldParse(MultiIniFieldParse &p);
	static void parseSpawnerTrigger(INI *ini, void *instance, void *store, const void *userData);
};

// BFME2 0x00250A1F / RW 0x006507B9 constructor; BFME2 0x003A45D2 / RW 0x007A7960 applies a trigger;
// BFME2 0x003A47F3 / RW 0x007A7B81 parses SpawnerTrigger.
class SpawnedModelConditionCreate : public BehaviorModule, public CreateModuleInterface
{
public:
	OBFME_MODULE_XFER(SpawnedModelConditionCreate)
	SpawnedModelConditionCreate(Thing *thing, const SpawnedModelConditionCreateModuleData *data);
	CreateModuleInterface *getCreate() override { return this; }
	void onCreate() override {}
	void onBuildComplete() override {}
	void applySpawnerTrigger(const Object *spawner);
	static void registerClass(ModuleFactory &modules);
};

class EldestKindofCheckData
{
public:
	EldestKindofCheckData();
	ObjectFilter m_objectFilter;
};

class EldestKindofCheck
{
public:
	std::uint32_t creationFrame() const { return m_creationFrame; }

protected:
	explicit EldestKindofCheck(std::uint32_t creationFrame) : m_creationFrame(creationFrame) {}
	bool isEldest(const Object &self, const EldestKindofCheckData &data, const char *moduleClassName) const;
	void xferCreationFrame(Xfer &x);
	std::uint32_t m_creationFrame;
};

class CreateObjectDieIfEldestKindofModuleData : public CreateObjectDieModuleData, public EldestKindofCheckData
{
public:
	static void buildFieldParse(MultiIniFieldParse &p);
};

// Both binaries were inspected for the class constructor, die callback and eldership predicate.
// BFME2 0x00485D11 / RW 0x00888F8F die;
// BFME2 0x00485BD4 / RW 0x00888E52 xfer; BFME2 0x00485C19 / RW 0x00888E97 eldest check.
class CreateObjectDieIfEldestKindof : public CreateObjectDie, public EldestKindofCheck
{
public:
	OBFME_MODULE_XFER(CreateObjectDieIfEldestKindof)
	CreateObjectDieIfEldestKindof(Thing *thing, const CreateObjectDieIfEldestKindofModuleData *data);
	void onDie(const DieModuleInterface::Event &event) override;
	void crc(StateHasher &hasher) const override;
	static void registerClass(ModuleFactory &modules);
};

class StatusBitsUpgradeIfEldestKindofModuleData : public StatusBitsUpgradeModuleData, public EldestKindofCheckData
{
public:
	static void buildFieldParse(MultiIniFieldParse &p);
};

// BFME2 0x004B4A32 / RW 0x008B8BC0 constructor; BFME2 0x004B4B7C / RW 0x008B8CFD xfer.
class StatusBitsUpgradeIfEldestKindof : public StatusBitsUpgrade, public EldestKindofCheck
{
public:
	OBFME_MODULE_XFER(StatusBitsUpgradeIfEldestKindof)
	StatusBitsUpgradeIfEldestKindof(Thing *thing, const StatusBitsUpgradeIfEldestKindofModuleData *data);
	bool wouldUpgrade(const UpgradeMaskType &mask) const override;
	void crc(StateHasher &hasher) const override;
	static void registerClass(ModuleFactory &modules);
};

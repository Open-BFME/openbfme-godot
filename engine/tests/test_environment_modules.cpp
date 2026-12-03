// OpenBFME. GPL-3.0.
// DestroyEnvironmentUpdate + RainOfFireUpdate tests (both editions; RW 0x8AFEB5 / 0x8AF7F7, BFME2 0x4AC84B / 0x4AC18D).
#include "doctest.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/SnapshotXfer.h"
#include "CombatTestUtil.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/Module/DestroyEnvironmentUpdate.h"
#include "GameLogic/Module/RainOfFireUpdate.h"
#include "GameLogic/Object/Object.h"

namespace
{
const char kEnvIni[] =
	"Object TestRainOfFire\n"
	"  KindOf = ENVIRONMENT INERT IMMOBILE\n"
	"  Behavior = RainOfFireUpdate RainTag\n"
	"    StartRainTime = 200\n"
	"    DarknessFadeTime = 1000\n"
	"    DarknessLevel = 0.5\n"
	"    DPSMin = 10.0\n"
	"    DPSMax = 50.0\n"
	"    DPSRampupTime = 2000\n"
	"  End\n"
	"End\n"
	"Object TestDestroyEnv\n"
	"  KindOf = INERT IMMOBILE\n"
	"  Behavior = DestroyEnvironmentUpdate DestroyTag\n"
	"    StartTime = 200\n"
	"    DestructionTime = 400\n"
	"  End\n"
	"End\n";
} // namespace

TEST_CASE("modgap2 environment: DestroyEnvironmentUpdate drives RainOfFireUpdate via slot31 and round-trips xfer in both editions")
{
	for (GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 })
	{
		combattest::CombatWorld w(kEnvIni);
		w.logic->setEdition(edition);
		CAPTURE(gameEditionName(edition));

		Object *rainObj = w.unit("TestRainOfFire", 'A', 200.0f, 200.0f);
		Object *destroyObj = w.unit("TestDestroyEnv", 'A', 200.0f, 200.0f);
		REQUIRE(rainObj != nullptr);
		REQUIRE(destroyObj != nullptr);

		auto *rain = dynamic_cast<RainOfFireUpdate *>(rainObj->findModule("RainOfFireUpdate"));
		auto *destroy = dynamic_cast<DestroyEnvironmentUpdate *>(destroyObj->findModule("DestroyEnvironmentUpdate"));
		REQUIRE(rain != nullptr);
		REQUIRE(destroy != nullptr);
		CHECK(rain->slot31() == rain);

		rain->setDarkness(1.0f);
		CHECK(rain->darkness() == 1.0f);

		// xfer round-trip for both modules
		XferSave s1;
		rain->xfer(s1);
		REQUIRE(!s1.data().empty());
		XferLoad l1(s1.data());
		rain->xfer(l1);
		CHECK(rain->darkness() == 1.0f);

		XferSave s2;
		destroy->xfer(s2);
		REQUIRE(!s2.data().empty());
		XferLoad l2(s2.data());
		destroy->xfer(l2);

		const ObjectID rainId = rainObj->getID();
		// Advance past StartTime (1 frame) + DestructionTime (2 frames)
		w.frames(5);
		CHECK(w.logic->findObjectByID(rainId) == nullptr);
	}
}

TEST_CASE("EnvironmentModules xfer legacy v1: loads real UnportedUpdateModule payloads and rejects v3")
{
	combattest::CombatWorld w(kEnvIni);
	Object *rainObj = w.unit("TestRainOfFire", 'A', 200.0f, 200.0f);
	Object *destroyObj = w.unit("TestDestroyEnv", 'A', 200.0f, 200.0f);
	REQUIRE(rainObj != nullptr);
	REQUIRE(destroyObj != nullptr);
	auto *rain = dynamic_cast<RainOfFireUpdate *>(rainObj->findModule("RainOfFireUpdate"));
	auto *destroy = dynamic_cast<DestroyEnvironmentUpdate *>(destroyObj->findModule("DestroyEnvironmentUpdate"));
	REQUIRE(rain != nullptr);
	REQUIRE(destroy != nullptr);

	UnportedUpdateModule leg(rainObj, nullptr, MODULEINTERFACE_UPDATE);
	leg.update();
	XferSave v1;
	leg.xfer(v1);
	REQUIRE(!v1.data().empty());
	CHECK(v1.data().front() == 1);

	XferLoad l1(v1.data());
	rain->xfer(l1);
	CHECK(l1.atEnd());
	CHECK(rain->darkness() == 0.0f);

	XferSave rainV2;
	rain->xfer(rainV2);
	std::vector<std::uint8_t> badRain = rainV2.data();
	REQUIRE(!badRain.empty());
	CHECK(badRain.front() == 2);
	badRain.front() = 3;
	XferLoad badRainLoad(badRain);
	CHECK_THROWS_AS(rain->xfer(badRainLoad), XferException);

	XferLoad l2(v1.data());
	destroy->xfer(l2);
	CHECK(l2.atEnd());

	XferSave destroyV2;
	destroy->xfer(destroyV2);
	std::vector<std::uint8_t> badDestroy = destroyV2.data();
	REQUIRE(!badDestroy.empty());
	CHECK(badDestroy.front() == 2);
	badDestroy.front() = 3;
	XferLoad badDestroyLoad(badDestroy);
	CHECK_THROWS_AS(destroy->xfer(badDestroyLoad), XferException);
}

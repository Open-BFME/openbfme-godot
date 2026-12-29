// GiveUpgradeUpdate, both editions: delivery RW 0x8A01B2; BFME2's update
// is Rva 0x49C93F (GiveUpgradeUpdate.cpp). The carrier supplies its own upgrade.
#include "doctest.h"
#include "CombatTestUtil.h"
#include "Common/SpecialPower.h"
#include "Common/Upgrade.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/GiveUpgradeUpdate.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Module/SpecialAbilityModules.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/PartitionManager.h"

namespace {
const char kObjects[] =
    "SpecialPower TestGiveUpgradePower\n Enum = SPECIAL_GIVE_UPGRADE\n ReloadTime = 30000\nEnd\n"
    "Object TestUpgradeCarrier\n KindOf = INFANTRY SELECTABLE\n"
    " Body = ActiveBody BodyTag\n MaxHealth = 100\n End\n"
    " Behavior = AIUpdateInterface AITag\n End\n"
    " Behavior = SpecialPowerModule PowerTag\n SpecialPowerTemplate = TestGiveUpgradePower\n UpdateModuleStartsAttack = Yes\n End\n"
    " Behavior = GiveUpgradeUpdate GiveTag\n SpecialPowerTemplate = TestGiveUpgradePower\n StartAbilityRange = 100\n"
    " IgnoreFacingCheck = Yes\n ApproachRequiresLOS = No\n UnpackTime = 200\n PreparationTime = 200\n PackTime = 200\n DeliverUpgrade = No\n End\nEnd\n"
    "Object TestUpgradeRecipient\n KindOf = INFANTRY SELECTABLE\n"
    " Body = ActiveBody BodyTag\n MaxHealth = 100\n End\n"
    " Behavior = AIUpdateInterface AITag\n End\n"
    " Behavior = StatusBitsUpgrade UpgradeTag\n TriggeredBy = Upgrade_Barracks2\n End\nEnd\n"
    "Object TestUpgradeHorde\n KindOf = HORDE SELECTABLE\n"
    " Body = ActiveBody BodyTag\n MaxHealth = 100\n End\n"
    " Behavior = HordeContain ContainTag\n Slots = 2\n End\n"
    " Behavior = StatusBitsUpgrade UpgradeTag\n TriggeredBy = Upgrade_Barracks2\n End\nEnd\n";

struct GiveWorld : combattest::CombatWorld {
    SpecialPowerStore powers;
    SpecialPowerStore *previous = TheSpecialPowerStore;
    explicit GiveWorld(bool automatic = false) {
        TheSpecialPowerStore = &powers;
        w.fx.env.blocks.registerBlock("SpecialPower", [](INI *ini) { SpecialPowerStore::parseSpecialPowerDefinitionGlobal(ini); });
        std::string objects = kObjects;
        if (automatic) {
            const size_t p = objects.find("DeliverUpgrade = No");
            REQUIRE(p != std::string::npos);
            objects.replace(p, std::string("DeliverUpgrade = No").size(), "DeliverUpgrade = Yes");
        }
        const std::string error = w.load(objects);
        REQUIRE_MESSAGE(error.empty(), error);
    }
    ~GiveWorld() { TheSpecialPowerStore = previous; }
};
}

TEST_CASE("modgap2 give upgrade: the carrier delivers its upgrade to a valid target")
{
    for (GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 }) {
        GiveWorld w;
        w.logic->setEdition(edition);
        CAPTURE(gameEditionName(edition));
        Object *carrier = w.unit("TestUpgradeCarrier", 'A', 300, 300);
        Object *recipient = w.unit("TestUpgradeRecipient", 'A', 305, 300);
        REQUIRE(carrier);
        REQUIRE(recipient);
        const UpgradeTemplate *upgrade = TheUpgradeCenter->findUpgrade("Upgrade_Barracks2");
        REQUIRE(upgrade);
        carrier->giveUpgrade(upgrade);
        REQUIRE(carrier->hasUpgrade(upgrade));
        REQUIRE(recipient->affectedByUpgrade(upgrade));
        auto *ability = dynamic_cast<SpecialAbilityUpdate *>(carrier->findModule("GiveUpgradeUpdate"));
        REQUIRE(ability);
        ability->initiateIntentToDoSpecialPower(ability->abilityData()->m_specialPowerTemplate, recipient, nullptr, 0, 0);
        w.frames(20);
        CHECK(recipient->hasUpgrade(upgrade));
        bool stopped = false;
        for (const auto &line : w.logic->report().stops) stopped = stopped || line == GiveUpgradeUpdate::stopLine();
        CHECK_FALSE(stopped); // PORT-199: the ordinary target path is ported, no S-6011 line
        const ObjectID carrierId = carrier->getID();
        w.frames(50);
        CHECK(w.logic->findObjectByID(carrierId) == nullptr);
    }
}

TEST_CASE("modgap2 give upgrade: automatic delivery chooses the nearest eligible ally")
{
    for (GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 }) {
        GiveWorld w(true);
        w.logic->setEdition(edition);
        CAPTURE(gameEditionName(edition));
        Object *carrier = w.unit("TestUpgradeCarrier", 'A', 300, 300);
        Object *near = w.unit("TestUpgradeRecipient", 'A', 305, 300);
        Object *far = w.unit("TestUpgradeRecipient", 'A', 350, 300);
        Object *enemy = w.unit("TestUpgradeRecipient", 'B', 302, 300);
        REQUIRE(carrier);
        REQUIRE(near);
        REQUIRE(far);
        REQUIRE(enemy);
        const UpgradeTemplate *upgrade = TheUpgradeCenter->findUpgrade("Upgrade_Barracks2");
        REQUIRE(upgrade);
        carrier->giveUpgrade(upgrade);
        w.logic->partition().update();
        // the search belongs to an ordered ability (RW 0x8A006C, the approach): an order without a target picks the nearest ally
        auto *ability = dynamic_cast<SpecialAbilityUpdate *>(carrier->findModule("GiveUpgradeUpdate"));
        REQUIRE(ability);
        ability->initiateIntentToDoSpecialPower(ability->abilityData()->m_specialPowerTemplate, nullptr, nullptr, 0, 0);
        w.frames(20);
        CHECK(near->hasUpgrade(upgrade));
        CHECK_FALSE(far->hasUpgrade(upgrade));
        CHECK_FALSE(enemy->hasUpgrade(upgrade));
        CHECK_FALSE(near->testStatus(0x42));
    }
}

// Issue #676: Blue Mountains' two DwarvenPorters carry only the difficulty bonus their computer owner gave them. Nothing orders their ability, so in
// retail they never search: the constructor clears the search flag (RW 0x89FB64 / BFME2 0x49C3E1), slot 5 onObjectCreated is the empty RW 0x63F3BF
// (BFME2 0xB3FD0), and the flag's one store of 1 (RW 0x89FEF4) is in the search the approach runs.
TEST_CASE("modgap2 give upgrade: a carrier nobody orders keeps its upgrade and stays in the world")
{
    for (GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 }) {
        GiveWorld w(true);
        w.logic->setEdition(edition);
        CAPTURE(gameEditionName(edition));
        Object *carrier = w.unit("TestUpgradeCarrier", 'A', 300, 300);
        Object *ally = w.unit("TestUpgradeRecipient", 'A', 305, 300);
        REQUIRE(carrier);
        REQUIRE(ally);
        const UpgradeTemplate *upgrade = TheUpgradeCenter->findUpgrade("Upgrade_Barracks2");
        REQUIRE(upgrade);
        carrier->giveUpgrade(upgrade);
        REQUIRE(ally->affectedByUpgrade(upgrade));
        auto *give = dynamic_cast<GiveUpgradeUpdate *>(carrier->findModule("GiveUpgradeUpdate"));
        REQUIRE(give);
        CHECK_FALSE(give->isSearching());
        w.logic->partition().update();
        const ObjectID carrierId = carrier->getID();
        w.frames(100);
        REQUIRE(w.logic->findObjectByID(carrierId) == carrier);
        CHECK_FALSE(give->isSearching());
        CHECK_FALSE(give->isFading());
        CHECK(carrier->hasUpgrade(upgrade));
        CHECK_FALSE(ally->hasUpgrade(upgrade));
    }
}

TEST_CASE("modgap2 give upgrade: linked recipient reports unsupported provider")
{
    for (GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 }) {
        GiveWorld w;
        w.logic->setEdition(edition);
        CAPTURE(gameEditionName(edition));
        Object *carrier = w.unit("TestUpgradeCarrier", 'A', 300, 300);
        Object *recipient = w.unit("TestUpgradeRecipient", 'A', 305, 300);
        Object *horde = w.unit("TestUpgradeHorde", 'A', 320, 300);
        REQUIRE(carrier);
        REQUIRE(recipient);
        REQUIRE(horde);
        recipient->setProducer(horde);
        const UpgradeTemplate *upgrade = TheUpgradeCenter->findUpgrade("Upgrade_Barracks2");
        REQUIRE(upgrade);
        carrier->giveUpgrade(upgrade);
        auto *ability = dynamic_cast<SpecialAbilityUpdate *>(carrier->findModule("GiveUpgradeUpdate"));
        REQUIRE(ability);
        ability->initiateIntentToDoSpecialPower(ability->abilityData()->m_specialPowerTemplate, recipient, nullptr, 0, 0);
        w.frames(20);
        CHECK_FALSE(recipient->hasUpgrade(upgrade));
        bool stopped = false;
        for (const auto &line : w.logic->report().stops) stopped = stopped || line == GiveUpgradeUpdate::stopLine();
        CHECK_FALSE(stopped); // PORT-199: the producer-linked path is ported (the upgrade goes to the producer's horde), no S-6011 line
    }
}

TEST_CASE("modgap2 give upgrade: a horde receives the upgrade and passes it to eligible members")
{
    for (GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 }) {
        GiveWorld w;
        w.logic->setEdition(edition);
        CAPTURE(gameEditionName(edition));
        Object *carrier = w.unit("TestUpgradeCarrier", 'A', 300, 300);
        Object *horde = w.unit("TestUpgradeHorde", 'A', 305, 300);
        Object *member = w.unit("TestUpgradeRecipient", 'A', 310, 300);
        REQUIRE(carrier);
        REQUIRE(horde);
        REQUIRE(member);
        REQUIRE(horde->getContain());
        REQUIRE(horde->getContain()->addToContain(member));
        const UpgradeTemplate *upgrade = TheUpgradeCenter->findUpgrade("Upgrade_Barracks2");
        REQUIRE(upgrade);
        REQUIRE(horde->affectedByUpgrade(upgrade));
        carrier->giveUpgrade(upgrade);
        auto *ability = dynamic_cast<SpecialAbilityUpdate *>(carrier->findModule("GiveUpgradeUpdate"));
        REQUIRE(ability);
        ability->initiateIntentToDoSpecialPower(ability->abilityData()->m_specialPowerTemplate, horde, nullptr, 0, 0);
        w.frames(20);
        CHECK(horde->hasUpgrade(upgrade));
        CHECK(member->hasUpgrade(upgrade));
    }
}

TEST_CASE("modgap2 give upgrade xfer: v3 round-trip, v2 stray search dropped, v1 UnportedUpdateModule compatibility, and v4 rejection")
{
    GiveWorld w;
    Object *carrier = w.unit("TestUpgradeCarrier", 'A', 300, 300);
    Object *recipient = w.unit("TestUpgradeRecipient", 'A', 305, 300);
    REQUIRE(carrier);
    REQUIRE(recipient);
    const UpgradeTemplate *upgrade = TheUpgradeCenter->findUpgrade("Upgrade_Barracks2");
    REQUIRE(upgrade);
    carrier->giveUpgrade(upgrade);
    auto *give = dynamic_cast<GiveUpgradeUpdate *>(carrier->findModule("GiveUpgradeUpdate"));
    REQUIRE(give);
    give->initiateIntentToDoSpecialPower(give->abilityData()->m_specialPowerTemplate, recipient, nullptr, 0, 0);
    w.frames(1);
    REQUIRE(give->isActive());

    // v3 round-trip and version 4 rejection
    XferSave v3Save;
    give->xfer(v3Save);
    REQUIRE(!v3Save.data().empty());
    CHECK(v3Save.data().front() == 3);
    {
        XferLoad v3Load(v3Save.data());
        give->xfer(v3Load);
        CHECK(v3Load.atEnd());
        CHECK(give->isActive());
    }
    {
        std::vector<std::uint8_t> badVer = v3Save.data();
        badVer.front() = 4;
        XferLoad badLoad(badVer);
        CHECK_THROWS_AS(give->xfer(badLoad), XferException);
    }

    // a version 2 save of a porter that searched from its creation (no active ability): the search is dropped; the same bytes as version 3 keep it
    {
        Object *idle = w.unit("TestUpgradeCarrier", 'A', 400, 400);
        REQUIRE(idle);
        auto *idleGive = dynamic_cast<GiveUpgradeUpdate *>(idle->findModule("GiveUpgradeUpdate"));
        REQUIRE(idleGive);
        XferSave idleSave;
        idleGive->xfer(idleSave);
        std::vector<std::uint8_t> bytes = idleSave.data();
        REQUIRE(bytes.back() == 0); // m_searching is the last field
        bytes.back() = 1;
        XferLoad kept(bytes);
        idleGive->xfer(kept);
        CHECK(idleGive->isSearching());
        bytes.front() = 2;
        XferLoad dropped(bytes);
        idleGive->xfer(dropped);
        CHECK(dropped.atEnd());
        CHECK_FALSE(idleGive->isActive());
        CHECK_FALSE(idleGive->isSearching());
        // the scheduler's block loads after the objects and wakes the module once more: the porter's AI gets no order from it, and the module sleeps
        AIUpdateInterface *ai = idle->getAIUpdateInterface();
        REQUIRE(ai);
        ai->aiIdle(CMD_FROM_PLAYER);
        REQUIRE(ai->lastCommandSource() == CMD_FROM_PLAYER);
        XferLoad again(bytes);
        idleGive->xfer(again);
        CHECK(idleGive->update() == UPDATE_SLEEP_FOREVER);
        CHECK(ai->lastCommandSource() == CMD_FROM_PLAYER); // no idle order from the module (CMD_FROM_AI)
    }

    // Real v1 legacy payload produced by UnportedUpdateModule (version 1 + UpdateModule + m_calls)
    UnportedUpdateModule legacy(carrier, nullptr, 1);
    legacy.update();
    XferSave v1Save;
    legacy.xfer(v1Save);
    REQUIRE(!v1Save.data().empty());
    CHECK(v1Save.data().front() == 1);

    XferLoad v1Load(v1Save.data());
    give->xfer(v1Load);
    CHECK(v1Load.atEnd());
    CHECK_FALSE(give->isActive());
    CHECK(give->packingState() == 0);
    CHECK(give->triggerCount() == 0);
    CHECK(give->abilitiesTriggered() == 0u);
    CHECK_FALSE(give->isFading());
    CHECK_FALSE(give->isSearching());
    CHECK(give->opacity() == 1.0f);
}

// OpenBFME. GPL-3.0. The command buttons' own voices and the image a toggle button shows (RotWK processCommandUI RW 0x9407AE .. 0x940862, CommandButton RW 0x75D22E,
// the voice picker's cases RW 0x8DFAE9 / 0x8DFDB6 / 0x8DFE14). The retail cases SKIP loudly without the installs.
#include "HudTestUtil.h"
#include "LogicTestUtil.h"

#include "GameClient/ControlBar.h"
#include "GameClient/ControlBarCommands.h"
#include "GameClient/InGameHud.h"
#include "GameClient/UnitVoiceResponse.h"
#include "GameLogic/Module/HeroAbilityModules.h"
#include "GameLogic/Module/StancesBehavior.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"

#include <memory>
#include <set>
#include <string>
#include <vector>

using namespace hudtest;

namespace
{
struct Sink : UnitVoiceResponse::Sink
{
	std::set<std::string> known{ "On", "Off" };
	std::vector<std::string> sounds, eva;
	bool soundExists(const std::string &name) override { return known.count(name) != 0; }
	void playSound(const std::string &name, ObjectID, int) override { sounds.push_back(name); }
	void reportEva(const std::string &name, const Coord3D *) override { eva.push_back(name); }
};

struct Heard
{
	int event;
	std::string button;
	int index;
	bool operator==(const Heard &o) const { return event == o.event && button == o.button && index == o.index; }
};
std::ostream &operator<<(std::ostream &s, const Heard &h) { return s << h.event << " " << h.button << " " << h.index; }

struct HudRig
{
	Rig rig;
	RecordingShellServices services;
	std::unique_ptr<InGameHud> hud;
	explicit HudRig(SharedWorld &s) : rig(s)
	{
		InGameHud::Config cfg{ *rig.game, *s.world, *s.mount->fs, services, rig.view, s.mouse, s.meta, nullptr };
		hud = std::make_unique<InGameHud>(cfg);
		std::string error;
		REQUIRE_MESSAGE(hud->boot(&error), error);
		hud->setWindowSize(1024, 768);
		rig.view.setScreen(1024, 768);
	}
	~HudRig() { hud.reset(); }
	void frames(int n)
	{
		for (int i = 0; i < n; ++i)
		{
			hud->update(0.033);
			rig.game->advance(0.033);
		}
	}
	// the selection of the HUD and of the logic (the group message the selection translator would send)
	void select(Object *o)
	{
		hud->input().ui().deselectAll();
		frames(2);
		hud->input().ui().selectObject(o->getID());
		GameMessage m(MSG_CREATE_SELECTED_GROUP, rig.local->getPlayerIndex());
		m.appendBooleanArgument(true);
		m.appendObjectIDArgument(o->getID());
		rig.game->commands().append(m); // as InGameHud::send does
		frames(20);
	}
	void press(const MetaMapRec &rec)
	{
		int mods = 0;
		mods |= (rec.modState & MOD_CTRL) ? KEY_STATE_LCONTROL : 0;
		mods |= (rec.modState & MOD_SHIFT) ? KEY_STATE_LSHIFT : 0;
		mods |= (rec.modState & MOD_ALT) ? KEY_STATE_LALT : 0;
		// the modifier's own key comes first, as on a keyboard (a modifier-only CommandMap record takes the change of the modifier state)
		const int modKey = (rec.modState & MOD_CTRL) ? KEY_LCTRL : ((rec.modState & MOD_SHIFT) ? KEY_LSHIFT : ((rec.modState & MOD_ALT) ? KEY_LALT : KEY_NONE));
		if (modKey != KEY_NONE)
		{
			hud->key(modKey, KEY_STATE_DOWN | mods);
			frames(2);
		}
		hud->key(rec.key, KEY_STATE_DOWN | mods);
		frames(2);
		hud->key(rec.key, KEY_STATE_UP | mods);
		frames(2);
		if (modKey != KEY_NONE)
		{
			hud->key(modKey, KEY_STATE_UP);
		}
		frames(4);
	}
	const ControlBarButton *arcButton(int command)
	{
		for (const ControlBarButton &b : hud->controlBar().palantirButtons())
		{
			if (b.button && b.button->m_command == command)
			{
				return &b;
			}
		}
		return nullptr;
	}
};

struct BarRig
{
	hudtest::Rig rig;
	ControlBar bar;
	std::vector<Heard> heard;
	std::vector<std::string> sounds; // the button's sound at the index it was pressed with
	BarRig() : rig(hudtest::shared()), bar(rig.input->context())
	{
		rig.input->context().commands = &hudtest::shared().world->commands();
		bar.setButtonVoiceHandler([this](int event, const CommandButton &b, int index) {
			heard.push_back({ event, b.m_name, index });
			const auto &list = event == UnitVoiceResponse::VOICE_EVENT_BUTTON_PRESS ? b.m_unitSpecificSound
				: event == UnitVoiceResponse::VOICE_EVENT_AUTO_ABILITY_ON            ? b.m_setAutoAbilityUnitSound
																					  : b.m_unsetAutoAbilityUnitSound;
			sounds.push_back((size_t)index < list.size() ? list[(size_t)index] : std::string());
		});
	}
	Object *make(const char *name)
	{
		const Coord3D c = rig.freeSpot(2400.0f, 1800.0f, 250.0f);
		return rig.make(name, c.x, c.y);
	}
	void select(const std::vector<Object *> &objects)
	{
		rig.input->ui().deselectAll(true);
		for (Object *o : objects)
		{
			rig.input->ui().selectObject(o->getID());
		}
		rig.input->update();
		bar.update();
	}
	const ControlBarButton *button(GUICommandType command)
	{
		bar.update();
		for (const auto *list : { &bar.palantirButtons(), &bar.sideButtons(), &bar.offBarButtons() })
		{
			for (const auto &b : *list)
			{
				if (b.button && b.button->m_command == command)
				{
					return &b;
				}
			}
		}
		return nullptr;
	}
	void press(GUICommandType command)
	{
		const ControlBarButton *b = button(command);
		REQUIRE(b);
		REQUIRE(bar.pressButton(b->slot, b->inPalantir));
		rig.input->update();
		rig.frame(20);
		bar.update();
	}
};

constexpr int kPress = UnitVoiceResponse::VOICE_EVENT_BUTTON_PRESS, kOn = UnitVoiceResponse::VOICE_EVENT_AUTO_ABILITY_ON, kOff = UnitVoiceResponse::VOICE_EVENT_AUTO_ABILITY_OFF;
} // namespace

TEST_CASE("button voice: a press speaks the button's sound at its current index, the autocast press the Set or Unset sound (RW 0x8DFAE9 / 0x8DFDB6 / 0x8DFE14)")
{
	logictest::LogicWorld f;
	const std::string err = f.w.load("Object Soldier\n  KindOf = INFANTRY SELECTABLE\n  VoiceSelect = Other\nEnd\n", INI_LOAD_OVERWRITE, "button_voice.ini");
	REQUIRE_MESSAGE(err.empty(), err);
	Sink sink;
	UnitVoiceResponse voice(*f.logic, sink);
	voice.setLocalPlayerIndex(f.players.findPlayerWithName("Alice")->getPlayerIndex());
	const ObjectID soldier = f.make("Soldier", f.teamOf("Alice"))->getID(), second = f.make("Soldier", f.teamOf("Alice"))->getID();
	CommandButton b;
	b.m_unitSpecificSound = { "On", "Off", "EVA:Told" };
	b.m_setAutoAbilityUnitSound = { "On" };
	b.m_unsetAutoAbilityUnitSound = { "Off" };
	UnitVoiceResponse::Info info;
	info.button = &b;

	CHECK(voice.pickAndPlay({ soldier, second }, kPress, &info)); // one voice for the whole selection
	info.buttonIndex = 1;
	CHECK(voice.pickAndPlay({ soldier }, kPress, &info));
	CHECK(sink.sounds == std::vector<std::string>{ "On", "Off" });
	info.buttonIndex = 2;
	CHECK(voice.pickAndPlay({ soldier }, kPress, &info));
	CHECK(sink.eva == std::vector<std::string>{ "Told" });
	info.buttonIndex = 3; // past the end of the list
	CHECK_FALSE(voice.pickAndPlay({ soldier }, kPress, &info));
	info.buttonIndex = 0;
	sink.sounds.clear();
	CHECK(voice.pickAndPlay({ soldier }, kOn, &info));
	CHECK(voice.pickAndPlay({ soldier }, kOff, &info));
	CHECK(sink.sounds == std::vector<std::string>{ "On", "Off" });
	CHECK_FALSE(voice.pickAndPlay({}, kPress, &info));     // nobody is selected
	CHECK_FALSE(voice.pickAndPlay({ soldier }, kPress));   // no button
	CHECK(sink.sounds == std::vector<std::string>{ "On", "Off" });
}

TEST_CASE("button voice retail: the shield wall button speaks for the formation it turns to and swaps its image (RW 0x75D290, 0x9407ED)")
{
	if (!hudtest::haveWorld("button voice formation"))
	{
		return;
	}
	BarRig g;
	Object *a = g.make("GondorFighterHorde");
	Object *b = g.make("GondorFighterHorde");
	Object *c = g.make("GondorFighterHorde");
	g.rig.frame(5);
	g.select({ a });
	const ControlBarButton *toggle = g.button(GUI_COMMAND_HORDE_TOGGLE_FORMATION);
	REQUIRE(toggle);
	CHECK(toggle->imageIndex == 0);
	CHECK(toggle->image == "UCSoldier_ShieldWall");
	g.press(GUI_COMMAND_HORDE_TOGGLE_FORMATION);
	toggle = g.button(GUI_COMMAND_HORDE_TOGGLE_FORMATION);
	REQUIRE(toggle);
	CHECK(toggle->imageIndex == 1);
	CHECK(toggle->image == "UCSoldier_ShieldWallOff");
	g.press(GUI_COMMAND_HORDE_TOGGLE_FORMATION);
	CHECK(g.sounds == std::vector<std::string>{ "GondorSoldierVoiceBlockFormationOn", "GondorSoldierVoiceLineFormation" });

	// several hordes: the majority decides, a tie shows the second image (RW 0x94468F: 0 or more)
	g.press(GUI_COMMAND_HORDE_TOGGLE_FORMATION); // a alone stands in the wall now
	g.select({ a, b });
	toggle = g.button(GUI_COMMAND_HORDE_TOGGLE_FORMATION);
	REQUIRE(toggle);
	CHECK(toggle->imageIndex == 1);
	g.select({ a, b, c });
	toggle = g.button(GUI_COMMAND_HORDE_TOGGLE_FORMATION);
	REQUIRE(toggle);
	CHECK(toggle->imageIndex == 0);
}

TEST_CASE("button voice retail: a stance item speaks for the new stance, not the old one (RW 0x96F53C)")
{
	if (!hudtest::haveWorld("button voice stance"))
	{
		return;
	}
	BarRig g;
	Object *horde = g.make("GondorFighterHorde");
	g.rig.frame(5);
	g.select({ horde });
	REQUIRE(g.button(GUI_COMMAND_TOGGLE_STANCE));
	for (int stance : { STANCE_AGGRESSIVE, STANCE_HOLD_GROUND, STANCE_BATTLE })
	{
		REQUIRE(g.bar.pressStanceItem(stance));
	}
	CHECK(g.sounds == std::vector<std::string>{ "Gui_StanceAttack", "Gui_StanceHoldGround", "Gui_StanceBattle" });
}

TEST_CASE("button voice retail: Gimli answers when his axe throw's autocast goes on and says nothing when it goes off (RW 0x9407F5 .. 0x94085D)")
{
	if (!hudtest::haveWorld("button voice autocast"))
	{
		return;
	}
	BarRig g;
	Object *gimli = g.make("DwarvenGimli");
	g.rig.frame(5);
	g.select({ gimli });
	const ControlBarButton *axe = g.button(GUI_COMMAND_FIRE_WEAPON);
	REQUIRE(axe);
	REQUIRE(axe->button->m_name == "Command_GimliAxeThrow");
	const AutoAbilityBehavior *autoAbility = AutoAbilityBehavior::first(*gimli);
	REQUIRE(autoAbility);
	const bool startsOn = autoAbility->isAutoButton(*axe->button);
	for (int i = 0; i < 2; ++i)
	{
		axe = g.button(GUI_COMMAND_FIRE_WEAPON);
		REQUIRE(axe);
		REQUIRE(g.bar.rightPressButton(axe->slot, axe->inPalantir));
		g.rig.input->update();
		g.rig.frame(3);
	}
	CHECK(autoAbility->isAutoButton(*axe->button) == startsOn);
	const Heard on{ kOn, "Command_GimliAxeThrow", 0 }, off{ kOff, "Command_GimliAxeThrow", 0 };
	CHECK(g.heard == (startsOn ? std::vector<Heard>{ off, on } : std::vector<Heard>{ on, off }));
	CHECK(g.sounds == (startsOn ? std::vector<std::string>{ "", "GimliVoiceModeAxeThrow" } : std::vector<std::string>{ "GimliVoiceModeAxeThrow", "" }));
}

TEST_CASE("button voice retail: a press in the game's HUD reaches the voice picker with the selection")
{
	if (!hudtest::haveWorld("button voice hud"))
	{
		return;
	}
	hudtest::SharedWorld &s = hudtest::shared();
	HudRig h(s);
	const Coord3D c = h.rig.freeSpot(2400, 1800, 260.0f);
	Object *horde = h.rig.make("RohanRohirrimHorde", c.x, c.y);
	h.rig.lookAt({ c.x, c.y, 0 });
	h.frames(30);
	h.select(horde);
	const ControlBarButton *toggle = h.arcButton(GUI_COMMAND_TOGGLE_WEAPONSET);
	REQUIRE(toggle);
	REQUIRE(toggle->button->m_unitSpecificSound.size() == 2);
	const std::vector<std::string> list = toggle->button->m_unitSpecificSound;
	for (int i = 0; i < 2; ++i)
	{
		toggle = h.arcButton(GUI_COMMAND_TOGGLE_WEAPONSET);
		REQUIRE(toggle);
		CHECK(toggle->imageIndex == i);
		REQUIRE(h.hud->controlBar().pressButton(toggle->slot, true));
		CHECK(h.hud->voice().last().voice.sound == list[(size_t)i]);
		CHECK(h.hud->voice().last().msgType == kPress);
		h.frames(20);
	}
}

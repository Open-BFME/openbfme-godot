#include "doctest.h"
#include "HudTestUtil.h"

#include "Common/AsciiString.h"
#include "Common/ModelState.h"
#include "GameClient/FXPlayback.h"
#include "GameClient/LiveFX.h"
#include "GameClient/MapObjectRuntime.h"
#include "GameClient/ParticleBoneFollow.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DScriptedModelDraw.h"
#include "GameLogic/Object/PristinePose.h"

TEST_CASE("Retail particle followers begin on the animated jaw before the first follow walk")
{
	if (!hudtest::haveWorld("initial particle pose"))
	{
		return;
	}
	hudtest::SharedWorld &s = hudtest::shared();
	hudtest::Rig rig(s);
	FXPlayback playback(*s.mount->fs, RandomAlgorithm::RotWK_GameDat_LCG);
	CHECK(playback.loadRetailData().empty());
	LiveFX fx(*rig.game, playback);
	const auto context = s.world->enterContext();
	std::string err;
	Object *hero = rig.game->createObject("MordorBalrog", rig.index(), Coord3D{ 1500, 1500, 0 }, 0.0f, &err);
	REQUIRE_MESSAGE(hero, err);
	hero->setModelConditionState(ModelCondition::indexOf("HERO"), true);
	hero->setModelConditionState(ModelCondition::indexOf("SPECIAL_WEAPON_ONE"), true);
	rig.game->advance(0.2);
	fx.flushPending();
	fx.updateAttachedSystems();

	const Drawable *d = rig.game->drawables().findByObject(hero->getID());
	REQUIRE(d != nullptr);
	const auto &draw = *d->entries().at(0).draw;
	REQUIRE(draw.currentModel() != nullptr);
	REQUIRE(draw.currentModel()->Tree != nullptr);
	const int jaw = draw.currentModel()->Tree->Get_Bone_Index("BAT_JAW");
	Matrix3D expected;
	REQUIRE(ParticleBoneFollow::poseBone(draw, d->getInstanceScale(), jaw, expected));
	int found = 0;
	playback.particles().forEachSystem([&](const auto &sys) {
		if (sys.attachedDrawableID() == d->getID() && AsciiStringUtil::lowered(sys.getTemplate().getName()) == "balrogfirebreath")
		{
			++found;
			for (int row = 0; row < 3; ++row)
			{
				for (int col = 0; col < 4; ++col)
				{
					CHECK(sys.localTransform().Row[row][col] == expected.Row[row][col]);
				}
			}
		}
	});
	CHECK(found == 1);
}

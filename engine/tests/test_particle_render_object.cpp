// OpenBFME unit tests: the render objects of DRAWABLE particle systems (RenderObjectDraw, RW 0x964C00). GPL-3.0.

#include "FxTestUtil.h"
#include "RetailTestMount.h"

#include "GameClient/FXPlayback.h"
#include "GameClient/ParticleDraw.h"
#include "GameClient/ParticleRenderObject.h"
#include "Libraries/WWVegas/WW3D2/w3dshadergen.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>

using namespace FXParticleSystem;
using namespace fxtest;

namespace
{
constexpr float kTurn = 0.5f; // radians

std::string drawable(const std::string &name, const std::string &system, const std::string &modules, const std::string &draw = "")
{
	return "FXParticleSystem " + name + "\n  System\n    Priority = ALWAYS_RENDER\n    Type = DRAWABLE\n    Lifetime = 50 50\n    BurstDelay = 100 100\n" + system + "  End\n" +
		kPointOrtho + modules + "  Draw = RenderObjectDraw\n" + draw + "  End\nEnd\n";
}

const std::string kOne = "    ParticleName = Rock.w3d\n    BurstCount = 1 1\n";

std::string turned(const char *rotation)
{
	return "  Update = RenderObjectUpdate\n    StartSizeX = 2 2\n    StartSizeY = 3 3\n    StartSizeZ = 4 4\n    SizeDampingX = 1 1\n    AngleZ = 0.5 0.5\n    Rotation = " +
		std::string(rotation) + "\n  End\n";
}

class ModelSim : public Sim
{
public:
	explicit ModelSim(const std::string &ini) : Sim(ini) { env.models = { "Rock" }; }
};

void checkBasis(const Matrix3D &m, const float (&want)[3][3])
{
	for (int i = 0; i < 3; ++i)
	{
		for (int k = 0; k < 3; ++k)
		{
			INFO("row " << i << " column " << k);
			// tolerance: single precision sine and cosine of the C library
			CHECK(std::fabs(m.Row[i][k] - want[i][k]) <= 1e-5f);
		}
	}
}
} // namespace

TEST_CASE("render object particles: the model is ParticleName without its last four characters (RW 0x5FBBC4)")
{
	CHECK(RenderObjectName("ExRays.w3d") == "ExRays");
	CHECK(RenderObjectName("XXXXModel") == "XXXXM"); // no look at what it cuts off
	CHECK(RenderObjectName(".w3d").empty());
	CHECK(RenderObjectName("").empty());
}

TEST_CASE("render object particles: the animations' clock counts 33 milliseconds a client frame (RW 0x44B911)")
{
	CHECK(RenderObjectClock(0) == 0.0);
	CHECK(RenderObjectClock(1000) == 33.0);
}

TEST_CASE("render object particles: a particle with a model lives under a W3D shader, one without dies as invisible (RW 0x5F44A2)")
{
	const std::string emissive = "    Shader = W3D_EMISSIVE\n    BurstCount = 1 1\n";
	ModelSim sim(drawable("With", emissive + "    ParticleName = Rock.w3d\n", "") + drawable("Without", emissive + "    ParticleName = Nothing.w3d\n", ""));
	const ParticleSystemID with = sim.spawn("With"), without = sim.spawn("Without");
	for (int i = 0; i < 5; ++i)
	{
		sim.step();
	}
	CHECK(sim.particles(with).size() == 1u);
	CHECK(sim.particles(without).empty());
	const std::vector<RenderObjectPlacement> placed = PlaceRenderObjects(*sim.mgr);
	REQUIRE(placed.size() == 1u);
	CHECK(placed[0].system == with);
	CHECK(placed[0].model == "Rock");
	CHECK(placed[0].shader == PARTICLE_SHADER_W3D_EMISSIVE);
	REQUIRE(sim.particles(with)[0]->createFrame == 1u);
	CHECK(placed[0].clipStart == sim.particles(with)[0]->createFrame * -0.033); // the clock at its creation plus this is the animation's frame 0
}

TEST_CASE("render object particles: no batch and no stop line of the batch builder")
{
	ModelSim sim(drawable("Model", kOne, ""));
	sim.spawn("Model");
	sim.step();
	ParticleDrawBuilder builder(sim.env.rng);
	CHECK(builder.build(*sim.mgr, DrawCamera()).empty());
	CHECK(builder.unverified().empty());
	CHECK(PlaceRenderObjects(*sim.mgr).size() == 1u);
}

TEST_CASE("render object particles: the size of each axis; 1 without an Update module, one for all with DefaultUpdate, never below 0.0001 (RW 0x5F43C1)")
{
	ModelSim sim(drawable("None", kOne, "") + drawable("Default", kOne + "    Size = 5 5\n", "  Update = DefaultUpdate\n  End\n") +
		drawable("Axes", kOne, turned("ROTATION_OFF")) + drawable("Zero", kOne, "  Update = RenderObjectUpdate\n  End\n"));
	for (const char *n : { "None", "Default", "Axes", "Zero" })
	{
		sim.spawn(n);
	}
	sim.step();
	const std::vector<RenderObjectPlacement> placed = PlaceRenderObjects(*sim.mgr);
	REQUIRE(placed.size() == 4u);
	checkBasis(placed[0].transform, { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } });
	checkBasis(placed[1].transform, { { 5, 0, 0 }, { 0, 5, 0 }, { 0, 0, 5 } });
	checkBasis(placed[2].transform, { { 2, 0, 0 }, { 0, 3, 0 }, { 0, 0, 4 } });
	CHECK(placed[3].transform.Row[0][0] == 0.0001f);
	CHECK(placed[3].transform.Row[1][1] == 0.0001f);
	CHECK(placed[3].transform.Row[2][2] == 0.0001f);
}

TEST_CASE("render object particles: the turn about X, Y, Z and the velocity, the other way round than its angle, before the size (RW 0x964DA1 .. 0x964F0C)")
{
	// "Along" flies along (3, 4, 0) of its ortho velocity: the axis is (0.6, -0.8, 0)
	std::string along = drawable("Along", kOne, turned("ROTATE_V"));
	const std::string still = "  EmissionVelocity = OrthoEmissionVelocity\n  End\n";
	along.replace(along.find(still), still.size(), "  EmissionVelocity = OrthoEmissionVelocity\n    X = 3 3\n    Y = 4 4\n    Z = 0 0\n  End\n");
	ModelSim sim(drawable("X", kOne, turned("ROTATE_X")) + drawable("Y", kOne, turned("ROTATE_Y")) + drawable("Z", kOne, turned("ROTATE_Z")) + along);
	for (const char *n : { "X", "Y", "Z", "Along" })
	{
		sim.spawn(n);
	}
	sim.step();
	const std::vector<RenderObjectPlacement> placed = PlaceRenderObjects(*sim.mgr);
	REQUIRE(placed.size() == 4u);
	const float c = std::cos(kTurn), s = std::sin(kTurn);
	checkBasis(placed[0].transform, { { 2, 0, 0 }, { 0, 3 * c, 4 * s }, { 0, -3 * s, 4 * c } });
	checkBasis(placed[1].transform, { { 2 * c, 0, -4 * s }, { 0, 3, 0 }, { 2 * s, 0, 4 * c } });
	checkBasis(placed[2].transform, { { 2 * c, 3 * s, 0 }, { -2 * s, 3 * c, 0 }, { 0, 0, 4 } });
	const float x = 0.6f, y = -0.8f, t = 1 - c;
	checkBasis(placed[3].transform, { { 2 * (t * x * x + c), 3 * t * x * y, 4 * -s * y }, { 2 * t * x * y, 3 * (t * y * y + c), 4 * s * x }, { 2 * s * y, 3 * -s * x, 4 * c } });
}

TEST_CASE("render object particles: a turned system turns its objects, its particle's own turn first (RW 0x964F27)")
{
	ModelSim sim(drawable("Plain", kOne, "") + drawable("Turned", kOne, turned("ROTATE_X")));
	// a quarter turn about z, at (10, 20, 30)
	Matrix3D quarter;
	const float rows[3][4] = { { 0, -1, 0, 10 }, { 1, 0, 0, 20 }, { 0, 0, 1, 30 } };
	for (int i = 0; i < 3; ++i)
	{
		for (int k = 0; k < 4; ++k)
		{
			quarter.Row[i][k] = rows[i][k];
		}
	}
	for (const char *n : { "Plain", "Turned" })
	{
		sim.mgr->findParticleSystemByID(sim.spawn(n))->setLocalTransform(quarter);
	}
	sim.step();
	const std::vector<RenderObjectPlacement> placed = PlaceRenderObjects(*sim.mgr);
	REQUIRE(placed.size() == 2u);
	checkBasis(placed[0].transform, { { 0, -1, 0 }, { 1, 0, 0 }, { 0, 0, 1 } });
	const float c = std::cos(kTurn), s = std::sin(kTurn);
	checkBasis(placed[1].transform, { { 0, -3 * c, -4 * s }, { 2, 0, 0 }, { 0, -3 * s, 4 * c } }); // about x, then the quarter about z
	for (const RenderObjectPlacement &p : placed)
	{
		const Particle &particle = *sim.particles(p.system).at(0);
		CHECK(p.transform.Row[0][3] == particle.pos.x);
		CHECK(p.transform.Row[1][3] == particle.pos.y);
		CHECK(p.transform.Row[2][3] == particle.pos.z);
	}
}

TEST_CASE("render object particles: SinkOnTerrainCollision gives an object below the ground the system's own transform, SinkRate higher (RW 0x964D22, 0x964EED)")
{
	ModelSim sim(drawable("Sinks", kOne, turned("ROTATE_Z"), "    SinkOnTerrainCollision = Yes\n    SinkRate = -0.25\n") + drawable("Stays", kOne, turned("ROTATION_OFF")));
	const ParticleSystemID sinks = sim.spawn("Sinks");
	sim.spawn("Stays");
	sim.env.ground = -1.0f;
	sim.step();
	std::vector<RenderObjectPlacement> placed = PlaceRenderObjects(*sim.mgr);
	REQUIRE(placed.size() == 2u);
	CHECK(placed[0].transform.Row[2][2] == 4.0f); // above the ground: as any other
	CHECK(placed[0].transform.Row[2][3] == 0.0f);
	sim.env.ground = 0.0f; // at the ground does not count
	placed = PlaceRenderObjects(*sim.mgr);
	CHECK(placed[0].transform.Row[2][2] == 4.0f);
	sim.env.ground = 0.5f;
	placed = PlaceRenderObjects(*sim.mgr);
	CHECK(placed[0].system == sinks);
	checkBasis(placed[0].transform, { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } });
	CHECK(placed[0].transform.Row[2][3] == -0.25f);
	CHECK(placed[1].transform.Row[2][2] == 4.0f);
	CHECK(placed[1].transform.Row[2][3] == 0.0f);
}

TEST_CASE("render object particles: the colour carries the alpha; without the modules both are 0")
{
	ModelSim sim(drawable("Lit", kOne, "  Color = DefaultColor\n    Color1 = R:255 G:51 B:0 0\n  End\n  Alpha = DefaultAlpha\n    Alpha1 = 0.5 0.5 0\n  End\n") +
		drawable("Bare", kOne, ""));
	sim.spawn("Lit");
	sim.spawn("Bare");
	sim.step();
	const std::vector<RenderObjectPlacement> placed = PlaceRenderObjects(*sim.mgr);
	REQUIRE(placed.size() == 2u);
	CHECK(placed[0].alpha == 0.5f);
	CHECK(placed[0].color[0] == 0.5f);
	// tolerance: 51 / 255 is no single precision number
	CHECK(std::fabs(placed[0].color[1] - 0.1f) <= 1e-6f);
	CHECK(placed[0].color[2] == 0.0f);
	CHECK(placed[1].alpha == 0.0f);
	CHECK(placed[1].color[0] == 0.0f);
}

TEST_CASE("render object particles: a system places the first 0x200 of its particles (RW 0x964C00)")
{
	ModelSim sim(drawable("Many", "    ParticleName = Rock.w3d\n    BurstCount = 600 600\n", ""));
	const ParticleSystemID many = sim.spawn("Many");
	sim.step();
	const std::vector<const Particle *> particles = sim.particles(many);
	REQUIRE(particles.size() == 600u);
	const std::vector<RenderObjectPlacement> placed = PlaceRenderObjects(*sim.mgr);
	REQUIRE(placed.size() == 512u);
	CHECK(placed.front().particle == particles.front()->particleID);
	CHECK(placed.back().particle == particles[511]->particleID);
}

TEST_CASE("render object particles: the packed material value and the shader that reads it (RW 0x965231)")
{
	CHECK(W3D_Pack_Particle_Material(W3DParticleMaterial::Authored, 1, 1, 1, 1) == 0.0f);
	CHECK(W3D_Pack_Particle_Material(W3DParticleMaterial::Opacity, 1, 1, 1, 0) == 0.25f);
	CHECK(W3D_Pack_Particle_Material(W3DParticleMaterial::Opacity, 1, 1, 1, 0.5f) == 0.5f);
	CHECK(W3D_Pack_Particle_Material(W3DParticleMaterial::Opacity, 1, 1, 1, 7) == 0.75f); // saturated
	CHECK(W3D_Pack_Particle_Material(W3DParticleMaterial::Diffuse, 0, 0, 0, 1) == 1.0f);
	CHECK(W3D_Pack_Particle_Material(W3DParticleMaterial::Diffuse, 1, 1, 1, 1) == 16777216.0f);
	CHECK(W3D_Pack_Particle_Material(W3DParticleMaterial::Emissive, 1, 0.2f, -3, 1) == -(1.0f + 255 * 65536 + 51 * 256));

	W3DShaderKey plain, particle;
	particle.ParticleMaterial = true;
	CHECK(plain.Id().find("_prt") == std::string::npos);
	CHECK(particle.Id() == plain.Id() + "_prt");
	const std::string a = Generate_W3D_Shader_Code(plain), b = Generate_W3D_Shader_Code(particle);
	CHECK(a.find("INSTANCE_CUSTOM.z") == std::string::npos);
	CHECK(b.find("if (pz > 0.0) { pd.rgb = pc; } else { pe = pc; }") != std::string::npos);
	CHECK(b.find("pd.a = (pz - 0.25) * 2.0;") != std::string::npos);
	CHECK(b.find("(dsum * pd.rgb + amb * w3d_ambient_mat + pe)") != std::string::npos);
}

TEST_CASE("render object particles retail: every DRAWABLE system of the data places its model where the archives have it")
{
	retailtest::Mount *mount = retailtest::pureMount();
	if (!mount)
	{
		retailtest::printSkip("the render objects of the DRAWABLE particle systems");
		return;
	}
	FXPlayback fx(*mount->fs, RandomAlgorithm::RotWK_GameDat_LCG);
	REQUIRE(fx.loadRetailData().empty());
	fx.seedClientRandom(2026);
	size_t systems = 0;
	size_t silent = 0;
	std::set<std::string> models, placedModels;
	for (const std::string &name : fx.particleTemplates().templateNames())
	{
		const ParticleSystemTemplate *t = fx.particleTemplates().findTemplate(name);
		const ModuleData *draw = t->module(MODULE_CATEGORY_DRAW);
		if (t->info().m_particleType != PARTICLE_TYPE_DRAWABLE || !draw || draw->classId != MODULE_RENDER_OBJECT_DRAW)
		{
			continue;
		}
		++systems;
		std::string model = RenderObjectName(t->info().m_particleTypeName);
		std::transform(model.begin(), model.end(), model.begin(), [](unsigned char c) { return (char)std::tolower(c); });
		models.insert(model);
		fx.particles().reset();
		bool placed = false;
		REQUIRE(fx.playParticleSystem(name, Coord3D{ 100.0f, 200.0f, 50.0f }) != INVALID_PARTICLE_SYSTEM_ID);
		for (int i = 0; i < 150 && !placed; ++i)
		{
			fx.step();
			for (const RenderObjectPlacement &p : PlaceRenderObjects(fx.particles()))
			{
				placed = true;
				CHECK(p.model == RenderObjectName(t->info().m_particleTypeName));
				placedModels.insert(model);
				for (int r = 0; r < 3; ++r)
				{
					for (int k = 0; k < 4; ++k)
					{
						REQUIRE_MESSAGE(std::isfinite(p.transform.Row[r][k]), name);
					}
				}
			}
		}
		if (!placed)
		{
			++silent;
		}
	}
	CHECK(systems == 135u);
	CHECK(silent == 23u); // 22 name one of the 15 models below, one makes no particle
	CHECK(models.size() == 58u);
	// 15 models are in no archive; HobbitSummonKegs (exkeg) has no BurstCount and makes no particle
	CHECK(placedModels.size() == 42u);
	for (const char *missing : { "exkeg", "exlight02", "exgrass", "exshockwave", "p_lightning" })
	{
		CHECK(models.count(missing) == 1u);
		CHECK(placedModels.count(missing) == 0u);
	}
}

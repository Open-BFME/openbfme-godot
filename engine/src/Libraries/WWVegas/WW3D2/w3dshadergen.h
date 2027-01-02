// OpenBFME. GPL-3.0.
//
// Core (Godot-free) half of the device material layer: the compile-time shape of one W3D material (W3DShaderKey) and the
// generator of its Godot `spatial` shader text. Unit tests read the generated text; the Godot side only compiles it.

#pragma once

#include "Libraries/WWVegas/WW3D2/mapper.h"
#include "Libraries/WWVegas/WW3D2/meshrender.h"
#include "Libraries/WWVegas/WW3D2/shader.h"

#include <string>

// Palette layout shared by the shader and the instancer.
constexpr int W3D_PALETTE_WIDTH_LOG2 = 10;
constexpr int W3D_PALETTE_WIDTH = 1 << W3D_PALETTE_WIDTH_LOG2;
constexpr int W3D_PALETTE_TEXELS_PER_PIVOT = 3;
// lane TINT-1: the palette's first row holds the colours of the tinted instances (GameClient/TintEnvelope.h) instead of pivots. INSTANCE_CUSTOM.y is the
// instance's fade (0 .. 1) + 2 * its texel in that row; 0: no tint
constexpr int W3D_TINT_SLOTS = W3D_PALETTE_WIDTH;

// The compile-time shape of one material. Equal keys share one Shader.
struct W3DShaderKey
{
	bool Skin = false;
	bool Dual = false;
	bool Rigid() const { return !Skin; }
	int Camera = 0; // MeshCameraMode
	bool CullDisabled = false;
	int Blend = 0;  // W3DGodotBlend
	bool DepthWrite = true;
	bool DepthTestDisabled = false;
	bool AlphaTest = false;
	bool AlphaTestLessEqual = false;
	bool Unshaded = false;
	bool Texturing = false;
	int PriGradient = 1;
	int DetailColor = 0;
	int DetailAlpha = 0;
	bool HasDCG = false;
	bool Fx = false;
	// RENDER-2: an FX material of simple.fx (simple.fxo, Shaders.big; tools/render/d3d9_disasm.py blobs 0 / 1): unlit, colour = Texture_0 * saturate(ColorEmissive),
	// alpha = Texture_0.a; the UV transform is the stage 0 matrix (W3D_SimpleFx_Uv_Matrix). Fx stays false (no normalmapped.fxo lighting).
	bool SimpleFx = false;
	bool NormalMap = false;
	// A classic surface that retail converts to DefaultW3D.fx (w3dfxconvert.h: W3D_Fx_Conversion_Refusal empty, and the static level's ShaderMaterialReplacement
	// on): lit by defaultw3d.fxo's pixel shaders, whose secondary texture and house colour combines differ from the fixed-function stage ops the other
	// classic surfaces keep (ShaderClassApply.cpp). Set by the material factory only for MATERIAL_CLASSIC surfaces.
	bool ConvertedFx = false;
	// The shader's secondary gradient (ShaderClass::Get_Secondary_Gradient, the W3dShaderStruct field): D3DRS_SPECULARENABLE (RW 0x537AE5). A fixed-function
	// surface (not ConvertedFx; the conversion needs 0) has a vertex specular only with it; see the house colour combine (stop S-6023)
	int SecGradient = 0;
	bool Tex[2] = { false, false };
	bool Uv2 = false; // stage 1 reads its own coordinates
	int TexGen[2] = { 0, 0 };           // W3DTexGen
	bool ViewDependent[2] = { false, false };
	bool Projection[2] = { false, false };
	bool ClampU[2] = { false, false };
	bool ClampV[2] = { false, false };
	bool NoLod[2] = { false, false };
	bool Tangents = false;
	// Stops S-022 / S-119: the stage 0 texture of a classic surface has a housecolor.ini texture (w3d_hc_tex; its alpha is the team region) and the instance
	// carries a team colour in INSTANCE_CUSTOM.z (W3D_Pack_House_Color). The texture is recoloured with that colour as RotWK's kind 1 (RW 0x531C77) and
	// combined AFTER the light, as retail does (defaultw3d.fxo HouseColorEnable permutation, or the fixed-function BLENDTEXTUREALPHA: ConvertedFx picks
	// the rule); the surface's own second texture is dropped for such an instance. Classic surfaces only (not Fx / SimpleFx).
	bool HouseColor = false;
	// lane CAH-2 (S-1408): w3d_hc_tex is a house colour texture already recoloured texel by texel (RotWK RW 0x531C77, a colour set such as a Create-a-Hero's
	// kind 3 or a player's kind 1: W3DInstancer::add_model_colored), combined as above for every instance (no team colour in INSTANCE_CUSTOM.z is read)
	bool HouseColorBaked = false;
	// lane RENDER-4 (S-1651): the map's hardware fog, W3DHardwareFog::FogMode (0 = none): ShaderClass::Enable_Fog's choice for the surface's blend
	int Fog = 0;
	// lane BUILD-5 r3: a drawable drawn at an opacity below 1 (the placement ghost's 0.45, RW 0xC12408): DONOR ZH dx8renderer.cpp:1884-1916 and
	// RTS3DScene::flushTranslucentObjects (W3DScene.cpp:1606-1626): the translucent drawables render after the scene with their shader's blend switched to
	// SRC_ALPHA / ONE_MINUS_SRC_ALPHA (depth writes kept, theAlphaShader), the material's opacity set to the override and the alpha test reference scaled by it;
	// an additive surface keeps its blend with its diffuse scaled. Here an opaque surface becomes blend_mix with ALPHA = alpha * the instance fade (v_fade
	// carries the opacity), the other blends already scale by v_fade. Only instancers that ask for it (W3DInstancer::set_alpha_override) use it
	bool AlphaOverride = false;
	// Normally opaque pixels keep their coverage (including authored cutouts)
	// while the drawable or skeleton fades. The texture alpha is not opacity.
	bool OpaqueFade = false;
	// lane OCCLUDE-1: one of the behind-building marker passes chained after an opaque surface (W3DInstancer::set_instance_occlusion; RotWK
	// RTS3DScene::flushOccludedObjectsIntoStencil RW 0x470176, GameClient/RTS3DSceneOcclusion.h). The vertex code is the surface's own; an instance whose
	// INSTANCE_CUSTOM.w occlusion bits (W3D_OCCLUSION_*) do not ask for the pass collapses to a point. Both passes keep the surface's alpha test.
	//  * W3D_OCCLUSION_PASS_MARK: an occluder's pixels in front (depth test as usual) write W3D_OCCLUSION_STENCIL_MARK into the stencil, nothing visible;
	//  * W3D_OCCLUSION_PASS_COLOR: an occludee's pixels BEHIND what is drawn (depth_test_inverted) where the stencil holds the mark get the player's colour
	//    (global w3d_occl_colors[slot], gamma space, blended SRC_ALPHA / ONE_MINUS_SRC_ALPHA as retail's quad) once: the pixel's stencil becomes
	//    W3D_OCCLUSION_STENCIL_DONE, which no longer passes the compare. Off while the global w3d_occl_on is 0
	int OcclusionPass = 0;
	// lane SELWALL-1: the surface receives the selection's merge decals (godot/shaders/selection_decals.gdshaderinc sel_merge_at, the wall side): RotWK
	// projects every selection decal onto the parts of the WALK_ON_TOP_OF_WALL objects near it (W3DProjectedShadowManager RW 0x50C23A, BFME2 0x50C841;
	// GameClient/SelectionDecals.h). Set by the material factory for an opaque surface of a wall model (W3DMaterialFactory::Set_Selection_Decals); the
	// generator ignores it for any other surface. The decal is laid over the lit colour as on the terrain, kept above the object shadows
	bool SelectionDecals = false;
	// Vegetation.fx (RW 0x4E6753, 0x4E699E, 0x4E9BD5; DONOR BFME2 Rva000E6D94AllocateBuffers.cpp): W3DTreeBuffer and W3DShrubBuffer shade both sides of
	// foliage with abs(N.L) for the three directional lights, add no specular and ignore the VertexMaterial colours (vegetation.fxo vs_1_1 blobs 6 / 7)
	bool Vegetation = false;
	// The map's client-only layer (trees, shrubs, props) under the local player's shroud: the pixel's shroud texel (w3d_shroud_tex /
	// w3d_shroud_rect, W3DInstancer::set_object_shroud_texels) times the fogged colour. Vegetation.fx multiplies colour and alpha itself (vegetation.fxo ps_2_0
	// `mul r0, r1, r0`, r1 = ShroudSampler); a prop gets the shroud material pass over its pixels (RW 0x4EE041). Set by W3DMaterialFactory::Set_Object_Shroud
	bool ObjectShroud = false;
	// W3DBuffBuffer (W3D_Apply_Buff_Pass): 0 = not a buff model, else W3D_BUFF_PASS_*
	int BuffPass = 0;
	// A DRAWABLE particle's render object (RenderObjectDraw, RW 0x964C00; GameClient/ParticleRenderObject.h): the instance replaces one value of every
	// VertexMaterial, carried in INSTANCE_CUSTOM.z (W3D_Pack_Particle_Material). Classic surfaces only
	bool ParticleMaterial = false;
	// Enhanced-only presentation mode: native Godot 4.7 Forward+ PBR spatial shader with Sky IBL, SSAO, SSIL, SSR,
	// VolumetricFog, DirectionalLight3D PCSS shadows, and clustered OmniLight3D lighting. Always false in Original mode.
	bool EnhancedPbr = false;

	std::string Id() const;
};

// The glow model of a buff (GameClient/BuffDraw.h). Its W3DBuffDraw PreDraw picks the pass: drawn first with the depth test (Yes), or over everything (No)
constexpr int W3D_BUFF_PASS_PREDRAW = 1;
constexpr int W3D_BUFF_PASS_OVER = 2;

// Turns a classic surface's key into W3DBuffBuffer's draw (RW 0x4D20C6, BFME2 0x4D28FA): blend ONE / ONE, no lighting, fog, alpha test, culling or depth
// write; the depth test only with PreDraw (RW 0x4D20C6's ZENABLE = its PreDraw argument). The generated colour is the fill's (RW 0x4D1ACD): stage 0 =
// texture 0 * (emissive * vertex colour * opacity), doubled for the primary gradient MODULATE2X (RW 0x4D28C2); stage 1 = texture 1 * current, doubled for the
// detail colour SCALE2X (RW 0x4D2BBF). Both stages read the first coordinates. A mesh is moved by its pivot, not turned (RW 0x4D1D40): a plain mesh, the only kind
// the games' buff models have (test_spell4_buffs.cpp); a camera facing or skinned one keeps its usual vertex path (stop S-4642). Any other key field is left alone
void W3D_Apply_Buff_Pass(W3DShaderKey &key, int pass);
// INSTANCE_CUSTOM.z of a ParticleMaterial surface: 0 the material as authored; 0.25 .. 0.75 the opacity 0 .. 1 (RW 0x50E244); 1 + the packed 8 bit colour
// (W3D_Pack_House_Color, exact in a float) the diffuse (RW 0x50E413), the same negated the emissive (RW 0x50E040). The effect saturates each value.
// Retail sets the floats; the 8 bit steps of the colour are the port's, as fine as the display's
enum class W3DParticleMaterial { Authored, Diffuse, Opacity, Emissive };
float W3D_Pack_Particle_Material(W3DParticleMaterial what, float r, float g, float b, float opacity);

// The packed instance team colour of INSTANCE_CUSTOM.z: 0 = none, else 1 + (r << 16 | g << 8 | b) with 8 bit sRGB channels (every value up
// to 2^24 is exact in a float).
inline float W3D_Pack_House_Color(int r, int g, int b)
{
	return 1.0f + (float)(((r & 255) << 16) | ((g & 255) << 8) | (b & 255));
}

// lane OCCLUDE-1: the occlusion passes and their INSTANCE_CUSTOM.w bits (above the rigid bone, the sway type and the fogged bit; every value stays below
// 2^24, exact in a float): bits 15 .. 19 the occludee's colour slot (0 = not an occludee), bit 20 the occluder
constexpr int W3D_OCCLUSION_PASS_MARK = 1;
constexpr int W3D_OCCLUSION_PASS_COLOR = 2;
constexpr int W3D_OCCLUSION_SLOT_SHIFT = 15;
constexpr int W3D_OCCLUSION_SLOTS = 32;
constexpr int W3D_OCCLUSION_OCCLUDER_BIT = 1 << 20;
// lane INGAMEBG-1: bit 21, the instance belongs to a scene without fog (the Apt View3D's own scene, RW 0x5424E0: SceneClass's FogEnabled false), so the
// map's hardware fog (S-1651) is not applied to it
constexpr int W3D_NO_SCENE_FOG_BIT = 1 << 21;
constexpr int W3D_OCCLUSION_STENCIL_MARK = 255;
constexpr int W3D_OCCLUSION_STENCIL_DONE = 1;
// the render priorities of the passes: after the opaque scene, before the other blended surfaces (retail draws the quads before its translucent list);
// the marks before the colours
constexpr int W3D_OCCLUSION_PRIORITY_MARK = -128;
constexpr int W3D_OCCLUSION_PRIORITY_COLOR = -127;
// the floors (W3D_Apply_Floor_State): drawn with the terrain (RW 0x4E2F6C), so before every blended mesh (SortLevel 31 gets -124)
constexpr int W3D_FLOOR_PRIORITY = -125;

// A W3DFloorDraw's ground plate: W3DFloorBuffer (RW 0x4E53D3; BFME2 0x4E5AAD) keeps only the mesh's vertices and its texture and draws them with the
// terrain effect (terrain.fxo technique Default, rendering mode 3, RW 0x4E5639, the same in BFME2 0x4E5D13), so the blend, depth and alpha test of the mesh's own shader have no say: SRCALPHA / INVSRCALPHA by the
// texture's alpha, no depth writes, no alpha test, stage 0 clamped, fogged toward the fog colour. The light stays the objects' (stop S-4974)
void W3D_Apply_Floor_State(W3DShaderKey &key);

enum class W3DSamplerPolicy { Anisotropic, Metal16 };

std::string Generate_W3D_Shader_Code(const W3DShaderKey &key, W3DSamplerPolicy samplers = W3DSamplerPolicy::Anisotropic);

// RENDER-2: simple.fxo vs_1_1 (blob 1): oT0.xy = uv * TexCoordTransform_0.xy + Time * TexCoordTransform_0.zw (the preshader's c4 = Time * zw).
// Rows 0 and 1 of the stage matrix (applied to (u, v, 1, 0)) for `timeSeconds`. INFERENCE (S-023): Time is the effect's seconds clock.
void W3D_SimpleFx_Uv_Matrix(const float transform[4], float timeSeconds, float row0[4], float row1[4]);

// RENDER-1: the D3D9 `lit` instruction clamps its power operand to [-127.9961, 127.9961] (defaultw3d.fxo's specular).
constexpr float W3D_LIT_POWER_LIMIT = 127.9961f;

// Reference arithmetic of the generated lighting, for the numeric tests (the GLSL text is the same formula):
//  * defaultw3d.fxo `lit(N.L, N.H, -, power)`: the specular factor, 0 unless both dot products are positive, the power clamped.
float W3D_Lit_Specular(float ndl, float ndh, float power);
//  * normalmapped.fxo pixel specular of one light: the INTERPOLATED tangent-space vectors lt / ht (not renormalized, as the
//    pixel shader reads its texture coordinates) against the texel normal nt: [nt.ht > 0][nt.lt > 0] pow(nt.ht, exponent).
float W3D_NormalMapped_Specular(const float nt[3], const float lt[3], const float ht[3], float exponent);
//  * the fixed-function house colour of one lit pixel (the GLSL of Generate_W3D_Shader_Code for a non-converted HouseColor key; docs/HOUSE_COLOR_PORT.md):
//    stage 0 MODULATE2X(texel, diffuse), stage 1 BLENDTEXTUREALPHA(house texel, current), then with the secondary gradient set the specular is added twice,
//    cur.a * spec (stage 2, MODULATEALPHA_ADDCOLOR) and spec (D3DRS_SPECULARENABLE). `diffuse` is v_lit0.rgb, `specular` v_lit1 (both carry the effect's 0.5).
//    out = rgb (saturation is the frame buffer's, not applied here); *alpha = t0.a * v_lit0.a
void W3D_FixedFunction_House_Color(const float t0[4], const float diffuse[3], float diffuseAlpha, const float specular[3], bool secondaryGradient,
	const float hc[4], float rgb[3], float *alpha);
// The stop line ("[S-6023] ...") of a fixed-function surface whose house colour specular rests on assumptions about the D3D runtime and the caps. Empty
// when the surface is not fixed-function lit with the secondary gradient set.
std::string W3D_FixedFunction_House_Color_Stop(bool converted, bool lit, int secGradient);

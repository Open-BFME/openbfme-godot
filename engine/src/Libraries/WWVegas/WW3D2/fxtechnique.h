// OpenBFME. GPL-3.0.
//
// Which technique of a compiled effect (Shaders.big, shaders\compiled\*.fxo) a quality level draws with.
//
// Source: target BFME2 1.06 game.dat. FXShaderSetup::Load_W3D (0x552E4D) turns the technique index byte of a W3D shader material into the technique's
// name and hands it to the chooser 0x55288F, which every effect goes through: the W3D materials, Vegetation.fx (0x4E6E95) and gpuparticle.fx (0x5F4826)
// with level 4, which stands for ShaderLOD ([0xDB5FA0], written from the static level's record + 0x38 at 0x602411; RotWK's counterpart is
// [RW 0xD9B058]), the water with its own WaterLOD (0x708DC3). INFERENCE for RotWK: its chooser was not read; its game.dat holds the same suffix table
// and its effect files have the same techniques.

#pragma once

#include <string>
#include <vector>

// The technique the effect draws with at level `lod` (BFME2 0x55288F). The suffixes "_L", "_M", "", "_U" (0xBD3B44) are the levels 0..3. The authored
// name's own level caps the wanted one; a name without a suffix is High, or UltraHigh when that is wanted. From there down the first technique the
// effect has, else up from there. Empty when it has none of them.
std::string FX_Technique_For_LOD(const std::vector<std::string> &techniques, const std::string &authored, int lod);

// normalmapped.fxo's three ways to light a surface (W3DShaderKey::FxTechnique)
enum W3DFxTechnique
{
	W3D_FX_TECHNIQUE_LOW = 0,    // Default_L: lit per vertex, no normal map, no specular
	W3D_FX_TECHNIQUE_MEDIUM = 1, // Default_M: light 1 per pixel with the normal map, light 0's specular, the rest per vertex
	W3D_FX_TECHNIQUE_HIGH = 2,   // Default: the three lights per pixel
};

// The way a normalmapped.fx surface is lit: `index` is the W3D material's technique byte (MeshShaderMaterialDef::Technique), an index into the effect's
// techniques, the same list in BFME2 and RotWK (tools/render/test_fx_technique_binary_facts.py). So a surface authored as Default_L or Default_M keeps
// that technique at every level. An index that names no lighting technique sets *error and is drawn as High.
int W3D_NormalMapped_Technique(int index, int shaderLOD, std::string *error);

// Whether the GPU particles are drawn with gpuparticle.fxo's Default_L at ShaderLOD `shaderLOD`, else Default. The game loads the effect as "Default"
// (BFME2 0x5F481A); it has no Default_M, so Medium draws Default_L too.
bool FX_GpuParticle_Low(int shaderLOD);

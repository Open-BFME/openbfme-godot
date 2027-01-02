// OpenBFME. GPL-3.0.
//
// EnhancedMaterialSynth: client-only, Godot-free C++17 material synthesizer, 2x edge-directed
// texture upscaler, seamless scanned-style micro-detail atlas generator, and content-addressed
// binary disk cache for OpenBFME's Enhanced rendering mode.
//
// Strictly presentation-only:
//   - Never mutates simulation state or consumes simulation RNG.
//   - Never runs in Original mode (zero Original pixel or simulation hash drift).
//   - Zero hardcoded retail template or texture names (works on RotWK, BFME2, BFME1, and all mods).
//   - Processes the player's own local game/mod textures; nothing proprietary is ever bundled.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace EnhancedMaterialSynth
{

enum DetailLayer : uint8_t
{
	kDetailStone = 0, // Pitted stone, cracked concrete, masonry, cobbles, rock
	kDetailMetal = 1, // Brushed/hammered forged steel, iron trim, bronze, armor
	kDetailWood = 2,  // Fibrous weathered timber, shingles, planks, bark
	kDetailEarth = 3, // Granular soil, sand, moss, cloth, packed snow facets
	kDetailLayerCount = 4
};

struct SynthOptions
{
	bool isSkinned = false;       // Units / heroes (stronger forged-armor metal separation, no POM)
	bool isVegetation = false;    // Trees / shrubs (soft organic roughness, zero POM, no upscale)
	bool hasAlphaTest = false;    // Cutout geometry (preserve crisp alpha edges, skip 2x upscale)
	bool enableUpscale2x = true;  // 2x edge-directed upscale for blurry <= 256px opaque textures
};

struct SynthesizedPbrMaps
{
	uint32_t width = 0;         // Width of nrmHeightAoRgba and ormClassRgba
	uint32_t height = 0;        // Height of nrmHeightAoRgba and ormClassRgba
	uint32_t albedoWidth = 0;   // Non-zero when 2x upscaled albedoRgba was generated
	uint32_t albedoHeight = 0;
	// Packed RGBA8: R=normal.x, G=normal.y (tangent space 0..255 -> -1..1), B=multi-scale height, A=cavity AO
	std::vector<uint8_t> nrmHeightAoRgba;
	// Packed RGBA8: R=roughness, G=metallic, B=DetailLayer (0, 85, 170, 255), A=POM relief strength
	std::vector<uint8_t> ormClassRgba;
	// Optional 2x edge-directed sharpened diffuse RGBA8 (only populated for <= 256px opaque textures)
	std::vector<uint8_t> albedoRgba;
};

struct DetailAtlasLayer
{
	uint32_t size = 0;
	// Packed RGBA8: R=micro-normal.x, G=micro-normal.y, B=micro-height, A=micro-roughness delta (128=neutral)
	std::vector<uint8_t> rgba;
};

// Deterministic 64-bit FNV-1a content hash of source RGBA pixels + synthesis options (for disk cache keys).
uint64_t computeContentHash(const uint8_t *rgba, uint32_t width, uint32_t height, const SynthOptions &opt);

// Full-buffer 64-bit content hash over every byte of source texture data (zero stride skipping),
// so any single-byte edit in an archive texture, paired alpha PNG, or asset-pack file invalidates
// the persistent disk PBR cache without needing a GPU-to-CPU readback on warm hits.
uint64_t computeSourceBytesHash(const uint8_t *data, size_t nBytes, uint32_t width, uint32_t height, uint32_t formatTag, uint32_t reduction);

// Synthesize multi-scale tangent normals, integrated height, cavity AO, per-texel roughness/metallic/
// material-class maps, and optional 2x edge-directed upscaled diffuse from a single legacy RGBA8 texture.
// Wraps seamlessly modulo (width, height) so tiled walls and floors have zero edge seams.
SynthesizedPbrMaps synthesizeMaterialMaps(
	const uint8_t *rgba, uint32_t width, uint32_t height, const SynthOptions &opt);

// Generate one seamless tileable procedural micro-detail normal/height/roughness layer (size x size, e.g. 256).
DetailAtlasLayer generateDetailAtlasLayer(DetailLayer layer, uint32_t size = 256);

// Serialize / deserialize SynthesizedPbrMaps to a compact binary cache file (returns true on success).
bool saveCacheFile(const std::string &path, uint64_t contentHash, const SynthesizedPbrMaps &maps);
bool loadCacheFile(const std::string &path, uint64_t expectedHash, SynthesizedPbrMaps &out);

// Return deterministic hex cache filename ("<16-hex>.obpm") for a content hash.
std::string cacheFileName(uint64_t contentHash);

} // namespace EnhancedMaterialSynth

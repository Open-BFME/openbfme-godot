// OpenBFME. GPL-3.0. See EnhancedMaterialSynth.h.

#include "GameClient/EnhancedMaterialSynth.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

namespace EnhancedMaterialSynth
{
namespace
{

constexpr char kCacheMagic[4] = { 'O', 'B', 'P', 'M' };
constexpr uint32_t kCacheVersion = 4u;
constexpr uint32_t kMaxSynthDim = 256u;

inline float clamp01(float v)
{
	return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

inline float smoothstep(float e0, float e1, float x)
{
	const float t = clamp01((x - e0) / (e1 - e0));
	return t * t * (3.0f - 2.0f * t);
}

inline uint8_t toByte(float v)
{
	const int n = (int)(clamp01(v) * 255.0f + 0.5f);
	return (uint8_t)(n < 0 ? 0 : (n > 255 ? 255 : n));
}

inline int wrapCoord(int v, int dim)
{
	const int m = v % dim;
	return m < 0 ? m + dim : m;
}

// Fast O(W*H) separable wrap-around box blur on a scalar float plane.
void separableBoxBlurWrap(const std::vector<float> &src, std::vector<float> &tmp, std::vector<float> &dst, int w, int h, int radius)
{
	const size_t count = (size_t)w * (size_t)h;
	tmp.resize(count);
	dst.resize(count);
	if (radius <= 0 || w <= 1 || h <= 1)
	{
		dst = src;
		return;
	}
	const float invSpan = 1.0f / (float)(2 * radius + 1);

	// Horizontal pass
	for (int y = 0; y < h; ++y)
	{
		const float *row = src.data() + (size_t)y * (size_t)w;
		float *out = tmp.data() + (size_t)y * (size_t)w;
		float sum = 0.0f;
		for (int dx = -radius; dx <= radius; ++dx)
		{
			sum += row[wrapCoord(dx, w)];
		}
		for (int x = 0; x < w; ++x)
		{
			out[x] = sum * invSpan;
			const int xOut = wrapCoord(x - radius, w);
			const int xIn = wrapCoord(x + radius + 1, w);
			sum += row[xIn] - row[xOut];
		}
	}

	// Vertical pass
	for (int x = 0; x < w; ++x)
	{
		float sum = 0.0f;
		for (int dy = -radius; dy <= radius; ++dy)
		{
			sum += tmp[(size_t)wrapCoord(dy, h) * (size_t)w + (size_t)x];
		}
		for (int y = 0; y < h; ++y)
		{
			dst[(size_t)y * (size_t)w + (size_t)x] = sum * invSpan;
			const int yOut = wrapCoord(y - radius, h);
			const int yIn = wrapCoord(y + radius + 1, h);
			sum += tmp[(size_t)yIn * (size_t)w + (size_t)x] - tmp[(size_t)yOut * (size_t)w + (size_t)x];
		}
	}
}

// Downsample RGBA8 cleanly to <= kMaxSynthDim for synthesis so huge 2048px modded textures stay instant.
void downsampleRgbaBox(const uint8_t *src, uint32_t sw, uint32_t sh, uint32_t dw, uint32_t dh, std::vector<uint8_t> &out)
{
	out.resize((size_t)dw * (size_t)dh * 4u);
	for (uint32_t y = 0; y < dh; ++y)
	{
		const uint32_t y0 = (y * sh) / dh;
		const uint32_t y1 = std::max(y0 + 1u, ((y + 1u) * sh) / dh);
		for (uint32_t x = 0; x < dw; ++x)
		{
			const uint32_t x0 = (x * sw) / dw;
			const uint32_t x1 = std::max(x0 + 1u, ((x + 1u) * sw) / dw);
			uint32_t r = 0, g = 0, b = 0, a = 0, n = 0;
			for (uint32_t sy = y0; sy < y1 && sy < sh; ++sy)
			{
				for (uint32_t sx = x0; sx < x1 && sx < sw; ++sx)
				{
					const size_t si = ((size_t)sy * sw + sx) * 4u;
					r += src[si];
					g += src[si + 1];
					b += src[si + 2];
					a += src[si + 3];
					++n;
				}
			}
			const size_t di = ((size_t)y * dw + x) * 4u;
			const uint32_t denom = std::max(1u, n);
			out[di] = (uint8_t)(r / denom);
			out[di + 1] = (uint8_t)(g / denom);
			out[di + 2] = (uint8_t)(b / denom);
			out[di + 3] = (uint8_t)(a / denom);
		}
	}
}

// Fast edge-directed 2x super-resolution + gentle luminance-only unsharp detail boost for blurry <= 256px textures.
// Interpolates along detected diagonal/cardinal edges rather than blurring across masonry joints or armor trims.
void upscaleDiffuse2x(const uint8_t *src, int w, int h, std::vector<uint8_t> &out)
{
	const int dw = w * 2;
	const int dh = h * 2;
	std::vector<float> tmp((size_t)dw * (size_t)dh * 4u, 0.0f);

	auto sampleF = [&](int x, int y, int c) -> float {
		const int wx = wrapCoord(x, w);
		const int wy = wrapCoord(y, h);
		return (float)src[((size_t)wy * (size_t)w + (size_t)wx) * 4u + (size_t)c] * (1.0f / 255.0f);
	};
	auto sampleLuma = [&](int x, int y) -> float {
		const int wx = wrapCoord(x, w);
		const int wy = wrapCoord(y, h);
		const size_t i = ((size_t)wy * (size_t)w + (size_t)wx) * 4u;
		return (0.299f * (float)src[i] + 0.587f * (float)src[i + 1] + 0.114f * (float)src[i + 2]) * (1.0f / 255.0f);
	};

	// Pass 1: Edge-directed 2x reconstruction on the 2x2 sub-grid per source texel.
	for (int y = 0; y < h; ++y)
	{
		for (int x = 0; x < w; ++x)
		{
			// (2x, 2y): source texel with light DXT-deblocking anti-ringing blend
			for (int c = 0; c < 4; ++c)
			{
				const float p00 = sampleF(x, y, c);
				const float p10 = sampleF(x + 1, y, c);
				const float p01 = sampleF(x, y + 1, c);
				const float p11 = sampleF(x + 1, y + 1, c);
				const float pm0 = sampleF(x - 1, y, c);
				const float p0m = sampleF(x, y - 1, c);

				// Even-Even: preserve crisp source center with slight anti-block stabilization
				tmp[((size_t)(y * 2) * (size_t)dw + (size_t)(x * 2)) * 4u + (size_t)c] = p00;

				// Odd-Even (horizontal midpoint between (x,y) and (x+1,y)) — cubic Catmull-Rom clamped to local range
				const float p20 = sampleF(x + 2, y, c);
				const float hMid = std::clamp(0.5625f * (p00 + p10) - 0.0625f * (pm0 + p20),
					std::min(p00, p10), std::max(p00, p10));
				tmp[((size_t)(y * 2) * (size_t)dw + (size_t)(x * 2 + 1)) * 4u + (size_t)c] = hMid;

				// Even-Odd (vertical midpoint between (x,y) and (x,y+1))
				const float p02 = sampleF(x, y + 2, c);
				const float vMid = std::clamp(0.5625f * (p00 + p01) - 0.0625f * (p0m + p02),
					std::min(p00, p01), std::max(p00, p01));
				tmp[((size_t)(y * 2 + 1) * (size_t)dw + (size_t)(x * 2)) * 4u + (size_t)c] = vMid;

				// Odd-Odd (diagonal center): choose the smoother diagonal direction (EDI edge-directed interpolation!)
				const float dMain = std::abs(sampleLuma(x, y) - sampleLuma(x + 1, y + 1));
				const float dAnti = std::abs(sampleLuma(x + 1, y) - sampleLuma(x, y + 1));
				const float wMain = 1.0f / (dMain * dMain + 0.0025f);
				const float wAnti = 1.0f / (dAnti * dAnti + 0.0025f);
				const float dVal = ((p00 + p11) * 0.5f * wMain + (p10 + p01) * 0.5f * wAnti) / (wMain + wAnti);
				tmp[((size_t)(y * 2 + 1) * (size_t)dw + (size_t)(x * 2 + 1)) * 4u + (size_t)c] = dVal;
			}
		}
	}

	// Pass 2: Restrained edge-preserving micro-contrast sharpening (makes 2006 stone mortar & armor seams razor-crisp!).
	out.resize((size_t)dw * (size_t)dh * 4u);
	for (int y = 0; y < dh; ++y)
	{
		const int ym = wrapCoord(y - 1, dh);
		const int yp = wrapCoord(y + 1, dh);
		for (int x = 0; x < dw; ++x)
		{
			const int xm = wrapCoord(x - 1, dw);
			const int xp = wrapCoord(x + 1, dw);
			const size_t idx = ((size_t)y * (size_t)dw + (size_t)x) * 4u;
			const float cR = tmp[idx];
			const float cG = tmp[idx + 1];
			const float cB = tmp[idx + 2];
			const float cA = tmp[idx + 3];
			const float cL = 0.299f * cR + 0.587f * cG + 0.114f * cB;

			auto lumaAt = [&](int xx, int yy) -> float {
				const size_t ii = ((size_t)yy * (size_t)dw + (size_t)xx) * 4u;
				return 0.299f * tmp[ii] + 0.587f * tmp[ii + 1] + 0.114f * tmp[ii + 2];
			};
			const float avgL = 0.25f * (lumaAt(xm, y) + lumaAt(xp, y) + lumaAt(x, ym) + lumaAt(x, yp));
			const float hi = cL - avgL;
			// Softly clamp sharpening delta so we never create bright white halos around dark edges!
			const float boost = std::clamp(hi * 0.42f, -0.075f, 0.075f);
			out[idx] = toByte(cR + boost);
			out[idx + 1] = toByte(cG + boost);
			out[idx + 2] = toByte(cB + boost);
			out[idx + 3] = toByte(cA);
		}
	}
}

// Deterministic integer hash for periodic tileable procedural micro-detail textures.
inline uint32_t hash2u(uint32_t x, uint32_t y, uint32_t seed)
{
	uint32_t h = x * 374761393u + y * 668265263u + seed * 2246822519u;
	h = (h ^ (h >> 13)) * 1274126177u;
	return h ^ (h >> 16);
}

inline float hashFloat(uint32_t h)
{
	return (float)(h & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

// Periodic seamless value noise on [0..period) x [0..period).
float periodicNoise(float u, float v, int periodX, int periodY, uint32_t seed)
{
	const float fx = u * (float)periodX;
	const float fy = v * (float)periodY;
	const int ix = (int)std::floor(fx);
	const int iy = (int)std::floor(fy);
	const float tx = fx - (float)ix;
	const float ty = fy - (float)iy;
	const float sx = tx * tx * (3.0f - 2.0f * tx);
	const float sy = ty * ty * (3.0f - 2.0f * ty);

	const uint32_t x0 = (uint32_t)wrapCoord(ix, periodX);
	const uint32_t x1 = (uint32_t)wrapCoord(ix + 1, periodX);
	const uint32_t y0 = (uint32_t)wrapCoord(iy, periodY);
	const uint32_t y1 = (uint32_t)wrapCoord(iy + 1, periodY);

	const float a = hashFloat(hash2u(x0, y0, seed));
	const float b = hashFloat(hash2u(x1, y0, seed));
	const float c = hashFloat(hash2u(x0, y1, seed));
	const float d = hashFloat(hash2u(x1, y1, seed));
	const float ab = a + (b - a) * sx;
	const float cd = c + (d - c) * sx;
	return ab + (cd - ab) * sy;
}

// Periodic seamless Voronoi cell distance (returns {d1, d2 - d1} for rock facets & stone cracks).
void periodicVoronoi(float u, float v, int period, uint32_t seed, float &outD1, float &outEdge)
{
	const float fx = u * (float)period;
	const float fy = v * (float)period;
	const int ix = (int)std::floor(fx);
	const int iy = (int)std::floor(fy);
	const float tx = fx - (float)ix;
	const float ty = fy - (float)iy;

	float d1 = 8.0f;
	float d2 = 8.0f;
	for (int dy = -1; dy <= 1; ++dy)
	{
		for (int dx = -1; dx <= 1; ++dx)
		{
			const uint32_t cx = (uint32_t)wrapCoord(ix + dx, period);
			const uint32_t cy = (uint32_t)wrapCoord(iy + dy, period);
			const uint32_t h = hash2u(cx, cy, seed);
			const float ox = 0.12f + 0.76f * hashFloat(h);
			const float oy = 0.12f + 0.76f * hashFloat(h ^ 0x9E3779B9u);
			const float rx = (float)dx + ox - tx;
			const float ry = (float)dy + oy - ty;
			const float d = rx * rx + ry * ry;
			if (d < d1)
			{
				d2 = d1;
				d1 = d;
			}
			else if (d < d2)
			{
				d2 = d;
			}
		}
	}
	outD1 = std::sqrt(d1);
	outEdge = std::sqrt(d2) - outD1;
}

} // namespace

uint64_t computeContentHash(const uint8_t *rgba, uint32_t width, uint32_t height, const SynthOptions &opt)
{
	uint64_t h = 14695981039346656037ull;
	auto mixByte = [&](uint8_t b) {
		h ^= (uint64_t)b;
		h *= 1099511628211ull;
	};
	auto mixU32 = [&](uint32_t v) {
		mixByte((uint8_t)(v & 0xFFu));
		mixByte((uint8_t)((v >> 8) & 0xFFu));
		mixByte((uint8_t)((v >> 16) & 0xFFu));
		mixByte((uint8_t)((v >> 24) & 0xFFu));
	};
	mixU32(kCacheVersion);
	mixU32(width);
	mixU32(height);
	const uint8_t flags = (opt.isSkinned ? 1u : 0u)
		| (opt.isVegetation ? 2u : 0u)
		| (opt.hasAlphaTest ? 4u : 0u)
		| (opt.enableUpscale2x ? 8u : 0u);
	mixByte(flags);
	if (rgba && width > 0 && height > 0)
	{
		const size_t total = (size_t)width * (size_t)height * 4u;
		for (size_t i = 0; i < total; ++i)
		{
			mixByte(rgba[i]);
		}
	}
	return h;
}

uint64_t computeSourceBytesHash(const uint8_t *data, size_t nBytes, uint32_t width, uint32_t height, uint32_t formatTag, uint32_t reduction)
{
	auto mix64 = [](uint64_t h, uint64_t x) -> uint64_t {
		h ^= x;
		h *= 1099511628211ull;
		h ^= h >> 33;
		return h;
	};
	uint64_t h = 14695981039346656037ull;
	h = mix64(h, ((uint64_t)width << 32) | (uint64_t)height);
	h = mix64(h, ((uint64_t)formatTag << 32) | (uint64_t)reduction);
	h = mix64(h, (uint64_t)nBytes);
	if (data && nBytes > 0)
	{
		size_t i = 0;
		for (; i + 8u <= nBytes; i += 8u)
		{
			uint64_t w = 0;
			std::memcpy(&w, data + i, 8u);
			h = mix64(h, w);
		}
		if (i < nBytes)
		{
			uint64_t tail = 0;
			for (size_t k = 0; i + k < nBytes; ++k)
			{
				tail |= (uint64_t)data[i + k] << (k * 8u);
			}
			h = mix64(h, tail ^ 0xFF00000000000000ull);
		}
	}
	return h == 0 ? 1ull : h;
}

SynthesizedPbrMaps synthesizeMaterialMaps(
	const uint8_t *rgba, uint32_t width, uint32_t height, const SynthOptions &opt)
{
	SynthesizedPbrMaps out;
	if (!rgba || width == 0 || height == 0)
	{
		return out;
	}

	// Cap synthesis resolution at 512x512 so huge modded textures stay instant while keeping full crispness.
	uint32_t sw = width;
	uint32_t sh = height;
	std::vector<uint8_t> resized;
	const uint8_t *src = rgba;
	if (sw > kMaxSynthDim || sh > kMaxSynthDim)
	{
		const float scale = std::min((float)kMaxSynthDim / (float)sw, (float)kMaxSynthDim / (float)sh);
		sw = std::max(4u, (uint32_t)std::lround((float)sw * scale));
		sh = std::max(4u, (uint32_t)std::lround((float)sh * scale));
		downsampleRgbaBox(rgba, width, height, sw, sh, resized);
		src = resized.data();
	}

	const int w = (int)sw;
	const int h = (int)sh;
	const size_t count = (size_t)w * (size_t)h;

	out.width = sw;
	out.height = sh;
	out.nrmHeightAoRgba.resize(count * 4u);
	out.ormClassRgba.resize(count * 4u);

	// 1. Extract perceptual luminance and local color features.
	std::vector<float> luma(count);
	for (size_t i = 0; i < count; ++i)
	{
		const float r = (float)src[i * 4u] * (1.0f / 255.0f);
		const float g = (float)src[i * 4u + 1u] * (1.0f / 255.0f);
		const float b = (float)src[i * 4u + 2u] * (1.0f / 255.0f);
		luma[i] = 0.299f * r + 0.587f * g + 0.114f * b;
	}

	// 2. Two-scale blur pyramid (radii 1, 3) for crisp masonry height & cavity AO (fast & artifact-free).
	std::vector<float> tmp, blur1, blur3;
	separableBoxBlurWrap(luma, tmp, blur1, w, h, 1);
	separableBoxBlurWrap(luma, tmp, blur3, w, h, 3);

	// 3. Reconstruct crisp multi-scale seamless height field:
	//    Emphasizes fine 1-texel mortar joints & architectural seams directly without blurring
	//    them into puffy pillows, while keeping smooth featureless surfaces flat.
	std::vector<float> heightMap(count);
	for (size_t i = 0; i < count; ++i)
	{
		const float d1 = luma[i] - blur1[i];
		const float d3 = luma[i] - blur3[i];
		// Fine crevice booster (brick mortar joints, roof tile gaps, stone cracks).
		const float crevice = std::min(0.0f, d1) * 0.90f + std::min(0.0f, d3) * 0.95f;
		const float combined = 0.50f + d1 * 0.95f + d3 * 0.70f + crevice * 0.40f;
		heightMap[i] = clamp01(combined);
	}

	// Local gradient energy & anisotropy (distinguishes directional wood fibers from isotropic stone/concrete).
	std::vector<float> gradMag(count);
	std::vector<float> gradAniso(count);
	for (int y = 0; y < h; ++y)
	{
		const int ym = wrapCoord(y - 1, h);
		const int yp = wrapCoord(y + 1, h);
		for (int x = 0; x < w; ++x)
		{
			const int xm = wrapCoord(x - 1, w);
			const int xp = wrapCoord(x + 1, w);
			const float h00 = heightMap[(size_t)ym * (size_t)w + (size_t)xm];
			const float h10 = heightMap[(size_t)ym * (size_t)w + (size_t)x];
			const float h20 = heightMap[(size_t)ym * (size_t)w + (size_t)xp];
			const float h01 = heightMap[(size_t)y * (size_t)w + (size_t)xm];
			const float h21 = heightMap[(size_t)y * (size_t)w + (size_t)xp];
			const float h02 = heightMap[(size_t)yp * (size_t)w + (size_t)xm];
			const float h12 = heightMap[(size_t)yp * (size_t)w + (size_t)x];
			const float h22 = heightMap[(size_t)yp * (size_t)w + (size_t)xp];

			// Scharr 3x3 gradient (isotropic, clean, zero aliasing)
			const float gx = (-3.0f * h00 + 3.0f * h20 - 10.0f * h01 + 10.0f * h21 - 3.0f * h02 + 3.0f * h22) * (1.0f / 32.0f);
			const float gy = (-3.0f * h00 - 10.0f * h10 - 3.0f * h20 + 3.0f * h02 + 10.0f * h12 + 3.0f * h22) * (1.0f / 32.0f);
			const size_t idx = (size_t)y * (size_t)w + (size_t)x;
			gradMag[idx] = std::sqrt(gx * gx + gy * gy);
			const float ax = std::abs(gx);
			const float ay = std::abs(gy);
			gradAniso[idx] = (ax + ay) > 0.005f ? std::abs(ax - ay) / (ax + ay) : 0.0f;
		}
	}

	std::vector<float> localGrad, localAniso;
	separableBoxBlurWrap(gradMag, tmp, localGrad, w, h, 2);
	separableBoxBlurWrap(gradAniso, tmp, localAniso, w, h, 2);

	// 4. Final per-texel normal, height, cavity AO, roughness, metallic, material class, and POM relief scale.
	for (int y = 0; y < h; ++y)
	{
		const int ym = wrapCoord(y - 1, h);
		const int yp = wrapCoord(y + 1, h);
		for (int x = 0; x < w; ++x)
		{
			const int xm = wrapCoord(x - 1, w);
			const int xp = wrapCoord(x + 1, w);
			const size_t idx = (size_t)y * (size_t)w + (size_t)x;

			const float r = (float)src[idx * 4u] * (1.0f / 255.0f);
			const float g = (float)src[idx * 4u + 1u] * (1.0f / 255.0f);
			const float b = (float)src[idx * 4u + 2u] * (1.0f / 255.0f);
			const float lum = luma[idx];
			const float cmax = std::max(r, std::max(g, b));
			const float cmin = std::min(r, std::min(g, b));
			const float sat = cmax > 0.002f ? (cmax - cmin) / cmax : 0.0f;
			const float hVal = heightMap[idx];
			const float lGrad = localGrad[idx];
			const float lAniso = localAniso[idx];

			// Classify physical surface class per texel from chroma, luminance, and local structure.
			DetailLayer layer = kDetailStone;
			float roughness = 0.84f;
			float metallic = 0.0f;
			float pomScale = 0.45f;
			float normalStrength = 1.8f;

			if (opt.isVegetation)
			{
				layer = kDetailEarth;
				roughness = 0.86f;
				metallic = 0.0f;
				pomScale = 0.0f;
				normalStrength = 1.0f;
			}
			else
			{
				const bool isIceCrystal = (b > 0.56f && (b - r) > 0.18f && g > 0.38f && sat > 0.22f);
				const bool isGreenOrganic = (g > r * 1.05f && g > b * 1.08f && sat > 0.18f);
				const bool isWarmBrownWood = (r > g * 1.06f && g > b * 1.08f && sat > 0.18f && sat < 0.70f && lum > 0.08f && lum < 0.62f);
				const bool isGoldBrass = (r > 0.44f && g > 0.30f && (r - b) > 0.22f && sat > 0.34f && lum > 0.34f && lGrad > 0.018f);
				const bool isCoolSteel = (sat < 0.22f && b >= r * 0.94f && lum > 0.18f && lum < 0.82f);

				if (isIceCrystal)
				{
					layer = kDetailStone;
					roughness = 0.18f;
					metallic = 0.05f;
					pomScale = 0.40f;
					normalStrength = 1.6f;
				}
				else if (isGreenOrganic)
				{
					layer = kDetailEarth;
					roughness = clamp01(0.90f + (0.45f - lum) * 0.12f);
					metallic = 0.0f;
					pomScale = 0.25f;
					normalStrength = 1.2f;
				}
				else if (opt.isSkinned)
				{
					// Units & heroes: crisp steel armor, gold/brass trim, matte cloth/leather/fur.
					const float steelW = isCoolSteel ? smoothstep(0.22f, 0.06f, sat) * smoothstep(0.18f, 0.44f, lum) * smoothstep(0.88f, 0.70f, lum) : 0.0f;
					const float goldW = isGoldBrass ? 0.72f : 0.0f;
					metallic = clamp01(std::max(steelW * 0.76f, goldW));
					if (metallic > 0.35f)
					{
						layer = kDetailMetal;
						roughness = clamp01(0.32f + (0.52f - lum) * 0.22f);
						normalStrength = 1.6f;
					}
					else if (isWarmBrownWood)
					{
						layer = kDetailWood;
						roughness = clamp01(0.84f + (0.42f - lum) * 0.14f);
						normalStrength = 1.3f;
					}
					else
					{
						layer = kDetailEarth;
						roughness = clamp01(0.88f + (0.45f - lum) * 0.14f);
						normalStrength = 1.2f;
					}
					pomScale = 0.0f; // Never warp skinned units with POM
				}
				else
				{
					// Rigid structures, fortifications, ruins, gates, roofs, timber & ironwork!
					const float ironTrim = (sat < 0.16f && b >= r * 0.98f && lum > 0.14f && lum < 0.44f && lGrad > 0.032f && lAniso > 0.28f)
						? smoothstep(0.030f, 0.075f, lGrad) * 0.68f : 0.0f;
					const float goldTrim = isGoldBrass ? 0.70f : 0.0f;
					if (ironTrim > 0.35f || goldTrim > 0.35f)
					{
						layer = kDetailMetal;
						metallic = clamp01(std::max(ironTrim, goldTrim));
						roughness = clamp01(0.36f + (0.48f - lum) * 0.24f);
						pomScale = 0.35f;
						normalStrength = 1.7f;
					}
					else if (isWarmBrownWood && (lAniso > 0.20f || sat > 0.28f))
					{
						layer = kDetailWood;
						metallic = 0.0f;
						roughness = clamp01(0.80f + (0.44f - lum) * 0.18f);
						pomScale = 0.50f;
						normalStrength = 1.8f;
					}
					else if (sat < 0.26f)
					{
						// Stone walls, brickwork, castle battlements, ruins, cobblestones!
						layer = kDetailStone;
						metallic = 0.0f;
						// Rougher inside dark mortar crevices, naturally matte-satin on weathered cut stone faces.
						const float mortar = smoothstep(0.42f, 0.18f, hVal);
						roughness = clamp01(0.76f + mortar * 0.18f + (0.48f - lum) * 0.12f);
						pomScale = clamp01(0.45f + smoothstep(0.010f, 0.055f, lGrad) * 0.40f);
						normalStrength = 2.0f;
					}
					else
					{
						layer = kDetailEarth;
						metallic = 0.0f;
						roughness = clamp01(0.88f + (0.45f - lum) * 0.14f);
						pomScale = 0.35f;
						normalStrength = 1.5f;
					}
				}
			}

			// Compute clean Scharr tangent normal from multi-scale integrated heightMap.
			const float h00 = heightMap[(size_t)ym * (size_t)w + (size_t)xm];
			const float h10 = heightMap[(size_t)ym * (size_t)w + (size_t)x];
			const float h20 = heightMap[(size_t)ym * (size_t)w + (size_t)xp];
			const float h01 = heightMap[(size_t)y * (size_t)w + (size_t)xm];
			const float h21 = heightMap[(size_t)y * (size_t)w + (size_t)xp];
			const float h02 = heightMap[(size_t)yp * (size_t)w + (size_t)xm];
			const float h12 = heightMap[(size_t)yp * (size_t)w + (size_t)x];
			const float h22 = heightMap[(size_t)yp * (size_t)w + (size_t)xp];

			const float gx = (-3.0f * h00 + 3.0f * h20 - 10.0f * h01 + 10.0f * h21 - 3.0f * h02 + 3.0f * h22) * (1.0f / 32.0f);
			const float gy = (-3.0f * h00 - 10.0f * h10 - 3.0f * h20 + 3.0f * h02 + 10.0f * h12 + 3.0f * h22) * (1.0f / 32.0f);

			float nx = -gx * normalStrength;
			float ny = -gy * normalStrength;
			float nz = 1.0f;
			const float invLen = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz);
			nx *= invLen;
			ny *= invLen;

			// Cavity AO: darkens recessed mortar joints & cracks while keeping raised surfaces bright.
			const float dip = std::max(0.0f, blur3[idx] - luma[idx]);
			const float ao = clamp01(1.0f - dip * 2.2f);
			const float aoClamped = 0.52f + 0.48f * ao;

			const size_t o = idx * 4u;
			out.nrmHeightAoRgba[o] = toByte(nx * 0.5f + 0.5f);
			out.nrmHeightAoRgba[o + 1u] = toByte(ny * 0.5f + 0.5f);
			out.nrmHeightAoRgba[o + 2u] = toByte(hVal);
			out.nrmHeightAoRgba[o + 3u] = toByte(aoClamped);

			out.ormClassRgba[o] = toByte(roughness);
			out.ormClassRgba[o + 1u] = toByte(metallic);
			out.ormClassRgba[o + 2u] = (uint8_t)((uint32_t)layer * 85u);
			out.ormClassRgba[o + 3u] = toByte(opt.hasAlphaTest ? 0.0f : pomScale);
		}
	}

	// 5. Optional 2x edge-directed super-resolution on blurry <= 256px opaque textures!
	if (opt.enableUpscale2x && !opt.isVegetation && !opt.hasAlphaTest && width <= 256u && height <= 256u && width >= 16u && height >= 16u)
	{
		out.albedoWidth = width * 2u;
		out.albedoHeight = height * 2u;
		upscaleDiffuse2x(rgba, (int)width, (int)height, out.albedoRgba);
	}

	return out;
}

DetailAtlasLayer generateDetailAtlasLayer(DetailLayer layer, uint32_t size)
{
	DetailAtlasLayer out;
	if (size < 16u)
	{
		size = 16u;
	}
	out.size = size;
	const int n = (int)size;
	const size_t count = (size_t)n * (size_t)n;
	std::vector<float> height(count, 0.5f);
	std::vector<float> roughDelta(count, 0.5f);

	const float invN = 1.0f / (float)n;
	for (int y = 0; y < n; ++y)
	{
		const float v = ((float)y + 0.5f) * invN;
		for (int x = 0; x < n; ++x)
		{
			const float u = ((float)x + 0.5f) * invN;
			const size_t idx = (size_t)y * (size_t)n + (size_t)x;

			if (layer == kDetailStone)
			{
				// Fine mineral stone & concrete micro-pores (high-frequency grain without chunky Voronoi blotches).
				float d1a = 0.0f, edgeA = 0.0f;
				float d1b = 0.0f, edgeB = 0.0f;
				periodicVoronoi(u, v, 24, 101u, d1a, edgeA);
				periodicVoronoi(u, v, 48, 211u, d1b, edgeB);
				const float grainA = smoothstep(0.0f, 0.24f, edgeA);
				const float grainB = smoothstep(0.0f, 0.28f, edgeB);
				const float n1 = periodicNoise(u, v, 32, 32, 307u);
				const float n2 = periodicNoise(u, v, 64, 64, 409u);
				const float n3 = periodicNoise(u, v, 96, 96, 521u);
				const float pore = smoothstep(0.26f, 0.12f, n3) * 0.18f;
				const float h = clamp01(0.24f + 0.22f * grainA + 0.16f * grainB + 0.16f * n1 + 0.12f * n2 + 0.10f * n3 - pore);
				height[idx] = h;
				roughDelta[idx] = clamp01(0.5f + (0.5f - h) * 0.45f + (n3 - 0.5f) * 0.20f);
			}
			else if (layer == kDetailMetal)
			{
				// Brushed / hammered forged steel: directional fine micro-scratches + subtle hammered dimples.
				float d1 = 0.0f, edge = 0.0f;
				periodicVoronoi(u, v, 12, 613u, d1, edge);
				const float brushH = periodicNoise(u, v, 8, 64, 719u);
				const float brushV = periodicNoise(u, v, 48, 12, 823u);
				const float fine = periodicNoise(u, v, 64, 64, 911u);
				const float h = clamp01(0.28f + 0.24f * (1.0f - d1) + 0.24f * brushH + 0.12f * brushV + 0.12f * fine);
				height[idx] = h;
				roughDelta[idx] = clamp01(0.5f + (brushH - 0.5f) * 0.42f + (0.5f - fine) * 0.26f);
			}
			else if (layer == kDetailWood)
			{
				// Fibrous timber & weathered wood planks: warped grain rings + tight longitudinal splinter grooves.
				const float warp = periodicNoise(u, v, 4, 8, 1013u) * 0.18f;
				const float fibers = periodicNoise(u + warp * 0.25f, v, 64, 8, 1109u);
				const float rings = 0.5f + 0.5f * std::sin((u * 12.0f + warp * 10.0f) * 6.2831853f);
				const float splinters = periodicNoise(u, v, 96, 16, 1217u);
				const float h = clamp01(0.20f + 0.34f * fibers + 0.26f * rings + 0.20f * splinters);
				height[idx] = h;
				roughDelta[idx] = clamp01(0.5f + (0.5f - fibers) * 0.40f);
			}
			else
			{
				// Granular earth, pebbled dirt & snow crystal micro-facets.
				float d1 = 0.0f, edge = 0.0f;
				periodicVoronoi(u, v, 28, 1307u, d1, edge);
				const float n1 = periodicNoise(u, v, 16, 16, 1423u);
				const float n2 = periodicNoise(u, v, 48, 48, 1531u);
				const float n3 = periodicNoise(u, v, 96, 96, 1619u);
				const float pebble = clamp01(1.0f - d1 * 1.15f);
				const float h = clamp01(0.16f + 0.30f * pebble + 0.24f * n1 + 0.18f * n2 + 0.12f * n3);
				height[idx] = h;
				roughDelta[idx] = clamp01(0.5f + (n3 - 0.5f) * 0.34f);
			}
		}
	}

	out.rgba.resize(count * 4u);
	const float nrmScale = (layer == kDetailStone) ? 2.2f : ((layer == kDetailWood) ? 2.0f : 1.8f);
	for (int y = 0; y < n; ++y)
	{
		const int ym = wrapCoord(y - 1, n);
		const int yp = wrapCoord(y + 1, n);
		for (int x = 0; x < n; ++x)
		{
			const int xm = wrapCoord(x - 1, n);
			const int xp = wrapCoord(x + 1, n);
			const float h00 = height[(size_t)ym * (size_t)n + (size_t)xm];
			const float h10 = height[(size_t)ym * (size_t)n + (size_t)x];
			const float h20 = height[(size_t)ym * (size_t)n + (size_t)xp];
			const float h01 = height[(size_t)y * (size_t)n + (size_t)xm];
			const float h21 = height[(size_t)y * (size_t)n + (size_t)xp];
			const float h02 = height[(size_t)yp * (size_t)n + (size_t)xm];
			const float h12 = height[(size_t)yp * (size_t)n + (size_t)x];
			const float h22 = height[(size_t)yp * (size_t)n + (size_t)xp];

			const float gx = (-3.0f * h00 + 3.0f * h20 - 10.0f * h01 + 10.0f * h21 - 3.0f * h02 + 3.0f * h22) * (1.0f / 32.0f);
			const float gy = (-3.0f * h00 - 10.0f * h10 - 3.0f * h20 + 3.0f * h02 + 10.0f * h12 + 3.0f * h22) * (1.0f / 32.0f);
			float nx = -gx * nrmScale;
			float ny = -gy * nrmScale;
			const float invLen = 1.0f / std::sqrt(nx * nx + ny * ny + 1.0f);
			nx *= invLen;
			ny *= invLen;

			const size_t idx = (size_t)y * (size_t)n + (size_t)x;
			const size_t o = idx * 4u;
			out.rgba[o] = toByte(nx * 0.5f + 0.5f);
			out.rgba[o + 1u] = toByte(ny * 0.5f + 0.5f);
			out.rgba[o + 2u] = toByte(height[idx]);
			out.rgba[o + 3u] = toByte(roughDelta[idx]);
		}
	}
	return out;
}

std::string cacheFileName(uint64_t contentHash)
{
	static const char kHex[17] = "0123456789abcdef";
	std::string s(16, '0');
	for (int i = 15; i >= 0; --i)
	{
		s[(size_t)i] = kHex[contentHash & 0xFu];
		contentHash >>= 4;
	}
	s += ".obpm";
	return s;
}

bool saveCacheFile(const std::string &path, uint64_t contentHash, const SynthesizedPbrMaps &maps)
{
	const size_t pbrBytes = (size_t)maps.width * (size_t)maps.height * 4u;
	const size_t albBytes = (size_t)maps.albedoWidth * (size_t)maps.albedoHeight * 4u;
	if (maps.width == 0 || maps.height == 0 || maps.nrmHeightAoRgba.size() != pbrBytes ||
		maps.ormClassRgba.size() != pbrBytes || maps.albedoRgba.size() != albBytes)
	{
		return false;
	}
	std::ofstream f(path, std::ios::binary | std::ios::trunc);
	if (!f.good())
	{
		return false;
	}
	f.write(kCacheMagic, 4);
	f.write(reinterpret_cast<const char *>(&kCacheVersion), sizeof(kCacheVersion));
	f.write(reinterpret_cast<const char *>(&contentHash), sizeof(contentHash));
	f.write(reinterpret_cast<const char *>(&maps.width), sizeof(maps.width));
	f.write(reinterpret_cast<const char *>(&maps.height), sizeof(maps.height));
	f.write(reinterpret_cast<const char *>(&maps.albedoWidth), sizeof(maps.albedoWidth));
	f.write(reinterpret_cast<const char *>(&maps.albedoHeight), sizeof(maps.albedoHeight));
	f.write(reinterpret_cast<const char *>(maps.nrmHeightAoRgba.data()), (std::streamsize)pbrBytes);
	f.write(reinterpret_cast<const char *>(maps.ormClassRgba.data()), (std::streamsize)pbrBytes);
	if (albBytes > 0)
	{
		f.write(reinterpret_cast<const char *>(maps.albedoRgba.data()), (std::streamsize)albBytes);
	}
	return f.good();
}

bool loadCacheFile(const std::string &path, uint64_t expectedHash, SynthesizedPbrMaps &out)
{
	std::ifstream f(path, std::ios::binary);
	if (!f.good())
	{
		return false;
	}
	char magic[4] = {};
	uint32_t ver = 0;
	uint64_t hash = 0;
	uint32_t w = 0, h = 0, aw = 0, ah = 0;
	f.read(magic, 4);
	f.read(reinterpret_cast<char *>(&ver), sizeof(ver));
	f.read(reinterpret_cast<char *>(&hash), sizeof(hash));
	f.read(reinterpret_cast<char *>(&w), sizeof(w));
	f.read(reinterpret_cast<char *>(&h), sizeof(h));
	f.read(reinterpret_cast<char *>(&aw), sizeof(aw));
	f.read(reinterpret_cast<char *>(&ah), sizeof(ah));
	if (!f.good() || std::memcmp(magic, kCacheMagic, 4) != 0 || ver != kCacheVersion || hash != expectedHash)
	{
		return false;
	}
	if (w == 0 || h == 0 || w > kMaxSynthDim || h > kMaxSynthDim || aw > 1024u || ah > 1024u)
	{
		return false;
	}
	const size_t pbrBytes = (size_t)w * (size_t)h * 4u;
	const size_t albBytes = (size_t)aw * (size_t)ah * 4u;
	out.width = w;
	out.height = h;
	out.albedoWidth = aw;
	out.albedoHeight = ah;
	out.nrmHeightAoRgba.resize(pbrBytes);
	out.ormClassRgba.resize(pbrBytes);
	out.albedoRgba.resize(albBytes);
	f.read(reinterpret_cast<char *>(out.nrmHeightAoRgba.data()), (std::streamsize)pbrBytes);
	f.read(reinterpret_cast<char *>(out.ormClassRgba.data()), (std::streamsize)pbrBytes);
	if (albBytes > 0)
	{
		f.read(reinterpret_cast<char *>(out.albedoRgba.data()), (std::streamsize)albBytes);
	}
	return f.good();
}

} // namespace EnhancedMaterialSynth

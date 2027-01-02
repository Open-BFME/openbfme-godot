// OpenBFME. GPL-3.0.
// See GodotPackedTexture.h.

#include "GodotDevice/GodotPackedTexture.h"

#include "Common/BfmeGame.h"
#include "Libraries/Source/Apt/AptLoad.h"

#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>

#include <cstring>
#include <vector>

namespace godot
{
namespace
{
// Both editions' presentation: the decoded streams are RGBA8. Exhaustive checks
// against Godot 4.7.2's C++ Image get_pixel/set_pixel operation establish that
// its float colour product stores floor(a*b/255), with the companion alpha
// replacing the colour alpha. Work on bytes to avoid three ABI calls per texel.
bool mergePackedRgba8(const Ref<Image> &image, const Ref<Image> &mask)
{
	PackedByteArray pixels = image->get_data();
	const PackedByteArray maskPixels = mask->get_data();
	const int64_t bytes = pixels.size();
	if (maskPixels.size() != bytes)
	{
		UtilityFunctions::push_error("Packed texture RGBA8 image and mask byte counts differ");
		return false;
	}
	uint8_t *out = pixels.ptrw();
	const uint8_t *in = maskPixels.ptr();
	for (int64_t i = 0; i < bytes; i += 4)
	{
		out[i] = (uint8_t)((unsigned(out[i]) * in[i]) / 255u);
		out[i + 1] = (uint8_t)((unsigned(out[i + 1]) * in[i + 1]) / 255u);
		out[i + 2] = (uint8_t)((unsigned(out[i + 2]) * in[i + 2]) / 255u);
		out[i + 3] = in[i + 3];
	}
	image->set_data(image->get_width(), image->get_height(), false, Image::FORMAT_RGBA8, pixels);
	return true;
}
} // namespace

// RotWK / BFME2: a .dds is a DDS, anything else a TGA. BFME1 mounted only (docs/BFME1.md): the bytes' signature decides, as in BFME1's own loader
// (Open-BFME-1 Rva0090C2F0InnerLoad.cpp, 0x0090CD00: D3DXGetImageInfoFromFileInMemory and D3DXCreateTextureFromFileInMemoryEx get the file's bytes, not
// its name). Its installs carry PNG / JPEG files, some under .dds names (community PR #36), and its Textures.big 15 TGAs under .dds names: the Palantir's
// globe (PalantirA), two blob shadows (ShadowI, ShadowSpider2), EXCracks, the AptComponents sheets and Barad-dur's light maps (S3_*). A TGA has no
// signature at its start, so it is what is left; Godot's reader refuses bytes that are none.
Error decodeRetailTexture(const Ref<Image> &image, const PackedByteArray &buffer, bool dds)
{
	if (bfme1Mounted())
	{
		static const unsigned char png[] = { 137, 80, 78, 71, 13, 10, 26, 10 };
		if (buffer.size() >= 8 && std::memcmp(buffer.ptr(), png, sizeof(png)) == 0)
		{
			return image->load_png_from_buffer(buffer);
		}
		if (buffer.size() >= 3 && buffer[0] == 0xff && buffer[1] == 0xd8 && buffer[2] == 0xff)
		{
			return image->load_jpg_from_buffer(buffer);
		}
		dds = buffer.size() >= 4 && std::memcmp(buffer.ptr(), "DDS ", 4) == 0;
	}
	return dds ? image->load_dds_from_buffer(buffer) : image->load_tga_from_buffer(buffer);
}

// lane UI-2: a texture the install packs under another extension, in RotWK's order (RW 0x530D29: the requested name's stem with .dds, else .tga,
// else .jpg, and with a .jpg also <stem>.png as a second stream). The .tga is the caller's (AptTextureStore). INFERENCE [S-1482]: the .png is the
// .jpg's alpha (its colour is white in the corpus: ScrollShroud.png is white RGBA with the corner alpha) - its alpha replaces the picture's, its
// colour multiplies it; how the loader merges the two streams was not read.
Ref<godot::Image> loadPackedTexture(AptFileSource &source, const std::string &stem, bool *pairedPng, const PackedByteArray *preloadedJpg)
{
	*pairedPng = false;
	auto read = [&](const std::string &path, PackedByteArray &out) {
		std::vector<std::uint8_t> bytes;
		std::string err;
		if (!source.readFile(path, bytes, &err))
		{
			return false;
		}
		out.resize((int64_t)bytes.size());
		memcpy(out.ptrw(), bytes.data(), bytes.size());
		return true;
	};
	PackedByteArray data;
	Ref<godot::Image> image;
	image.instantiate();
	if (read(stem + ".dds", data))
	{
		return image->load_dds_from_buffer(data) == OK ? image : Ref<godot::Image>();
	}
	if ((!preloadedJpg && !read(stem + ".jpg", data)) || image->load_jpg_from_buffer(preloadedJpg ? *preloadedJpg : data) != OK)
	{
		return Ref<godot::Image>();
	}
	image->convert(godot::Image::FORMAT_RGBA8);
	PackedByteArray pngData;
	Ref<godot::Image> png;
	png.instantiate();
	if (source.fileExists(stem + ".png"))
	{
		// A missing companion is valid; an unreadable or corrupt companion is
		// a failed texture, not permission to silently discard its alpha.
		if (!read(stem + ".png", pngData) || png->load_png_from_buffer(pngData) != OK)
			return Ref<godot::Image>();
		png->convert(godot::Image::FORMAT_RGBA8);
		if (png->get_width() != image->get_width() || png->get_height() != image->get_height())
		{
			png->resize(image->get_width(), image->get_height(), godot::Image::INTERPOLATE_NEAREST);
		}
		if (!mergePackedRgba8(image, png))
			return Ref<godot::Image>();
		*pairedPng = true;
	}
	return image;
}
} // namespace godot

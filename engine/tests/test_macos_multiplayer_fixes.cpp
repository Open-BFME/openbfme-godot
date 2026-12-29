// OpenBFME unit tests: macOS multiplayer reliability fixes (AppleDouble/.DS_Store metadata handling,
// UDP send error reporting and broadcast enumeration, and arm64/x86_64 NaN/overflow terrain casts).
// GPL-3.0. No retail game files required.

#include "doctest.h"

#include "Common/InstallLocator.h"
#include "Common/LooseFileScan.h"
#include "Common/ModMount.h"
#include "Common/NumericState.h"
#include "Common/PathIO.h"
#include "Common/RetailArchivePolicy.h"
#include "GameClient/AssetPacks.h"
#include "GameClient/MapChunks.h"
#include "GameEngineDevice/W3DDevice/GameClient/WorldHeightMap.h"
#include "GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Map/TerrainPathfindSource.h"
#include "GameNetwork/ProfileIdentity.h"
#include "GameNetwork/Transport.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace
{
struct TempDir
{
	fs::path path;
	TempDir()
	{
		static std::atomic<int> counter{ 0 };
		const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
		path = fs::temp_directory_path() / ("openbfme-macos-mp-" + std::to_string(tick) + "-" + std::to_string(++counter));
		fs::create_directories(path);
	}
	~TempDir()
	{
		std::error_code ec;
		fs::remove_all(path, ec);
	}
};

void writeBytes(const fs::path &p, const std::vector<std::uint8_t> &bytes)
{
	fs::create_directories(p.parent_path());
	std::ofstream out(p, std::ios::binary | std::ios::trunc);
	REQUIRE(out.good());
	out.write(reinterpret_cast<const char *>(bytes.data()), (std::streamsize)bytes.size());
	REQUIRE(out.good());
}

void writeText(const fs::path &p, const std::string &text)
{
	writeBytes(p, std::vector<std::uint8_t>(text.begin(), text.end()));
}

// Minimal RFC 1740 AppleDouble header (magic 0x00051607, version 0x00020000, 16-byte filler, 0 entries).
std::vector<std::uint8_t> makeAppleDouble()
{
	return {
		0x00, 0x05, 0x16, 0x07,
		0x00, 0x02, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00
	};
}

WorldHeightMap makeHeightMapWithDistinctOrigin()
{
	WorldHeightMap m;
	m.m_width = 10;
	m.m_height = 10;
	m.m_borderSize = 2;
	m.m_dataSize = m.m_width * m.m_height;
	m.m_data.assign((size_t)m.m_dataSize, 160);
	m.m_data[0] = 40; // origin (0, 0) clipped height = 40 * MAP_HEIGHT_SCALE (25.0f)
	m.m_hasBlendTileData = true;
	m.m_tileNdxes.assign((size_t)m.m_dataSize, 0);
	m.m_blendTileNdxes.assign((size_t)m.m_dataSize, 0);
	m.m_extraBlendTileNdxes.assign((size_t)m.m_dataSize, 0);
	m.m_cliffInfoNdxes.assign((size_t)m.m_dataSize, 0);
	m.m_planeStride = (m.m_width + 7) / 8;
	m.m_cellCliffState.assign((size_t)m.m_planeStride * (size_t)m.m_height, 0);
	m.m_cellCliffState[0] = 0x01; // cell (0, 0) is a cliff; interior (2, 2) and edge (8, 8) are not
	m.m_blendedTiles.assign(1, TBlendTileInfo());
	m.m_cliffInfo.assign(1, TCliffInfo());
	m.m_numBlendedTiles = 1;
	m.m_numCliffInfo = 1;
	return m;
}
} // namespace

TEST_CASE("PathIO::isMacOSMetadataFile detects .DS_Store and verified AppleDouble sidecars only")
{
	TempDir tmp;
	const fs::path ds1 = tmp.path / ".DS_Store";
	const fs::path ds2 = tmp.path / ".ds_store";
	const fs::path ad = tmp.path / "._INI.big";
	const fs::path nonAd = tmp.path / "._fake.big";
	const fs::path normal = tmp.path / "INI.big";

	writeText(ds1, "Bud1");
	writeText(ds2, "Bud1");
	writeBytes(ad, makeAppleDouble());
	writeText(nonAd, "BIGFnot-appledouble");
	writeText(normal, "BIGFnormal");

	CHECK(PathIO::isMacOSMetadataFile(ds1));
	CHECK(PathIO::isMacOSMetadataFile(ds2));
	CHECK(PathIO::isMacOSMetadataFile(ad));
	CHECK_FALSE(PathIO::isMacOSMetadataFile(nonAd));
	CHECK_FALSE(PathIO::isMacOSMetadataFile(normal));
}

TEST_CASE("ModMount and SimulationData ignore .DS_Store and AppleDouble files but reject non-AppleDouble ._*.big")
{
	TempDir tmp;
	const fs::path modDir = tmp.path / "TestMod";
	writeText(modDir / "data" / "ini" / "unit.ini", "Object TestUnit\nEnd\n");

	ModOperand op;
	op.dir = modDir.u8string() + "/";
	ModMountOptions opts;
	opts.rotwkInstallRoot = (tmp.path / "install").u8string();
	fs::create_directories(opts.rotwkInstallRoot);

	Win32BIGFileSystem fsClean;
	const ModMountReport clean = MountRetailMod(fsClean, op, opts);
	REQUIRE(clean.ok);
	std::string simCleanDigest, simErr;
	size_t simCleanFiles = 0;
	REQUIRE(SimulationData::digest(fsClean, simCleanDigest, &simErr, &simCleanFiles));
	CHECK(simCleanFiles == 1);

	// Drop macOS Finder metadata and AppleDouble sidecars into the folder mod.
	writeText(modDir / ".DS_Store", "Bud1");
	writeText(modDir / "data" / "ini" / ".DS_Store", "Bud1");
	writeBytes(modDir / "._Mod.big", makeAppleDouble());
	writeBytes(modDir / "data" / "ini" / "._unit.ini", makeAppleDouble());

	Win32BIGFileSystem fsMac;
	const ModMountReport withMac = MountRetailMod(fsMac, op, opts);
	REQUIRE(withMac.ok);
	CHECK(withMac.identity == clean.identity);
	CHECK(withMac.manifest == clean.manifest);
	std::string simMacDigest;
	size_t simMacFiles = 0;
	REQUIRE(SimulationData::digest(fsMac, simMacDigest, &simErr, &simMacFiles));
	CHECK(simMacDigest == simCleanDigest);
	CHECK(simMacFiles == simCleanFiles);

	// Non-AppleDouble ._*.big must still fail closed rather than be skipped.
	writeText(modDir / "._corrupt.big", "NOT_A_BIG_AND_NOT_APPLEDOUBLE");
	Win32BIGFileSystem fsBad;
	const ModMountReport withBad = MountRetailMod(fsBad, op, opts);
	CHECK_FALSE(withBad.ok);
	CHECK_FALSE(withBad.errors.empty());
}

TEST_CASE("LooseFileScan and AssetPacks ignore .DS_Store and AppleDouble files while failing closed on non-AppleDouble ._ files")
{
	TempDir tmp;
	const fs::path installDir = tmp.path / "install";
	writeBytes(installDir / "maps" / "._good.map", makeAppleDouble());
	std::vector<LooseFile> found;
	std::string err;
	REQUIRE(LooseFileScan::findLooseMaps(installDir.u8string(), found, &err));
	CHECK(found.empty());

	writeText(installDir / "maps" / "._real.map", "not-appledouble");
	REQUIRE(LooseFileScan::findLooseMaps(installDir.u8string(), found, &err));
	REQUIRE(found.size() == 1);
	CHECK(found[0].relativePath == "maps/._real.map");

	const fs::path packDir = tmp.path / "pack";
	writeText(packDir / "hero.dds", "DDS ");
	writeText(packDir / ".DS_Store", "Bud1");
	writeBytes(packDir / "._hero.w3d", makeAppleDouble());
	AssetPacks packs;
	std::vector<std::string> errors;
	CHECK(packs.addPack(packDir.u8string(), errors));
	CHECK(errors.empty());
	CHECK(packs.textureCount() == 1);
	CHECK(packs.modelCount() == 0);

	writeText(packDir / "._sneaky.exe", "MZ");
	AssetPacks packsBad;
	errors.clear();
	CHECK_FALSE(packsBad.addPack(packDir.u8string(), errors));
	CHECK(errors.size() == 1);
}

TEST_CASE("TerrainLogic and TerrainPathfindSource match x86 cvttss2si clipping on NaN and +Inf")
{
	const WorldHeightMap hm = makeHeightMapWithDistinctOrigin();
	MapChunks chunks;
	TerrainLogic terrain;
	terrain.init(hm, chunks);
	TerrainPathfindSource source(terrain, hm, chunks);

	const float nan = std::numeric_limits<float>::quiet_NaN();
	const float inf = std::numeric_limits<float>::infinity();
	const float expectedClippedHeight = 40.0f * MAP_HEIGHT_SCALE;

	CHECK(terrain.getGroundHeight(nan, nan) == expectedClippedHeight);
	CHECK(terrain.getGroundHeight(inf, inf) == expectedClippedHeight);
	CHECK(source.isCliffCell(nan, nan));
	CHECK(source.isCliffCell(inf, inf));
}

TEST_CASE("NumericState canonical environment, UDP send error reporting, and LocalBroadcastIPv4Addresses")
{
	NumericState::normalizeFloatingPointEnvironment();
	CHECK(NumericState::floatingPointEnvironmentIsCanonical());

	UDP closed;
	const std::uint8_t payload[4] = { 1, 2, 3, 4 };
	std::string err;
	CHECK_FALSE(closed.sendTo(NetAddress{ 0x7F000001u, 12345 }, payload, sizeof(payload), &err));
	CHECK(err == "UDP socket is closed");

	const std::vector<std::uint32_t> broadcasts = LocalBroadcastIPv4Addresses();
	std::set<std::uint32_t> unique;
	for (std::uint32_t ip : broadcasts)
	{
		CHECK(ip != 0u);
		CHECK(ip != 0xFFFFFFFFu);
		CHECK(unique.insert(ip).second);
	}
}

TEST_CASE("InstallLocator::checkInstall, DetectRetailLanguageOfInstall, and MountInstallOverlay ignore AppleDouble sidecars")
{
	TempDir tmp;
	const fs::path installDir = tmp.path / "rotwk";
	writeText(installDir / "INI.big", "dummy");
	writeText(installDir / "lang" / "German.big", "dummy");
	writeBytes(installDir / "._INI.big", makeAppleDouble());
	writeBytes(installDir / "lang" / "._German.big", makeAppleDouble());

	// DetectRetailLanguageOfInstall ignores lang/._German.big and resolves German.
	CHECK(DetectRetailLanguageOfInstall(installDir.u8string()) == "German");

	// InstallLocator::checkInstall ignores ._INI.big and lang/._German.big (neither listed as unknown).
	RetailArchivePolicy policy;
	policy.game = "rotwk";
	policy.patch = "2.01";
	policy.archives.push_back(RetailArchiveEntry{ "INI.big", "00000000000000000000000000000000", 5 });
	RetailArchiveEntry langEntry{ "lang/English.big", "00000000000000000000000000000000", 5 };
	langEntry.language = "EN";
	policy.archives.push_back(langEntry);
	const InstallLocator::InstallCheck cleanCheck = InstallLocator::checkInstall("rotwk", installDir.u8string(), policy, nullptr);
	CHECK(cleanCheck.language == "German");
	CHECK(cleanCheck.unknown.empty());

	// Non-AppleDouble ._fake.big must still be reported as unknown.
	writeText(installDir / "._fake.big", "not-appledouble");
	const InstallLocator::InstallCheck badCheck = InstallLocator::checkInstall("rotwk", installDir.u8string(), policy, nullptr);
	CHECK(badCheck.unknown == std::vector<std::string>{ "._fake.big" });

	// MountInstallOverlay ignores .DS_Store and AppleDouble ._Overlay.big, and fails closed on non-AppleDouble ._corrupt.big.
	const fs::path overlayDir = tmp.path / "overlay";
	// Minimal valid empty BIGF archive (magic "BIGF", total size 16 LE, 0 entries BE, header end 16 BE).
	const std::vector<std::uint8_t> emptyBig = {
		'B', 'I', 'G', 'F', 16, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 16
	};
	writeBytes(overlayDir / "Overlay.big", emptyBig);
	writeText(overlayDir / ".DS_Store", "Bud1");
	writeBytes(overlayDir / "._Overlay.big", makeAppleDouble());

	RetailMountReport retail;
	retail.ok = true;
	ModMountOptions opts;
	Win32BIGFileSystem overlayCleanFs;
	const ModMountReport overlayClean = MountInstallOverlay(overlayCleanFs, retail, overlayDir.u8string(), opts);
	REQUIRE(overlayClean.ok);
	CHECK(overlayClean.archives.size() == 1);
	CHECK(overlayClean.archives[0].canonicalPath == "Overlay.big");
	CHECK(overlayClean.notes.empty());

	writeText(overlayDir / "._corrupt.big", "NOT_A_BIG_AND_NOT_APPLEDOUBLE");
	Win32BIGFileSystem overlayBadFs;
	const ModMountReport overlayBad = MountInstallOverlay(overlayBadFs, retail, overlayDir.u8string(), opts);
	CHECK_FALSE(overlayBad.ok);
	CHECK_FALSE(overlayBad.errors.empty());
}

// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
// See Common/RetailReplay.h.

#include "Common/RetailReplay.h"

#include "Common/PathIO.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <sstream>

namespace
{
const char kMagic[8] = { 'B', 'F', 'M', 'E', '2', 'R', 'P', 'L' };
constexpr std::int64_t kInt32Min = -(std::int64_t(1) << 31);
constexpr std::int64_t kInt32Max = (std::int64_t(1) << 31) - 1;

bool failWith(std::string *error, const std::string &why)
{
	if (error)
	{
		*error = why;
	}
	return false;
}

std::string hexOffset(std::size_t off)
{
	static const char kDigits[] = "0123456789abcdef";
	std::string rev;
	std::size_t v = off;
	do
	{
		rev.push_back(kDigits[v & 0xFu]);
		v >>= 4;
	} while (v != 0);
	std::reverse(rev.begin(), rev.end());
	return "0x" + rev;
}

class BinReader
{
public:
	BinReader(const std::uint8_t *data, std::size_t size, std::size_t pos = 0)
		: m_data(data)
		, m_size(size)
		, m_pos(pos)
	{
	}

	std::size_t pos() const { return m_pos; }
	std::size_t size() const { return m_size; }
	std::size_t remaining() const { return m_pos <= m_size ? m_size - m_pos : 0; }
	bool atEnd() const { return m_pos >= m_size; }

	bool take(std::size_t n, const std::uint8_t *&ptr)
	{
		if (n > remaining())
		{
			return false;
		}
		ptr = m_data + m_pos;
		m_pos += n;
		return true;
	}

	bool u8(std::uint8_t &out)
	{
		const std::uint8_t *p = nullptr;
		if (!take(1, p))
		{
			return false;
		}
		out = p[0];
		return true;
	}

	bool u16(std::uint16_t &out)
	{
		const std::uint8_t *p = nullptr;
		if (!take(2, p))
		{
			return false;
		}
		out = (std::uint16_t)p[0] | ((std::uint16_t)p[1] << 8);
		return true;
	}

	bool u32(std::uint32_t &out)
	{
		const std::uint8_t *p = nullptr;
		if (!take(4, p))
		{
			return false;
		}
		out = (std::uint32_t)p[0] | ((std::uint32_t)p[1] << 8) | ((std::uint32_t)p[2] << 16) | ((std::uint32_t)p[3] << 24);
		return true;
	}

	bool i32(std::int32_t &out)
	{
		std::uint32_t u = 0;
		if (!u32(u))
		{
			return false;
		}
		std::memcpy(&out, &u, sizeof(out));
		return true;
	}

	bool wstr(std::u16string &out)
	{
		out.clear();
		for (;;)
		{
			std::uint16_t ch = 0;
			if (!u16(ch))
			{
				return false;
			}
			if (ch == 0)
			{
				return true;
			}
			out.push_back((char16_t)ch);
		}
	}

	bool astr(std::string &out)
	{
		out.clear();
		for (std::size_t i = m_pos; i < m_size; ++i)
		{
			if (m_data[i] == 0)
			{
				out.assign(reinterpret_cast<const char *>(m_data + m_pos), i - m_pos);
				m_pos = i + 1;
				return true;
			}
		}
		return false;
	}

private:
	const std::uint8_t *m_data = nullptr;
	std::size_t m_size = 0;
	std::size_t m_pos = 0;
};

// Pure integer IEEE-754 single-precision finiteness check (no <cmath> / FP ops in audited simulation code).
bool isFiniteFloat32Bits(std::uint32_t bits)
{
	return (bits & 0x7F800000u) != 0x7F800000u;
}

float bitsToFloat32(std::uint32_t bits)
{
	float f = 0.0f;
	std::memcpy(&f, &bits, sizeof(f));
	return f;
}

bool parseStrictDec(const std::string &text, const std::string &what, std::int64_t minVal, std::int64_t maxVal, std::int32_t &out, std::string *error)
{
	if (text.empty())
	{
		return failWith(error, what + ": '' is not a decimal integer");
	}
	std::size_t i = 0;
	bool neg = false;
	if (text[0] == '-')
	{
		neg = true;
		i = 1;
	}
	if (i >= text.size())
	{
		return failWith(error, what + ": '" + text + "' is not a decimal integer");
	}
	std::uint64_t mag = 0;
	const std::uint64_t limit = neg ? (std::uint64_t(1) << 31) : ((std::uint64_t(1) << 31) - 1);
	for (; i < text.size(); ++i)
	{
		const char c = text[i];
		if (c < '0' || c > '9')
		{
			return failWith(error, what + ": '" + text + "' is not a decimal integer");
		}
		mag = mag * 10u + (std::uint64_t)(c - '0');
		if (mag > limit)
		{
			return failWith(error, what + ": '" + text + "' overflows signed 32-bit integer");
		}
	}
	const std::int64_t val = neg ? (mag == (std::uint64_t(1) << 31) ? kInt32Min : -(std::int64_t)mag) : (std::int64_t)mag;
	const std::int64_t lo = std::max(minVal, kInt32Min);
	const std::int64_t hi = std::min(maxVal, kInt32Max);
	if (val < lo || val > hi)
	{
		return failWith(error, what + ": " + std::to_string(val) + " is outside " + std::to_string(lo) + ".." + std::to_string(hi));
	}
	out = (std::int32_t)val;
	return true;
}

bool parseStrictHex(const std::string &text, const std::string &what, std::size_t maxDigits, std::uint32_t &out, std::string *error)
{
	if (text.empty() || text.size() > maxDigits)
	{
		return failWith(error, what + ": '" + text + "' is not 1.." + std::to_string(maxDigits) + " hex digits");
	}
	std::uint32_t val = 0;
	for (char c : text)
	{
		std::uint32_t d = 0;
		if (c >= '0' && c <= '9')
		{
			d = (std::uint32_t)(c - '0');
		}
		else if (c >= 'a' && c <= 'f')
		{
			d = 10u + (std::uint32_t)(c - 'a');
		}
		else if (c >= 'A' && c <= 'F')
		{
			d = 10u + (std::uint32_t)(c - 'A');
		}
		else
		{
			return failWith(error, what + ": '" + text + "' is not 1.." + std::to_string(maxDigits) + " hex digits");
		}
		val = (val << 4) | d;
	}
	out = val;
	return true;
}

bool parseStrictFlag(char ch, const std::string &what, bool &out, std::string *error)
{
	if (ch == 'T')
	{
		out = true;
		return true;
	}
	if (ch == 'F')
	{
		out = false;
		return true;
	}
	return failWith(error, what + ": '" + std::string(1, ch) + "' is not T or F");
}

std::vector<std::string> splitExact(const std::string &s, char delim)
{
	std::vector<std::string> parts;
	std::size_t start = 0;
	for (;;)
	{
		const std::size_t pos = s.find(delim, start);
		if (pos == std::string::npos)
		{
			parts.push_back(s.substr(start));
			break;
		}
		parts.push_back(s.substr(start, pos - start));
		start = pos + 1;
	}
	return parts;
}

std::vector<std::string> splitWhitespace(const std::string &s)
{
	std::vector<std::string> out;
	std::size_t i = 0;
	while (i < s.size())
	{
		while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n'))
		{
			++i;
		}
		const std::size_t start = i;
		while (i < s.size() && s[i] != ' ' && s[i] != '\t' && s[i] != '\r' && s[i] != '\n')
		{
			++i;
		}
		if (i > start)
		{
			out.push_back(s.substr(start, i - start));
		}
	}
	return out;
}

std::string normalizeMapPath(std::string s)
{
	for (char &c : s)
	{
		if (c == '\\')
		{
			c = '/';
		}
		else if (c >= 'A' && c <= 'Z')
		{
			c = (char)(c - 'A' + 'a');
		}
	}
	while (!s.empty() && s.back() == '/')
	{
		s.pop_back();
	}
	return s;
}

std::u16string latin1ToUtf16(const std::string &s)
{
	std::u16string out;
	out.reserve(s.size());
	for (unsigned char c : s)
	{
		out.push_back((char16_t)c);
	}
	return out;
}

bool parseSlotRecord(const std::string &text, RetailReplaySlot &out, std::string *error)
{
	out = RetailReplaySlot();
	if (text == "X")
	{
		out.kind = RetailReplaySlot::Kind::Closed;
		return true;
	}
	if (text == "O")
	{
		out.kind = RetailReplaySlot::Kind::Open;
		return true;
	}
	if (!text.empty() && text[0] == 'H')
	{
		const std::vector<std::string> f = splitExact(text.substr(1), ',');
		if (f.size() != 11)
		{
			return failWith(error, "human slot '" + text + "': expected 11 fields, got " + std::to_string(f.size()));
		}
		if (f[3].size() != 2)
		{
			return failWith(error, "human slot '" + text + "': flags '" + f[3] + "' must be two T/F characters");
		}
		out.kind = RetailReplaySlot::Kind::Human;
		out.name = f[0];
		std::int32_t port = 0, color = 0, tpl = 0, startPos = 0, team = 0, handicap = 0, extra40 = 0, heroByte = 0;
		if (!parseStrictHex(f[1], "human slot '" + text + "' ip", 8, out.ip, error) ||
			!parseStrictDec(f[2], "human slot '" + text + "' port", 0, 65535, port, error) ||
			!parseStrictFlag(f[3][0], "human slot '" + text + "' accepted", out.accepted, error) ||
			!parseStrictFlag(f[3][1], "human slot '" + text + "' hasMap", out.hasMap, error) ||
			!parseStrictDec(f[4], "human slot '" + text + "' color", -1, kInt32Max, color, error) ||
			!parseStrictDec(f[5], "human slot '" + text + "' template", PLAYERTEMPLATE_OBSERVER, kInt32Max, tpl, error) ||
			!parseStrictDec(f[6], "human slot '" + text + "' start_pos", -1, kInt32Max, startPos, error) ||
			!parseStrictDec(f[7], "human slot '" + text + "' team", -1, kInt32Max, team, error) ||
			!parseStrictDec(f[8], "human slot '" + text + "' handicap", -100, 0, handicap, error) ||
			!parseStrictDec(f[9], "human slot '" + text + "' extra40", 0, 256, extra40, error) ||
			!parseStrictDec(f[10], "human slot '" + text + "' hero", -1, 255, heroByte, error))
		{
			return false;
		}
		out.port = port;
		out.color = color;
		out.playerTemplate = tpl;
		out.startPos = startPos;
		out.team = team;
		out.handicap = handicap;
		out.extra40 = extra40;
		out.heroByte = heroByte;
		return true;
	}
	if (!text.empty() && text[0] == 'C')
	{
		const std::vector<std::string> f = splitExact(text.substr(1), ',');
		if (f.size() != 7)
		{
			return failWith(error, "AI slot '" + text + "': expected level and 6 numeric fields, got " + std::to_string(f.size()));
		}
		if (f[0] == "E")
		{
			out.aiState = SLOT_EASY_AI;
		}
		else if (f[0] == "M")
		{
			out.aiState = SLOT_MED_AI;
		}
		else if (f[0] == "H")
		{
			out.aiState = SLOT_HARD_AI;
		}
		else if (f[0] == "B")
		{
			out.aiState = SLOT_BRUTAL_AI;
		}
		else
		{
			return failWith(error, "AI slot '" + text + "': level '" + f[0] + "' is not E/M/H/B");
		}
		out.kind = RetailReplaySlot::Kind::AI;
		std::int32_t color = 0, tpl = 0, startPos = 0, team = 0, handicap = 0, heroByte = 0;
		if (!parseStrictDec(f[1], "AI slot '" + text + "' color", -1, kInt32Max, color, error) ||
			!parseStrictDec(f[2], "AI slot '" + text + "' template", PLAYERTEMPLATE_OBSERVER, kInt32Max, tpl, error) ||
			!parseStrictDec(f[3], "AI slot '" + text + "' start_pos", -1, kInt32Max, startPos, error) ||
			!parseStrictDec(f[4], "AI slot '" + text + "' team", -1, kInt32Max, team, error) ||
			!parseStrictDec(f[5], "AI slot '" + text + "' handicap", -100, 0, handicap, error) ||
			!parseStrictDec(f[6], "AI slot '" + text + "' hero", -1, 255, heroByte, error))
		{
			return false;
		}
		out.color = color;
		out.playerTemplate = tpl;
		out.startPos = startPos;
		out.team = team;
		out.handicap = handicap;
		out.heroByte = heroByte;
		return true;
	}
	return failWith(error, "unknown slot record '" + text + "'");
}

// Argument byte width from RecorderClass::readArgument (BFME2-Rebuild RVA 0x0037AF88 / VA 0x0077AF88; same order as ZH & RotWK).
std::size_t retailArgByteWidth(std::uint8_t kind)
{
	switch (kind)
	{
		case ARGUMENTDATATYPE_INTEGER:     return 4;
		case ARGUMENTDATATYPE_REAL:        return 4;
		case ARGUMENTDATATYPE_BOOLEAN:     return 1;
		case ARGUMENTDATATYPE_OBJECTID:    return 4;
		case ARGUMENTDATATYPE_DRAWABLEID:  return 4;
		case ARGUMENTDATATYPE_TEAMID:      return 4;
		case ARGUMENTDATATYPE_LOCATION:    return 12;
		case ARGUMENTDATATYPE_PIXEL:       return 8;
		case ARGUMENTDATATYPE_PIXELREGION: return 16;
		case ARGUMENTDATATYPE_TIMESTAMP:   return 4;
		case ARGUMENTDATATYPE_WIDECHAR:    return 2;
		default:                           return 0; // retail readArgument reads 0 bytes for unknown arg type
	}
}

const char *retailArgTypeName(std::uint8_t kind)
{
	switch (kind)
	{
		case ARGUMENTDATATYPE_INTEGER:     return "int";
		case ARGUMENTDATATYPE_REAL:        return "real";
		case ARGUMENTDATATYPE_BOOLEAN:     return "bool";
		case ARGUMENTDATATYPE_OBJECTID:    return "object_id";
		case ARGUMENTDATATYPE_DRAWABLEID:  return "drawable_id";
		case ARGUMENTDATATYPE_TEAMID:      return "team_id";
		case ARGUMENTDATATYPE_LOCATION:    return "location";
		case ARGUMENTDATATYPE_PIXEL:       return "pixel";
		case ARGUMENTDATATYPE_PIXELREGION: return "pixel_region";
		case ARGUMENTDATATYPE_TIMESTAMP:   return "timestamp";
		case ARGUMENTDATATYPE_WIDECHAR:    return "widechar";
		default:                           return "unknown";
	}
}

struct DecodedRetailArg
{
	std::uint8_t kind = 0;
	std::int32_t i32 = 0;
	std::uint32_t u32 = 0;
	std::uint8_t u8 = 0;
	std::uint32_t fbits[3] = { 0, 0, 0 };
};
} // namespace

unsigned long long RetailReplayFile::convertedCommandCount() const
{
	unsigned long long n = 0;
	for (const auto &kv : frames)
	{
		n += kv.second.size();
	}
	return n;
}

bool RetailReplayFile::parseOptions(const std::string &text, RetailReplayOptions &out, std::string *error)
{
	static const char *const kRequiredKeys[] = { "M", "MC", "MS", "SD", "GSID", "GT", "SI", "GR", "S" };
	RetailReplayOptions parsed;
	std::set<std::string> seen;

	std::vector<std::string> parts = splitExact(text, ';');
	if (!parts.empty() && parts.back().empty())
	{
		parts.pop_back();
	}
	for (const std::string &part : parts)
	{
		const std::size_t eq = part.find('=');
		if (eq == std::string::npos)
		{
			return failWith(error, "game options: malformed field '" + part + "'");
		}
		const std::string key = part.substr(0, eq);
		const std::string val = part.substr(eq + 1);
		bool known = false;
		for (const char *req : kRequiredKeys)
		{
			if (key == req)
			{
				known = true;
				break;
			}
		}
		if (!known)
		{
			return failWith(error, "game options: unknown field '" + key + "'");
		}
		if (!seen.insert(key).second)
		{
			return failWith(error, "game options: duplicate field '" + key + "'");
		}
		if (key == "M")
		{
			if (val.size() <= 3)
			{
				return failWith(error, "game options: M='" + val + "' lacks a map path after the 3-digit contents mask");
			}
			if (!parseStrictHex(val.substr(0, 3), "game options M contents mask", 3, parsed.mapContentsMask, error))
			{
				return false;
			}
			parsed.mapPath = val.substr(3);
		}
		else if (key == "MC")
		{
			if (!parseStrictHex(val, "game options MC", 8, parsed.mapCrc, error))
			{
				return false;
			}
		}
		else if (key == "GSID")
		{
			if (!parseStrictHex(val, "game options GSID", 8, parsed.gsid, error))
			{
				return false;
			}
		}
		else if (key == "MS")
		{
			if (!parseStrictDec(val, "game options MS", 0, kInt32Max, parsed.mapSize, error))
			{
				return false;
			}
		}
		else if (key == "SD")
		{
			if (!parseStrictDec(val, "game options SD", kInt32Min, kInt32Max, parsed.seed, error))
			{
				return false;
			}
		}
		else if (key == "GT")
		{
			if (!parseStrictDec(val, "game options GT", kInt32Min, kInt32Max, parsed.gameType, error))
			{
				return false;
			}
		}
		else if (key == "SI")
		{
			if (!parseStrictDec(val, "game options SI", kInt32Min, kInt32Max, parsed.scenarioIndex, error))
			{
				return false;
			}
		}
		else if (key == "GR")
		{
			const std::vector<std::string> rules = splitWhitespace(val);
			if (rules.size() != (std::size_t)NUM_GAME_RULES)
			{
				return failWith(error, "game options: GR has " + std::to_string(rules.size()) + " values, expected " + std::to_string(NUM_GAME_RULES));
			}
			for (std::size_t i = 0; i < (std::size_t)NUM_GAME_RULES; ++i)
			{
				if (!parseStrictDec(rules[i], "game options GR", kInt32Min, kInt32Max, parsed.gameRules[i], error))
				{
					return false;
				}
			}
		}
		else if (key == "S")
		{
			std::vector<std::string> records = splitExact(val, ':');
			if (!records.empty() && records.back().empty())
			{
				records.pop_back();
			}
			if (records.size() != (std::size_t)LEGACY_MAX_SLOTS)
			{
				return failWith(error, "game options: S has " + std::to_string(records.size()) + " slot records, expected " + std::to_string(LEGACY_MAX_SLOTS));
			}
			for (std::size_t i = 0; i < (std::size_t)LEGACY_MAX_SLOTS; ++i)
			{
				if (!parseSlotRecord(records[i], parsed.slots[i], error))
				{
					return false;
				}
			}
		}
	}

	std::string missing;
	for (const char *req : kRequiredKeys)
	{
		if (seen.find(req) == seen.end())
		{
			if (!missing.empty())
			{
				missing += ", ";
			}
			missing += req;
		}
	}
	if (!missing.empty())
	{
		return failWith(error, "game options: missing field(s) " + missing);
	}
	out = std::move(parsed);
	return true;
}

bool RetailReplayFile::load(const std::string &path, RetailReplayFile &out, std::string *error)
{
	try
	{
		std::error_code ec;
		const auto file = PathIO::native(path);
		const std::uintmax_t size = std::filesystem::file_size(file, ec);
		std::ifstream in(file, std::ios::binary);
		if (ec || !in)
		{
			return failWith(error, "cannot open retail replay " + path);
		}
		if (size > kMaxBytes)
		{
			return failWith(error, "retail replay exceeds size limit of " + std::to_string(kMaxBytes) + " bytes");
		}
		std::vector<std::uint8_t> bytes((std::size_t)size);
		if (!bytes.empty() && !in.read(reinterpret_cast<char *>(bytes.data()), (std::streamsize)bytes.size()))
		{
			return failWith(error, "retail replay could not be read (truncated file)");
		}
		return parse(bytes, out, error);
	}
	catch (const std::exception &e)
	{
		return failWith(error, std::string("retail replay could not be read (") + e.what() + ")");
	}
}

bool RetailReplayFile::parse(const std::vector<std::uint8_t> &bytes, RetailReplayFile &out, std::string *error)
{
	if (bytes.size() > kMaxBytes)
	{
		return failWith(error, "retail replay exceeds size limit of " + std::to_string(kMaxBytes) + " bytes");
	}
	if (bytes.size() < sizeof(kMagic) || std::memcmp(bytes.data(), kMagic, sizeof(kMagic)) != 0)
	{
		return failWith(error, "not a retail BFME2/RotWK replay (bad magic; expected BFME2RPL)");
	}

	BinReader r(bytes.data(), bytes.size(), sizeof(kMagic));
	RetailReplayFile parsed;
	RetailReplayHeader &h = parsed.header;

	if (!r.u32(h.startTime) || !r.u32(h.endTime) || !r.u32(h.frameCount) || !r.u32(h.netCrcInterval) || !r.i32(h.desyncFrame) || !r.u8(h.flag0x1C))
	{
		return failWith(error, "truncated retail replay header (fixed fields)");
	}
	const std::uint8_t *discPtr = nullptr;
	if (!r.take((std::size_t)LEGACY_MAX_SLOTS, discPtr))
	{
		return failWith(error, "truncated retail replay header (disconnect flags)");
	}
	std::memcpy(h.playerDisconnected.data(), discPtr, (std::size_t)LEGACY_MAX_SLOTS);
	if (!r.wstr(h.replayName))
	{
		return failWith(error, "truncated retail replay header (replay_name)");
	}
	for (std::size_t i = 0; i < 8; ++i)
	{
		if (!r.u16(h.systemTime[i]))
		{
			return failWith(error, "truncated retail replay header (system_time)");
		}
	}
	if (!r.wstr(h.version) || !r.wstr(h.buildTime))
	{
		return failWith(error, "truncated retail replay header (version / build_time)");
	}
	if (!r.u32(h.iniCrc) || !r.u8(h.fastGamePlay) || !r.i32(h.startingMoney))
	{
		return failWith(error, "truncated retail replay header (ini_crc / starting_money)");
	}
	if (!r.astr(h.gameOptionsRaw))
	{
		return failWith(error, "unterminated game_options string in retail replay header");
	}
	const std::size_t localSlotOff = r.pos();
	std::string localSlotStr;
	if (!r.astr(localSlotStr))
	{
		return failWith(error, "unterminated local_slot string in retail replay header");
	}
	std::int32_t localSlotVal = -1;
	if (!parseStrictDec(localSlotStr, "local slot (offset " + hexOffset(localSlotOff) + ")", -1, LEGACY_MAX_SLOTS - 1, localSlotVal, error))
	{
		return false;
	}
	h.localSlot = localSlotVal;

	for (int slot = 0; slot < LEGACY_MAX_SLOTS; ++slot)
	{
		std::uint8_t present = 0;
		if (!r.u8(present))
		{
			return failWith(error, "truncated retail replay header (create_a_hero presence byte)");
		}
		if (present > 1)
		{
			return failWith(error, "invalid create_a_hero presence byte " + std::to_string(present) + " for slot " + std::to_string(slot));
		}
		if (present == 1)
		{
			std::uint32_t blobSize = 0;
			if (!r.u32(blobSize))
			{
				return failWith(error, "truncated retail replay header (create_a_hero size)");
			}
			const std::uint8_t *blobPtr = nullptr;
			if (!r.take((std::size_t)blobSize, blobPtr))
			{
				return failWith(error, "truncated retail replay header (create_a_hero blob of " + std::to_string(blobSize) + " bytes)");
			}
			RetailReplayHeroBlob blob;
			blob.slot = slot;
			blob.bytes.assign(blobPtr, blobPtr + blobSize);
			h.createAHeroes.push_back(std::move(blob));
		}
	}

	if (!r.i32(h.difficulty) || !r.i32(h.originalGameMode) || !r.i32(h.rankPoints) || !r.i32(h.maxFps))
	{
		return failWith(error, "truncated retail replay header (tail fields)");
	}
	h.headerSize = r.pos();

	if (!parseOptions(h.gameOptionsRaw, h.options, error))
	{
		return false;
	}

	// ---- command stream (BFME2-Rebuild RecorderClass::appendNextCommand RVA 0x0037B7F6 / VA 0x0077B7F6) ----
	bool endsWithClear = false;
	bool sawAnyMessage = false;
	while (!r.atEnd())
	{
		const std::size_t recStart = r.pos();
		std::uint32_t frame = 0;
		std::uint32_t mtype = 0;
		std::int32_t player = -1;
		std::uint8_t numTypes = 0;
		if (!r.u32(frame) || !r.u32(mtype) || !r.i32(player) || !r.u8(numTypes))
		{
			parsed.leftoverBytes = bytes.size() - recStart;
			break;
		}

		std::vector<std::pair<std::uint8_t, std::uint8_t>> sig;
		sig.reserve(numTypes);
		bool truncated = false;
		for (unsigned i = 0; i < (unsigned)numTypes; ++i)
		{
			std::uint8_t kind = 0, count = 0;
			if (!r.u8(kind) || !r.u8(count))
			{
				truncated = true;
				break;
			}
			sig.emplace_back(kind, count);
		}
		if (truncated)
		{
			parsed.leftoverBytes = bytes.size() - recStart;
			break;
		}

		std::vector<DecodedRetailArg> args;
		bool hasUnsupportedArg = false;
		bool hasNonFiniteFloat = false;
		std::string unsupportedReason;
		for (const auto &entry : sig)
		{
			const std::uint8_t kind = entry.first;
			const std::uint8_t count = entry.second;
			const std::size_t width = retailArgByteWidth(kind);
			if (width == 0 && kind > ARGUMENTDATATYPE_WIDECHAR)
			{
				hasUnsupportedArg = true;
				if (unsupportedReason.empty())
				{
					unsupportedReason = "unknown argument type " + std::to_string(kind);
				}
			}
			for (unsigned k = 0; k < (unsigned)count; ++k)
			{
				DecodedRetailArg a;
				a.kind = kind;
				if (kind == ARGUMENTDATATYPE_INTEGER || kind == ARGUMENTDATATYPE_TEAMID)
				{
					if (!r.i32(a.i32))
					{
						truncated = true;
						break;
					}
					if (kind == ARGUMENTDATATYPE_TEAMID)
					{
						hasUnsupportedArg = true;
						if (unsupportedReason.empty()) unsupportedReason = "unsupported argument type team_id";
					}
				}
				else if (kind == ARGUMENTDATATYPE_REAL)
				{
					if (!r.u32(a.fbits[0]))
					{
						truncated = true;
						break;
					}
					if (!isFiniteFloat32Bits(a.fbits[0]))
					{
						hasNonFiniteFloat = true;
					}
				}
				else if (kind == ARGUMENTDATATYPE_BOOLEAN)
				{
					if (!r.u8(a.u8))
					{
						truncated = true;
						break;
					}
					if (a.u8 > 1)
					{
						return failWith(error, "boolean argument byte is " + std::to_string(a.u8) + ", expected 0 or 1 (at offset " + hexOffset(recStart) + ")");
					}
				}
				else if (kind == ARGUMENTDATATYPE_OBJECTID || kind == ARGUMENTDATATYPE_DRAWABLEID || kind == ARGUMENTDATATYPE_TIMESTAMP)
				{
					if (!r.u32(a.u32))
					{
						truncated = true;
						break;
					}
					if (kind != ARGUMENTDATATYPE_OBJECTID)
					{
						hasUnsupportedArg = true;
						if (unsupportedReason.empty()) unsupportedReason = std::string("unsupported argument type ") + retailArgTypeName(kind);
					}
				}
				else if (kind == ARGUMENTDATATYPE_LOCATION)
				{
					if (!r.u32(a.fbits[0]) || !r.u32(a.fbits[1]) || !r.u32(a.fbits[2]))
					{
						truncated = true;
						break;
					}
					if (!isFiniteFloat32Bits(a.fbits[0]) || !isFiniteFloat32Bits(a.fbits[1]) || !isFiniteFloat32Bits(a.fbits[2]))
					{
						hasNonFiniteFloat = true;
					}
				}
				else if (kind == ARGUMENTDATATYPE_PIXEL || kind == ARGUMENTDATATYPE_PIXELREGION || kind == ARGUMENTDATATYPE_WIDECHAR)
				{
					const std::uint8_t *skip = nullptr;
					if (!r.take(width, skip))
					{
						truncated = true;
						break;
					}
					hasUnsupportedArg = true;
					if (unsupportedReason.empty()) unsupportedReason = std::string("unsupported argument type ") + retailArgTypeName(kind);
				}
				args.push_back(a);
			}
			if (truncated)
			{
				break;
			}
		}
		if (truncated)
		{
			parsed.leftoverBytes = bytes.size() - recStart;
			break;
		}

		sawAnyMessage = true;
		++parsed.totalMessages;
		parsed.lastMessageFrame = (UnsignedInt)frame;
		endsWithClear = (mtype == kMsgClearGameData);

		if (mtype == (std::uint32_t)MSG_LOGIC_CRC)
		{
			// Retail MSG_LOGIC_CRC signature: [int, timestamp, timestamp, bool] or [int, timestamp, timestamp, bool, bool]
			const bool valid4 = args.size() == 4 && args[0].kind == ARGUMENTDATATYPE_INTEGER && args[1].kind == ARGUMENTDATATYPE_TIMESTAMP &&
				args[2].kind == ARGUMENTDATATYPE_TIMESTAMP && args[3].kind == ARGUMENTDATATYPE_BOOLEAN;
			const bool valid5 = args.size() == 5 && args[0].kind == ARGUMENTDATATYPE_INTEGER && args[1].kind == ARGUMENTDATATYPE_TIMESTAMP &&
				args[2].kind == ARGUMENTDATATYPE_TIMESTAMP && args[3].kind == ARGUMENTDATATYPE_BOOLEAN && args[4].kind == ARGUMENTDATATYPE_BOOLEAN;
			if (!valid4 && !valid5)
			{
				std::string got;
				for (std::size_t i = 0; i < args.size(); ++i)
				{
					if (i > 0) got += ", ";
					got += retailArgTypeName(args[i].kind);
				}
				return failWith(error, "MSG_LOGIC_CRC at offset " + hexOffset(recStart) + ": arguments [" + got + "] are not int, timestamp, timestamp, bool[, bool]");
			}
			RetailReplayCrcRecord crc;
			crc.frame = (UnsignedInt)frame;
			crc.player = player;
			std::uint32_t crcU32 = 0;
			std::memcpy(&crcU32, &args[0].i32, sizeof(crcU32));
			crc.crc = crcU32;
			crc.auxTimestamp = args[1].u32;
			crc.logicFrame = (UnsignedInt)args[2].u32;
			crc.flags.push_back(args[3].u8);
			if (valid5)
			{
				crc.flags.push_back(args[4].u8);
			}
			parsed.crcByLogicFrame[crc.logicFrame][crc.player].push_back(crc.crc);
			parsed.crcRecords.push_back(std::move(crc));
			continue;
		}

		if (mtype == kMsgClearGameData || mtype == (std::uint32_t)MSG_BEGIN_NETWORK_MESSAGES || mtype == (std::uint32_t)MSG_SET_REPLAY_CAMERA)
		{
			++parsed.streamControlMessages;
			continue;
		}

		if (mtype <= (std::uint32_t)MSG_BEGIN_NETWORK_MESSAGES || mtype >= (std::uint32_t)MSG_END_NETWORK_MESSAGES)
		{
			parsed.droppedMessages.push_back({ (UnsignedInt)frame, mtype, player, "non-network message type " + std::to_string(mtype) });
			continue;
		}
		if (hasUnsupportedArg)
		{
			parsed.droppedMessages.push_back({ (UnsignedInt)frame, mtype, player, unsupportedReason });
			continue;
		}
		if (hasNonFiniteFloat)
		{
			parsed.droppedMessages.push_back({ (UnsignedInt)frame, mtype, player, "non-finite floating-point argument" });
			continue;
		}

		GameMessage gm((int)mtype, player);
		for (const DecodedRetailArg &a : args)
		{
			switch (a.kind)
			{
				case ARGUMENTDATATYPE_INTEGER:
					gm.appendIntegerArgument(a.i32);
					break;
				case ARGUMENTDATATYPE_REAL:
					gm.appendRealArgument(bitsToFloat32(a.fbits[0]));
					break;
				case ARGUMENTDATATYPE_BOOLEAN:
					gm.appendBooleanArgument(a.u8 != 0);
					break;
				case ARGUMENTDATATYPE_OBJECTID:
					gm.appendObjectIDArgument((ObjectID)a.u32);
					break;
				case ARGUMENTDATATYPE_LOCATION:
				{
					Coord3D loc;
					loc.x = bitsToFloat32(a.fbits[0]);
					loc.y = bitsToFloat32(a.fbits[1]);
					loc.z = bitsToFloat32(a.fbits[2]);
					gm.appendLocationArgument(loc);
					break;
				}
				default:
					break;
			}
		}
		parsed.frames[(UnsignedInt)frame].push_back(std::move(gm));
	}

	if (parsed.leftoverBytes > 0)
	{
		parsed.incompleteReasons.push_back(std::to_string(parsed.leftoverBytes) + " trailing bytes do not form a complete record");
	}
	if (!sawAnyMessage || !endsWithClear)
	{
		parsed.incompleteReasons.push_back("stream does not end with MSG_CLEAR_GAME_DATA");
	}
	if (h.frameCount != 0 && (!sawAnyMessage || parsed.lastMessageFrame < h.frameCount))
	{
		parsed.incompleteReasons.push_back("header declares " + std::to_string(h.frameCount) + " frames but the stream ends at frame " +
			std::to_string(sawAnyMessage ? (unsigned long long)parsed.lastMessageFrame : 0ull));
	}
	parsed.complete = parsed.incompleteReasons.empty();

	out = std::move(parsed);
	return true;
}

bool RetailReplayFile::buildNewGameMessage(const std::vector<MapCacheEntry> &maps, int templateCount, int numColors,
	SimulationProfile profile, NewGameMessage &out, std::string *error) const
{
	if (header.options.gameType != 0)
	{
		return failWith(error, "retail replay GT=" + std::to_string(header.options.gameType) + " is not a skirmish/multiplayer game (expected GT=0)");
	}

	// Resolve retail map path against mounted MapCacheEntry::name ("maps/<dir>/<dir>.map").
	const std::string norm = normalizeMapPath(header.options.mapPath);
	const MapCacheEntry *matched = nullptr;
	for (const MapCacheEntry &m : maps)
	{
		if (m.name == norm)
		{
			matched = &m;
			break;
		}
	}
	if (!matched && (norm.size() < 4 || norm.compare(norm.size() - 4, 4, ".map") != 0))
	{
		const std::size_t slash = norm.rfind('/');
		const std::string leaf = slash == std::string::npos ? norm : norm.substr(slash + 1);
		if (!leaf.empty())
		{
			const std::string withFile = norm + "/" + leaf + ".map";
			for (const MapCacheEntry &m : maps)
			{
				if (m.name == withFile)
				{
					matched = &m;
					break;
				}
			}
		}
	}
	if (!matched)
	{
		return failWith(error, "retail replay map '" + header.options.mapPath + "' (normalized '" + norm + "') is not in the map cache");
	}

	NewGameMessage msg;
	msg.mode = NewGameMode::Skirmish;
	msg.game.mapName = matched->name;
	msg.game.mapCRC = header.options.mapCrc;
	msg.game.mapSize = (std::uint32_t)header.options.mapSize;
	if (matched->isUserMap)
	{
		// issue #627: retail's MC is the map cache's CRC of the .map alone (ZH MapCache::addMap, calcCRC), OpenBFME's setup counts the files beside it too
		// (UserMapCache::contentCRC): checked here against the .map, then stated as OpenBFME's. The replay says nothing of a map.ini, so none is checked
		if (msg.game.mapCRC != matched->mapFileCRC || msg.game.mapSize != matched->fileSize)
		{
			return failWith(error, "the user map '" + matched->name + "' is not the one this retail replay was made with: its .map changed");
		}
		msg.game.mapCRC = matched->fileCRC;
	}
	msg.game.mapMask = (int)header.options.mapContentsMask;
	msg.game.seed = (std::uint32_t)header.options.seed;
	msg.game.rules = header.options.gameRules;
	msg.game.simulationProfile = profile;
	if (header.startingMoney < 0)
	{
		return failWith(error, "retail replay has negative starting_money " + std::to_string(header.startingMoney));
	}
	if (header.startingMoney > 0)
	{
		msg.game.startingCash = header.startingMoney;
	}
	else if (header.options.gameRules[RULE_INITIAL_RESOURCES] >= 0)
	{
		msg.game.startingCash = header.options.gameRules[RULE_INITIAL_RESOURCES];
	}
	else
	{
		msg.game.startingCash = -1; // let GameData DefaultStartingCash apply
	}

	const int tplCount = templateCount;
	for (int i = 0; i < LEGACY_MAX_SLOTS; ++i)
	{
		const RetailReplaySlot &rs = header.options.slots[(std::size_t)i];
		SkirmishGameSlot &ds = msg.game.slots[i];
		ds = SkirmishGameSlot();
		if (rs.kind == RetailReplaySlot::Kind::Closed)
		{
			ds.state = SLOT_CLOSED;
			continue;
		}
		if (rs.kind == RetailReplaySlot::Kind::Open)
		{
			ds.state = SLOT_OPEN;
			continue;
		}
		if (rs.color < -1 || rs.color >= numColors)
		{
			return failWith(error, "retail replay slot " + std::to_string(i) + ": color " + std::to_string(rs.color) + " out of range (-1.." + std::to_string(numColors - 1) + ")");
		}
		if (rs.playerTemplate < PLAYERTEMPLATE_OBSERVER || rs.playerTemplate >= tplCount)
		{
			return failWith(error, "retail replay slot " + std::to_string(i) + ": player template " + std::to_string(rs.playerTemplate) + " out of range (-2.." + std::to_string(tplCount - 1) + ")");
		}
		if (rs.startPos < -1 || rs.startPos >= matched->numPlayers)
		{
			return failWith(error, "retail replay slot " + std::to_string(i) + ": start position " + std::to_string(rs.startPos) + " out of range for map (" + std::to_string(matched->numPlayers) + " starts)");
		}
		if (rs.team < -1 || rs.team >= LEGACY_MAX_SLOTS / 2)
		{
			return failWith(error, "retail replay slot " + std::to_string(i) + ": team " + std::to_string(rs.team) + " out of range (-1..3)");
		}
		if (!SkirmishGameSlot::handicapValid(rs.handicap))
		{
			return failWith(error, "retail replay slot " + std::to_string(i) + ": invalid handicap " + std::to_string(rs.handicap));
		}

		if (rs.kind == RetailReplaySlot::Kind::Human)
		{
			ds.state = SLOT_PLAYER;
			ds.name = latin1ToUtf16(rs.name);
			ds.accepted = rs.accepted;
			ds.hasMap = rs.hasMap;
		}
		else
		{
			ds.state = rs.aiState;
			ds.name = u"Computer" + std::u16string(1, (char16_t)(u'0' + i));
			ds.accepted = true;
			ds.hasMap = true;
		}
		ds.color = rs.color;
		ds.playerTemplate = rs.playerTemplate;
		ds.startPos = rs.startPos;
		ds.teamNumber = rs.team;
		ds.handicap = rs.handicap;
	}

	if (header.localSlot != -1)
	{
		if (header.localSlot < 0 || header.localSlot >= LEGACY_MAX_SLOTS || !msg.game.slots[header.localSlot].isHuman())
		{
			return failWith(error, "retail replay local_slot " + std::to_string(header.localSlot) + " is not a human slot");
		}
	}

	if (!header.createAHeroes.empty() && !msg.game.customHeroesAllowed())
	{
		return failWith(error, "retail replay attaches Create-a-Hero blob(s) while GR[AllowCustomHeroes] is 0");
	}
	for (const RetailReplayHeroBlob &hb : header.createAHeroes)
	{
		if (hb.slot < 0 || hb.slot >= LEGACY_MAX_SLOTS)
		{
			return failWith(error, "retail replay Create-a-Hero slot " + std::to_string(hb.slot) + " out of range");
		}
		if (!msg.game.slots[hb.slot].isHuman())
		{
			return failWith(error, "retail replay Create-a-Hero attached to non-human slot " + std::to_string(hb.slot));
		}
		std::string heroErr;
		if (!msg.game.slots[hb.slot].setCreateAHeroBytes(hb.bytes, &heroErr))
		{
			return failWith(error, "retail replay slot " + std::to_string(hb.slot) + ": " + heroErr);
		}
	}

	out = std::move(msg);
	return true;
}

RetailReplayPlayback::RetailReplayPlayback(const RetailReplayFile &replay, UnsignedInt maxFrame)
	: m_replay(replay)
{
	const UnsignedInt target = replay.targetFinalFrame();
	m_stopFrame = (maxFrame > 0 && maxFrame < target) ? maxFrame : target;
	const auto it0 = replay.frames.find(0);
	if (it0 != replay.frames.end())
	{
		m_frameZeroSkipped = it0->second.size();
	}
}

LiveGameFrameDriver::Capture RetailReplayPlayback::capture() const
{
	Capture c;
	c.hashEveryFrame = true;
	return c;
}

bool RetailReplayPlayback::hashWanted(UnsignedInt frame) const
{
	return frame == m_stopFrame || m_replay.crcByLogicFrame.count(frame) != 0;
}

void RetailReplayPlayback::pump(UnsignedInt protocolFrame, CommandList &pending)
{
	m_localIgnored += pending.messages().size();
	pending.reset();
	m_protocolFrame = protocolFrame;
	m_pumped = true;
}

bool RetailReplayPlayback::acquire(UnsignedInt frame, FrameBatch &out)
{
	if (frame >= m_stopFrame)
	{
		return false;
	}
	out.frame = frame;
	out.commands.clear();
	out.switchProfile = false;
	const auto it = m_replay.frames.find(frame);
	if (it != m_replay.frames.end())
	{
		out.commands = it->second;
		m_commandsFed += out.commands.size();
	}
	return true;
}

void RetailReplayPlayback::completed(const FrameCompletion &c)
{
	m_protocolFrame = c.frame;
	if (!c.hashed)
	{
		return;
	}
	const auto it = m_replay.crcByLogicFrame.find(c.frame);
	if (it == m_replay.crcByLogicFrame.end())
	{
		return;
	}
	std::set<std::uint32_t> uniqueCrcs;
	bool duplicateConflict = false;
	for (const auto &pkv : it->second)
	{
		std::set<std::uint32_t> playerUnique(pkv.second.begin(), pkv.second.end());
		if (playerUnique.size() > 1)
		{
			duplicateConflict = true;
		}
		uniqueCrcs.insert(playerUnique.begin(), playerUnique.end());
	}
	++m_crcCompared;
	if (uniqueCrcs.size() != 1 || duplicateConflict)
	{
		++m_crcRetailDesync;
		return;
	}
	const std::uint32_t retailCrc = *uniqueCrcs.begin();
	if (c.hash == retailCrc)
	{
		++m_crcMatched;
	}
	else
	{
		++m_crcMismatched;
		if (!m_hasMismatch)
		{
			m_hasMismatch = true;
			m_firstMismatch.frame = c.frame;
			m_firstMismatch.retailCrc = retailCrc;
			m_firstMismatch.playedHash = c.hash;
		}
	}
}

// OpenBFME. GPL-3.0.
//
// The text logs of openbfme_peer --solo that a trace of another run of the same game is compared with: --draw-log (every logic RNG draw) and --object-log
// (every object of every frame). They only read the logic; the one thing they change is the draw log's own buffer, which no simulation code reads.
//
// One line per entry, LF on every OS, numbers in the C locale:
//   draws    "FRAME I LOW HIGH RESULT FILE:LINE" (GetGameLogicRandomValue) / "FRAME R LOW HIGH RESULT FILE:LINE" (GetGameLogicRandomValueReal)
//            a real result has the nine digits that name a float exactly; FILE is the call site's file without its folder, "?" when it gave none
//   objects  "FRAME ID TEMPLATE X Y Z", four decimals, in the logic's object list order

#pragma once

#include "Common/PathIO.h"
#include "Common/RandomValue.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"

#include <cstdio>
#include <fstream>
#include <ostream>
#include <string>

namespace PeerOracleLog
{
// The draws since the last call, in call order; the generator's call log (GameLogicRandom::enableCallLog) is emptied, so it stays one frame long.
// A call that returned its upper bound without drawing (GameLogicRandom::Call::drewNumber) did not advance the generator and is left out
inline void writeDraws(GameLogicRandom &random, UnsignedInt frame, std::ostream &out)
{
	for (const GameLogicRandom::Call &c : random.callLog())
	{
		if (!c.drewNumber)
		{
			continue;
		}
		char values[128];
		if (c.real)
		{
			std::snprintf(values, sizeof(values), "%u R %.6g %.6g %.9g ", frame, (double)c.rlo, (double)c.rhi, (double)c.rresult);
		}
		else
		{
			std::snprintf(values, sizeof(values), "%u I %d %d %d ", frame, c.lo, c.hi, c.result);
		}
		const size_t slash = c.file.find_last_of("/\\");
		const std::string file = slash == std::string::npos ? c.file : c.file.substr(slash + 1);
		out << values << (file.empty() ? "?" : file) << ':' << std::to_string(c.line) << '\n';
	}
	random.clearCallLog();
}

inline void writeObjects(const GameLogic &logic, UnsignedInt frame, std::ostream &out)
{
	for (const Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		const Coord3D *p = o->getPosition();
		char position[160]; // three floats of up to 39 digits before the point
		std::snprintf(position, sizeof(position), " %.4f %.4f %.4f\n", (double)p->x, (double)p->y, (double)p->z);
		out << std::to_string(frame) << ' ' << std::to_string(o->getID()) << ' ' << o->getTemplate()->getName() << position;
	}
}

// One of the log files. A log that was not asked for (an empty path) is never open and always ok
class File
{
public:
	// `option` names the log in the errors ("--draw-log")
	File(const char *option, const std::string &path)
		: m_option(option)
		, m_path(path)
	{
	}
	bool wanted() const { return !m_path.empty(); }
	bool open(std::string *error)
	{
		if (!wanted())
		{
			return true;
		}
		m_out.open(PathIO::native(m_path), std::ios::binary | std::ios::trunc);
		return m_out ? true : fail("cannot open", error);
	}
	std::ostream &out() { return m_out; }
	// false when any write since open() failed
	bool close(std::string *error)
	{
		if (!wanted())
		{
			return true;
		}
		m_out.close();
		return m_out ? true : fail("cannot write", error);
	}

private:
	bool fail(const char *what, std::string *error) const
	{
		if (error)
		{
			*error = std::string(what) + " the " + m_option + " file " + m_path;
		}
		return false;
	}
	std::string m_option, m_path;
	std::ofstream m_out;
};
} // namespace PeerOracleLog

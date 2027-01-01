// OpenBFME. GPL-3.0. RotWK ctor RW 0x4B1566 / BFME2 RVA 0x000B1C41: model color -1, state/frame 0, final-stop false; no ModuleData field table.

#pragma once

#include "Common/Module.h"

#include <array>
#include <string>

class W3DDebrisDrawModuleData : public ModuleData
{
public:
	static void buildFieldParse(MultiIniFieldParse &) {}
};

// The client state machine from BFME2 RVA 0x000B1A37 (paired RotWK routine): one-shot initial, looping flying, one-shot final.
class W3DDebrisDraw
{
public:
	enum State : int { INITIAL = 0, FLYING = 1, FINAL = 2 };
	enum AnimationMode : int { ONCE = 0, LOOP = 1, MANUAL = 2 };

	void setModelName(std::string modelName, int modelColor = -1);
	void setAnimNames(std::string initial, std::string flying, std::string final);
	void setFinalStop(bool finalStop) { m_finalStop = finalStop; } ///< snapshot state (+0x40), ctor false
	void advance(bool aboveTerrain, bool animationComplete);
	State state() const { return m_state; }
	unsigned frames() const { return m_frames; }
	AnimationMode animationMode() const;
	bool finalStop() const { return m_finalStop; }
	int modelColor() const { return m_modelColor; }
	const std::string &modelName() const { return m_modelName; }
	const std::array<std::string, 3> &animations() const { return m_animations; }

private:
	std::string m_modelName;
	std::array<std::string, 3> m_animations{};
	int m_modelColor = -1;
	State m_state = INITIAL;
	unsigned m_frames = 0;
	bool m_finalStop = false;
};

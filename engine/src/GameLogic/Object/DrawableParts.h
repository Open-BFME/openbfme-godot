// OpenBFME. GPL-3.0.
// The visible parts upgrades and scripts asked of an object's drawable: module visibility, the permanent sub object visibility and the upgrade textures.
//
// TARGET FACTS (RotWK game.dat, caveat S-001): the lasting requests live in the draw modules, which save them (W3DScriptedModelDraw::xfer RW 0x4C52FE):
//   * Drawable::showModule RW 0x6789B4: the draw module with that tag (case sensitive) is drawn or not;
//   * Drawable::showSubObject RW 0x672823 with permanent = 1 -> RW 0x4C3B25: a record list searched by name without case; a match takes the new flag, no match
//     appends. The plain records (permanent = 0) go with the next render object, so they are not kept here.
// OpenBFME DIFFERENCE: the simulation has no drawable (SMOOTH-1), so the client's recorder keeps the same list with the object and the object's snapshot
// holds it; a load sends it to the new drawable (S-5011). The logic never reads it and the state hash does not cover it.

#pragma once

#include "Common/TextureSwap.h"

#include <string>
#include <vector>

class Xfer;

struct DrawableParts
{
	struct Part
	{
		bool module = false; ///< a draw module's tag, else a sub object's name
		bool visible = false;
		std::string name;
	};
	static constexpr size_t kMaxRequests = 512; ///< of each list (OpenBFME; a model has far fewer parts): replaying a list costs its square; requests past it are not saved, S-5011
	std::vector<Part> parts;           ///< in the order of their first request
	std::vector<TextureSwap> textures; ///< W3DScriptedModelDraw::upgradeTexture's list

	bool empty() const { return parts.empty() && textures.empty(); }
	void show(bool module, const std::string &name, bool visible);
	void upgradeTexture(const TextureSwap &swap, bool enabled);
	void xfer(Xfer &x); ///< a load refuses (XferException) a longer list and a part or texture named twice, which no save holds
};

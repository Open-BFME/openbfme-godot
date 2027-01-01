// OpenBFME. GPL-3.0.
//
// The INI data's edition variant (docs/EDITIONS.md): the one place that knows which field rows, names of a name list and module classes RotWK 2.01 added
// to BFME2 1.06's. BFME2's parser stops on them: an unknown field is its named error, and so is a name that is not in a list. On BFME2 1.06's archives
// alone the port does the same, so no RotWK rule that hangs on one of them can run there.
//
// Both game.dat files were read: every field table, every name list and the module registry, entry by entry, each row with its parser. The tables in
// IniEditionRules.cpp cite both. RotWK data and BFME1 data (frozen on RotWK's rules, S-5017) have every row and every name, as before.
#pragma once

#include "Common/GameEdition.h"

namespace IniEditionRules
{
// does the edition's field table have this row? Case sensitive, as the field lookup; a row that is not there is "Unknown field" (RW 0x42D725, BFME2
// 0x42DA1D). No token of this list is a row of any other BFME2 table, so the token alone decides
bool hasFieldRow(GameEdition e, const char *token);

// does the edition's name list have this name? `listFirst` is the list's first name, which tells the lists apart: SELF is a RotWK name of the damage
// sub types and a BFME2 name of another list. `name` is the spelling of the list itself, not the data's
bool hasListName(GameEdition e, const char *listFirst, const char *name);

// does the edition register this module class? An object's module row that names another one reads through NULL in both games (S-075)
bool hasModuleClass(GameEdition e, const char *className);

// The edition of the INI data this thread is reading: the list scans (RW 0x42B999, BFME2 0x42BD39) get a token and a list, not the INI. Outside an INI
// load the answer is RotWK201, which has every name
GameEdition loadEdition();
inline bool loadHasListName(const char *listFirst, const char *name)
{
	return hasListName(loadEdition(), listFirst, name);
}

// Set for one INI load (INI::load and its like); a load inside a load restores the outer one's edition
class LoadScope
{
public:
	explicit LoadScope(GameEdition e);
	~LoadScope();
	LoadScope(const LoadScope &) = delete;
	LoadScope &operator=(const LoadScope &) = delete;

private:
	GameEdition m_outer;
};
} // namespace IniEditionRules

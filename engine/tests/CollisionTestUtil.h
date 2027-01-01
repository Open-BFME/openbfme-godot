// OpenBFME. GPL-3.0.
//
// What the collision manager's last update found for one object (Original mode).

#pragma once

#include "GameLogic/ObjectTypes.h"
#include "GameLogic/Object/CollisionManager.h"

#include <array>
#include <cstdint>

namespace testutil
{
/// the contacts of `id` whose shapes touched in the last update (each called onCollide both ways)
inline int touchingContactsOf(const CollisionManager &manager, ObjectID id)
{
	int count = 0;
	for (const std::array<std::uint32_t, 3> &c : manager.contacts())
	{
		count += c[2] == 1u && (c[0] == (std::uint32_t)id || c[1] == (std::uint32_t)id) ? 1 : 0;
	}
	return count;
}
} // namespace testutil

// OpenBFME. GPL-3.0.
#pragma once

#include <cstdint>

// ObjectCreationList attaches an emitter to the new object for its own
// lifetime. Unlike TransitionDamageFX, no module keeps a slot to destroy it.
inline constexpr std::uint32_t OCL_PARTICLE_NO_SLOT = UINT32_MAX;

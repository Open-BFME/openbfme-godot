// OpenBFME. GPL-3.0.
#pragma once

#include "Common/INIDataTypes.h"
#include <algorithm>
#include <cmath>

// Enhanced presentation for a fatal release with no authored impulse.
// Coordinates and velocity are in world units and seconds.
struct PassengerFlight
{
	Coord3D position{}, velocity{};
	float gravity = 0.0f;
	double time = 0;
	bool sampled = false, held = false, released = false, landed = false;

	void sample(const Coord3D &p, double now)
	{
		const float dt = float(now - time);
		if (sampled && dt > 0 && dt <= 0.2f)
		{
			// Smooth over a few animation samples to damp skeletal jitter.
			const float weight = 1.0f - std::exp(-dt / 0.06f);
			auto update = [&](float &v, float delta) { v += weight * (delta / dt - v); };
			update(velocity.x, p.x - position.x);
			update(velocity.y, p.y - position.y);
			update(velocity.z, p.z - position.z);
		}
		else if (dt > 0.2f || dt < 0) velocity = {};
		position = p;
		time = now;
		held = sampled = true;
	}

	bool release(float floor)
	{
		const float h = position.z - floor;
		if (!(gravity > 0 && h > 0)) return false;
		// Bound motion from discontinuous blends to one drop height of
		// horizontal travel during free fall. Limit upward motion separately
		// to a rise of at most 9/64 of the drop height.
		const float cap = std::sqrt(gravity * h * 0.5f);
		const float speed = std::hypot(velocity.x, velocity.y);
		if (speed > cap)
		{
			velocity.x *= cap / speed;
			velocity.y *= cap / speed;
		}
		velocity.z = std::clamp(velocity.z, -cap, 0.75f * cap);
		released = true;
		return true;
	}

	template<class Ground>
	void step(double now, const Ground &ground)
	{
		if (landed || now <= time) return;
		// Subdivide a slow render frame so an intervening slope still catches the body.
		double remaining = std::min(now - time, 4.0);
		while (remaining > 0)
		{
			const double stepSeconds = std::min(remaining, 1.0 / 60);
			const float dt = float(stepSeconds);
			position.x += velocity.x * dt;
			position.y += velocity.y * dt;
			position.z += (velocity.z - 0.5f * gravity * dt) * dt;
			velocity.z -= gravity * dt;
			const float floor = ground(position.x, position.y);
			if (position.z <= floor)
			{
				position.z = floor;
				landed = true;
				break;
			}
			remaining -= stepSeconds;
		}
		time = now;
	}
};

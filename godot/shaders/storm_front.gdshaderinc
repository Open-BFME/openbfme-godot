// Delay in seconds in SAGE map coordinates. Clock is age, time since
// release (-1 during the spell), and kind (1 rain, 2 blizzard).
global uniform vec3 storm_clock;
global uniform vec4 storm_previous;
global uniform vec4 storm_older;
global uniform vec3 storm_axis;

// Local five-second tail. A stable per-instance cutoff preserves opacity.
float storm_remaining(float age) {
	float t = clamp(age, 0.0, 5.0);
	if (t < 1.0) { return mix(1.0, 0.90, t); }
	if (t < 2.0) { return mix(0.90, 0.65, t - 1.0); }
	if (t < 3.0) { return mix(0.65, 0.35, t - 2.0); }
	if (t < 4.0) { return mix(0.35, 0.10, t - 3.0); }
	return mix(0.10, 0.0, t - 4.0);
}

float storm_ramp(float age) {
	return clamp(min(age, 1.0) * 0.01 + max(age - 1.0, 0.0) * 0.165, 0.0, 1.0);
}

float previous_age(vec4 front, vec2 xy) {
	return front.w - clamp(dot(front.xyz, vec3(xy, 1.0)), 0.0, 12.0);
}

float storm_delay(vec2 xy) {
	return clamp(dot(storm_axis.xy, xy) + storm_axis.z, 0.0, 12.0);
}

float storm_build(float delay, float start_age, float duration, float melt) {
	float elapsed = max(0.0, storm_clock.y - delay);
	return max(0.0, clamp((storm_clock.x - delay - elapsed - start_age) / duration, 0.0, 1.0) - elapsed / melt);
}

// Independent sunlight and Darkness allow the outgoing storm to drain.
global uniform vec3 light_axis;
global uniform vec3 light_clock;

float light_delay(vec2 xy) {
	return clamp(dot(light_axis.xy, xy) + light_axis.z, 0.0, 12.0);
}

float light_build(float delay, float start_age, float duration, float melt) {
	float elapsed = max(0.0, light_clock.y - delay);
	return max(0.0, clamp((light_clock.x - delay - elapsed - start_age) / duration, 0.0, 1.0) - elapsed / melt);
}

float storm_density(float delay) {
	float age = max(0.0, storm_clock.x - delay);
	float build = storm_ramp(age);
	return max(0.0, build - max(0.0, storm_clock.y - delay) * 0.165);
}

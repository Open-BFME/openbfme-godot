// Delay in seconds in SAGE map coordinates. Clock is age, time since
// release (-1 during the spell), and kind (1 rain, 2 blizzard).
global uniform vec3 storm_axis;
global uniform vec3 storm_clock;

float storm_delay(vec2 xy) {
	return clamp(dot(storm_axis.xy, xy) + storm_axis.z, 0.0, 12.0);
}

float storm_build(float delay, float start_age, float duration, float melt) {
	float elapsed = max(0.0, storm_clock.y - delay);
	return max(0.0, clamp((storm_clock.x - delay - elapsed - start_age) / duration, 0.0, 1.0) - elapsed / melt);
}

float storm_density(float delay) {
	float age = max(0.0, storm_clock.x - delay);
	float build = min(1.0, min(age, 1.0) * 0.01 + max(0.0, age - 1.0) * 0.165);
	return max(0.0, build - max(0.0, storm_clock.y - delay) * 0.165);
}

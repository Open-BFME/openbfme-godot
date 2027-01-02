// OpenBFME. GPL-3.0.
// Enhanced only. Project drifting gaps in the clouds onto the ground under
// the authored sunbeams. The spell still owns the beams and their lifetime.
global uniform vec3 sunbeam_axis;
global uniform vec3 sunbeam_origin_dark;
global uniform vec3 sunbeam_clock;

float sunbeam_delay(vec2 xy) {
	return clamp(dot(sunbeam_axis.xy, xy) + sunbeam_axis.z, 0.0, 12.0);
}

float wfx_opening(vec3 p, float age) {
	float delay = sunbeam_delay(p.xy);
	float arrival = age - delay;
	float release = max(0.0, sunbeam_clock.y - delay);
	float daylight = smoothstep(0.0, 3.0, arrival) * (1.0 - smoothstep(0.0, 3.0, release));
	if (daylight <= 0.0) {
		return 0.0;
	}
	// One continuous cloud field in SAGE coordinates. Use the global clock
	// for drift so the wave changes brightness without stretching the gaps.
	vec2 projected = p.xy + vec2(0.38, -0.23) * p.z - vec2(21.0, 9.0) * age;
	float cloud = wfx_fbm(projected * 0.0032);
	float opening = smoothstep(0.39, 0.66, cloud);
	float crest = 1.0 - smoothstep(2.5, 8.0, arrival);
	return daylight * (0.12 + opening * (0.53 + 0.35 * crest));
}

vec3 wfx_cloud_break(vec3 col, vec3 p, float age) {
	float sun = wfx_opening(p, age);
	// Lift midtones most, keeping dark detail and reflected snow highlights.
	vec3 headroom = max(vec3(1.0) - col, vec3(0.0));
	return col + sunbeam_clock.z * col * headroom * vec3(0.68, 0.53, 0.31) * sun;
}

// OpenBFME. GPL-3.0.
// Enhanced only. Reuse the two noise taps of the drifting gloom to break
// up the shadow's edge. The scene's own cloud darkening is already in col.
vec3 wfx_darkness(vec3 col, vec3 p, float gloom, float t) {
	vec2 drift = vec2(wfx_cloud_offset.y, -wfx_cloud_offset.x) * 1.6;
	float billow = smoothstep(0.35, 0.75, wfx_fbm((p.xy + drift) * 0.0022 + t * 0.02));
	vec3 tint = mix(vec3(0.92, 0.88, 0.98), vec3(0.74, 0.66, 0.84), billow);
	// On Cloud Break the clearing mask takes over the strength. Keep the
	// fully developed shadow ahead of that edge, including desaturation.
	float delay = light_delay(p.xy);
	float phase = light_clock.z == 3.0 ? light_build(delay, 0.0, 3.0, 3.0) : 1.0;
	// Denser billows advance first. Both ends stay fixed, so no patch
	// darkens before the storm arrives or stays lit at full strength.
	phase += (billow - 0.5) * 1.6 * phase * (1.0 - phase);
	float cover = smoothstep(0.0, 1.0, phase);
	float strength = clamp(2.0 * gloom, 0.0, 1.0);
	float luma = dot(col, vec3(0.299, 0.587, 0.114));
	vec3 shadow = mix(col, vec3(luma), 0.40) * tint;

	// A warm fringe crosses the ground just ahead of the deepest shadow.
	// Let it die away on interruption without rekindling as the sky clears.
	float rim = smoothstep(0.0, 0.28, phase) * (1.0 - smoothstep(0.28, 0.64, phase));
	rim *= 1.0 - smoothstep(0.0, 0.6, light_clock.y - delay);
	return mix(col, shadow, strength * cover) + col * vec3(0.11, -0.04, -0.08) * rim * strength;
}

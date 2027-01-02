// XY is the radius in the snow emitter frame. Z is the signed turn in radians.
vec3 blizzard_eddy(vec2 point, float clock_s) {
	vec2 field = point - vec2(12.0, 6.0) * clock_s;
	vec2 cell = floor(field / 180.0);
	vec2 radial = mod(field, 180.0) - vec2(90.0);
	float phase = dot(cell, vec2(2.41, 4.37));
	float pulse = smoothstep(-0.50, 0.80, sin(clock_s * 0.86 + phase));
	float angle = 3.75 * pulse * (1.0 - smoothstep(36.0, 88.0, length(radial)));
	angle *= sign(sin(phase * 1.27 + 1.0));
	return vec3(radial, angle);
}

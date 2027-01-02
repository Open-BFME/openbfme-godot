float wfx_fbm(vec2 p) {
	float v = 0.7 * texture(wfx_noise_tex, p * (1.0 / 8.0)).r;
	v += 0.3 * texture(wfx_noise_tex, p * (1.0 / 8.0) * 2.7 + vec2(0.37, 0.71)).r;
	return v;
}

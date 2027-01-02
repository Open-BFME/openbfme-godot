// OpenBFME. GPL-3.0.
// Enhanced-mode micro-detail normal/roughness atlas (256x256 x 4 hardware-mipmapped layers:
// 0=stone/concrete, 1=forged metal, 2=fibrous wood, 3=granular earth/soil/snow),
// screen-space cotangent TBN frame, and Reoriented Normal Mapping (RNM).
//
// Strictly presentation-only; included ONLY by Enhanced-mode shaders (zero Original drift,
// zero varyings, zero impact on Original-mode Metal16 sampler budgets).

global uniform sampler2DArray gfx_detail_atlas : filter_linear_mipmap_anisotropic, repeat_enable;

// Exact screen-space orthonormal tangent frame (view space) for any mesh, even 2006 W3D
// buildings/ruins exported without vertex tangents. Call outside non-uniform branches.
mat3 gfx_cotangent_frame(vec3 N, vec3 p, vec2 uv) {
	vec3 dp1 = dFdx(p);
	vec3 dp2 = dFdy(p);
	vec2 duv1 = dFdx(uv);
	vec2 duv2 = dFdy(uv);
	vec3 dp2perp = cross(dp2, N);
	vec3 dp1perp = cross(N, dp1);
	vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
	vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
	float m = max(dot(T, T), dot(B, B));
	if (m < 1e-10) {
		vec3 up = abs(N.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
		vec3 tx = normalize(cross(up, N));
		return mat3(tx, cross(N, tx), N);
	}
	float invmax = inversesqrt(m);
	return mat3(T * invmax, B * invmax, N);
}

// Reoriented Normal Mapping (RNM): blends micro-detail normal `n2` onto macro normal `n1`
// in tangent space cleanly without flattening slopes.
vec3 gfx_blend_rnm(vec3 n1, vec3 n2) {
	vec3 t = n1 + vec3(0.0, 0.0, 1.0);
	vec3 u = n2 * vec3(-1.0, -1.0, 1.0);
	return normalize(t * dot(t, u) - u * t.z);
}

// Sample the hardware-mipmapped micro-detail atlas layer (0=stone, 1=metal, 2=wood, 3=earth).
void gfx_sample_detail_grain(
	vec2 uv, vec2 duv_dx, vec2 duv_dy, float layer_idx,
	out vec3 out_nrm_ts, out float out_height, out float out_rough_delta)
{
	vec4 d = textureGrad(gfx_detail_atlas, vec3(uv, layer_idx), duv_dx, duv_dy);
	vec2 nxy = d.rg * 2.0 - 1.0;
	float nz = sqrt(max(1.0 - dot(nxy, nxy), 0.05));
	out_nrm_ts = normalize(vec3(nxy, nz));
	out_height = d.b;
	out_rough_delta = (d.a - 0.5) * 2.0;
}

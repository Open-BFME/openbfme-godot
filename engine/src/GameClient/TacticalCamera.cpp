// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
// See GameClient/TacticalCamera.h (target facts, donors and the stops).

#include "GameClient/TacticalCamera.h"

#include "Common/Dict.h"
#include "GameEngineDevice/W3DDevice/GameClient/WorldHeightMap.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Object/Object.h"

#include <algorithm>
#include <cmath>

namespace
{
constexpr float kPi = 3.14159274101257324f; // RW 0xBDD388
constexpr double kDegToRad = 0.017453293005625408; // RW 0xBDD408
constexpr double kDegToRadPi = 0.005555555555555556; // RW 0xBE5638 (1 / 180, applied after * pi)
constexpr float kMaxGroundLevel = 700.0f; // RW 0xBDD378 (BFME1 initHeightForMap)
constexpr float kPitchLimit = 0.6283185482025146f; // RW 0xC0C324 / 0xC0C328
constexpr float kLegacyPitch = 37.5f, kLegacyMin = 120.0f, kLegacyMax = 300.0f; // RW 0xBE5634, 0xBDD424, 0xBD9E90
constexpr float kHeightSampleToWorld = 0.0390625f; // RW 0xBDB8EC = MAP_HEIGHT_SCALE

float normAngle(float a)
{
	// ZH normAngle: into (-pi, pi]
	while (a < -kPi)
	{
		a += 2.0f * kPi;
	}
	while (a > kPi)
	{
		a -= 2.0f * kPi;
	}
	return a;
}
float clampf(float v, float lo, float hi)
{
	// RW 0x40524B: if (lo > v) lo else if (v > hi) hi else v
	if (lo > v)
	{
		return lo;
	}
	if (v > hi)
	{
		return hi;
	}
	return v;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------------------------------------
// CameraHeightField (RW 0x710107 / 0x70FE22)

void CameraHeightField::build(const WorldHeightMap &map, float smoothness, float groundMin, float groundMax)
{
	m_ready = false;
	m_data.clear();
	m_gridW = m_gridH = m_passes = 0;
	m_border = 0;
	if (smoothness == 0.0f)
	{
		return; // RW 0x71014C .. 0x710157
	}
	if (groundMin > groundMax)
	{
		std::swap(groundMin, groundMax); // RW 0x7101B5 .. 0x7101CE
	}
	const int width = map.getXExtent(), height = map.getYExtent();
	m_gridW = (width + 3) / 4;
	m_gridH = (height + 3) / 4;
	m_data.assign((size_t)m_gridW * (size_t)m_gridH, 0.0f);
	// the highest sample of each 4 x 4 block, clamped to the ground limits, never below 0 (RW 0x71020D .. 0x710308)
	for (int gx = 0; gx < m_gridW; ++gx)
	{
		for (int gy = 0; gy < m_gridH; ++gy)
		{
			float best = 0.0f;
			for (int sx = gx * 4; sx < gx * 4 + 4; ++sx)
			{
				for (int sy = gy * 4; sy < gy * 4 + 4; ++sy)
				{
					if (sx < width && sy < height)
					{
						const float h = (float)map.getHeight(sx, sy) * kHeightSampleToWorld;
						const float c = clampf(h, groundMin, groundMax);
						if (c > best)
						{
							best = c;
						}
					}
				}
			}
			m_data[(size_t)gy * (size_t)m_gridW + (size_t)gx] = best;
		}
	}
	// the slope limited grow (RW 0x710315 .. 0x71040A): at most max(width, height) passes, in place, in this loop order
	int budget = std::max(m_gridW, m_gridH);
	for (;;)
	{
		bool changed = false;
		for (int bx = 0; bx < m_gridW; ++bx)
		{
			for (int by = 0; by < m_gridH; ++by)
			{
				for (int nx = bx - 1; nx < bx + 2; ++nx)
				{
					if (nx < 0 || nx >= m_gridW)
					{
						continue;
					}
					for (int ny = by - 1; ny < by + 2; ++ny)
					{
						if (ny < 0 || ny >= m_gridH)
						{
							continue;
						}
						float falloff = kScale * smoothness;
						falloff = falloff * 0.6f; // RW 0xBDAD70
						if (nx != bx && ny != by)
						{
							falloff = falloff * 1.4f; // RW 0xBDBC98
						}
						const float candidate = m_data[(size_t)ny * (size_t)m_gridW + (size_t)nx] - falloff;
						float &mine = m_data[(size_t)by * (size_t)m_gridW + (size_t)bx];
						if (candidate > mine)
						{
							mine = candidate;
							changed = true;
						}
					}
				}
			}
		}
		++m_passes;
		--budget;
		if (!changed || budget <= 0)
		{
			break;
		}
	}
	m_border = map.getBorderSize();
	m_ready = true;
}

float CameraHeightField::sample(float x, float y) const
{
	if (!m_ready)
	{
		return 0.0f; // RW 0x70FE30
	}
	const float border = (float)m_border * 10.0f;
	const float inv = 1.0f / kScale;
	const float fx = (border + x) * inv, fy = (border + y) * inv;
	int ix = (int)std::floor((double)fx), iy = (int)std::floor((double)fy);
	const float rx = fx - (float)ix, ry = fy - (float)iy;
	if (ix < 0)
	{
		ix = 0;
	}
	if (iy < 0)
	{
		iy = 0;
	}
	ix = std::min(ix, m_gridW - 1);
	iy = std::min(iy, m_gridH - 1);
	if (ix > m_gridW - 2 || iy > m_gridH - 2)
	{
		return m_data[(size_t)iy * (size_t)m_gridW + (size_t)ix]; // RW 0x70FF65
	}
	auto at = [&](int cx, int cy) { return m_data[(size_t)cy * (size_t)m_gridW + (size_t)cx]; };
	const float d00 = at(ix, iy), d11 = at(ix + 1, iy + 1);
	if (ry > rx)
	{
		const float d01 = at(ix, iy + 1);
		return d01 + (1.0f - ry) * (d00 - d01) + rx * (d11 - d01);
	}
	const float d10 = at(ix + 1, iy);
	return d10 + (1.0f - rx) * (d00 - d10) + ry * (d11 - d10);
}

// ---------------------------------------------------------------------------------------------------------------------------------------------------
// TacticalCamera

TacticalCamera::TacticalCamera(const CameraSettings &gameData)
	: m_gd(gameData)
{
	// lane PORT-439: GlobalData + 0x9A4, read by the script camera animations' step (RW 0x4866B4)
	m_disableCameraMovements = m_gd.disableCameraMovements;
	m_map = MapCameraValues::resolve(m_gd, nullptr);
	m_minHeight = m_map.minHeight;
	m_maxHeight = m_map.maxHeight;
	m_scrollScalar = m_map.scrollSpeedScalar;
	m_heightAboveGround = m_maxHeight;
	computeCameraOffset(m_map, m_cameraOffset, m_angle, m_legacyOffset);
	rebuildPinhole();
	buildPose(m_eye, m_target);
	m_prevEye = m_committedEye = m_eye;
	m_prevTarget = m_committedTarget = m_target;
}

void TacticalCamera::snapInterpolation()
{
	m_prevEye = m_committedEye = m_eye;
	m_prevTarget = m_committedTarget = m_target;
}

void TacticalCamera::commitFrame()
{
	m_prevEye = m_committedEye;
	m_prevTarget = m_committedTarget;
	m_committedEye = m_eye;
	m_committedTarget = m_target;
}

void TacticalCamera::computeCameraOffset(const MapCameraValues &v, Coord3D &offset, float &angle, bool &legacy)
{
	legacy = v.pitchAngle == kLegacyPitch && v.yawAngle == 0.0f && v.minHeight == kLegacyMin && v.maxHeight == kLegacyMax; // RW 0x501162
	if (!legacy)
	{
		// RW 0x5011D5, mode 1: the distance is max height * 1.642665 (RW 0xBE5640), along the pitch measured above the horizon
		const float distance = v.maxHeight * 1.6426650285720825f;
		const double rad = (double)v.pitchAngle * (double)kPi * kDegToRadPi;
		const float s = (float)std::sin(rad), c = (float)std::cos(rad);
		offset.z = s * distance;
		offset.y = 0.0f - c * distance;
		offset.x = 0.0f;
		angle = (float)((double)v.yawAngle * (double)kPi * kDegToRadPi);
	}
	else
	{
		// mode 0 (ZH W3DView::initHeightForMap): z = max height, y = -z / tan(pitch), x = -(tan(yaw) * y)
		offset.z = v.maxHeight;
		const double t = std::tan((double)v.pitchAngle * kDegToRad);
		offset.y = -(float)((double)offset.z / t);
		offset.x = -(float)(std::tan((double)v.yawAngle * kDegToRad) * (double)offset.y);
		angle = 0.0f;
	}
}

void TacticalCamera::refreshCameraOffset()
{
	// RW 0x48BCF2 (the end of update): the settings object recomputes the offset every frame (its angle output is not wanted)
	MapCameraValues v = m_map;
	v.minHeight = m_minHeight;
	v.maxHeight = m_maxHeight;
	v.scrollSpeedScalar = m_scrollScalar;
	float angle = 0.0f;
	computeCameraOffset(v, m_cameraOffset, angle, m_legacyOffset);
}

float TacticalCamera::heightAroundPos(float x, float y) const
{
	const float r = m_gd.terrainSampleRadius;
	const GameLogic &l = *m_logic;
	const float here = l.getGroundHeight(x, y);
	auto mx = [](float a, float b) { return a > b ? a : b; };
	return mx(here, mx(mx(l.getGroundHeight(x + r, y - r), l.getGroundHeight(x - r, y - r)), mx(l.getGroundHeight(x + r, y + r), l.getGroundHeight(x - r, y + r))));
}

float TacticalCamera::sampleTerrainHeight(float x, float y) const
{
	return m_field.ready() ? m_field.sample(x, y) : heightAroundPos(x, y);
}

void TacticalCamera::setViewport(int width, int height)
{
	m_pinhole.setScreen(std::max(1, width), std::max(1, height));
	rebuildPinhole();
}

float TacticalCamera::verticalFov() const
{
	// RW 0x533590 Set_View_Plane(hfov, -1): half width = tan(hfov / 2), half height = half width / aspect
	const ICoord2D s = m_pinhole.size();
	const double aspect = (double)s.x / (double)s.y;
	// lane UI-6: the Widescreen view's Wider keeps the view plane height a 4:3 screen has (half height = tan(hfov / 2) * 3 / 4) beyond 4:3
	const double kFourThree = 4.0 / 3.0;
	const double divisor = (m_widescreenWider && aspect > kFourThree) ? kFourThree : aspect;
	return (float)(2.0 * std::atan(std::tan((double)m_fov * 0.5) / divisor));
}

float TacticalCamera::viewHorizontalFov() const
{
	// lane UI-6: the drawn view's horizontal angle from its vertical one and the aspect (the W3D view plane: half width = half height * aspect)
	const ICoord2D s = m_pinhole.size();
	const double aspect = (double)s.x / (double)s.y;
	return (float)(2.0 * std::atan(std::tan((double)verticalFov() * 0.5) * aspect));
}

void TacticalCamera::rebuildPinhole()
{
	m_pinhole.setFov(verticalFov());
	m_pinhole.set(m_eye, m_target);
}

void TacticalCamera::constraint(float out[4]) const
{
	out[0] = m_constraintLo[0];
	out[1] = m_constraintLo[1];
	out[2] = m_constraintHi[0];
	out[3] = m_constraintHi[1];
}

// Not retail (docs/BATTLE-LINES.md): the height of a low view over the ground under the camera. It follows the path of a ball of radius kBall rolling over
// the ground, so that it rises before a hill, comes down gently behind it and bumps do not shake the picture. The points are the map's own grid: they do not
// move with the camera
float TacticalCamera::clearOfGround(const Coord3D &eye) const
{
	constexpr float kClearance = 13.0f, kEase = 10.0f, kBall = 100.0f, kCell = 10.0f; // the clearance is past the near plane
	constexpr int kReach = 12;
	const int cx = (int)std::floor(eye.x / kCell), cy = (int)std::floor(eye.y / kCell);
	float low = m_logic->getGroundHeight(eye.x, eye.y);
	for (int gy = cy - kReach; gy <= cy + kReach + 1; ++gy)
	{
		for (int gx = cx - kReach; gx <= cx + kReach + 1; ++gx)
		{
			const float x = (float)gx * kCell, y = (float)gy * kCell, dx = x - eye.x, dy = y - eye.y;
			low = std::max(low, m_logic->getGroundHeight(x, y) - (dx * dx + dy * dy) / (2.0f * kBall));
		}
	}
	low += kClearance;
	const float over = eye.z - low;
	return low + 0.5f * (over + std::sqrt(over * over + kEase * kEase));
}

// Not retail (docs/BATTLE-LINES.md): below the game's own tilt the view would reach past the edge of the map behind the camera, so it comes closer to the
// point it looks at, until the ground low on the screen (the 0.95 of calcCameraConstraints) is on the map. (x, y, z) is the eye from that point
float TacticalCamera::edgeScale(float x, float y, float z, const Coord3D &pos) const
{
	float maxX = 0.0f, maxY = 0.0f;
	const float back = std::hypot(x, y);
	if (!m_freeTilt || m_pitch <= 0.0f || back <= 0.0f || !m_logic || !m_logic->getActiveExtent(maxX, maxY))
	{
		return 1.0f;
	}
	const float down = std::atan2(z, back) + std::atan(std::tan(verticalFov() * 0.5f) * 0.9f);
	const float reach = down < kPi * 0.5f ? back - z / std::tan(down) : back; // how far behind the point the screen shows ground
	const float dx = x / back * reach, dy = y / back * reach;
	float scale = 1.0f;
	scale = dx < 0.0f ? std::min(scale, pos.x / -dx) : dx > 0.0f ? std::min(scale, (maxX - pos.x) / dx) : scale;
	scale = dy < 0.0f ? std::min(scale, pos.y / -dy) : dy > 0.0f ? std::min(scale, (maxY - pos.y) / dy) : scale;
	constexpr float kClosest = 0.3f, kBlend = 0.1f; // never into the units; the first 0.1 radians below the game's tilt ease in
	return 1.0f + (std::max(kClosest, scale) - 1.0f) * std::min(1.0f, m_pitch / kBlend);
}

void TacticalCamera::buildPose(Coord3D &eye, Coord3D &target) const
{
	// RW 0x502858 mode 0 (ZH W3DView::buildCameraTransform)
	Coord3D pos = m_pos;
	// lane FX-4, RW 0x502936 .. 0x502950: the shake offset (state + 0x70 / + 0x74 = W3DView + 0x118 / + 0x11C, RW 0x489F96) moves the pivot's x, y first
	pos.x = m_shakeOffsetX + pos.x;
	pos.y = m_shakeOffsetY + pos.y;
	if (m_constraintValid)
	{
		pos.x = std::min(m_constraintHi[0], std::max(m_constraintLo[0], pos.x));
		pos.y = std::min(m_constraintHi[1], std::max(m_constraintLo[1], pos.y));
	}
	float sx = m_cameraOffset.x * m_zoom, sy = m_cameraOffset.y * m_zoom, sz = m_cameraOffset.z * m_zoom;
	float factor = 1.0f - m_groundLevel / sz;
	const float cp = std::cos(m_pitch), sp = std::sin(m_pitch);
	const float ca = std::cos(m_angle), sa = std::sin(m_angle);
	// pitch about the X axis, then the angle about the up axis
	const float py = sy * cp - sz * sp, pz = sy * sp + sz * cp;
	const float ax = sx * ca - py * sa, ay = sx * sa + py * ca;
	factor *= edgeScale(ax * factor, ay * factor, pz * factor, pos);
	eye.x = ax * factor + pos.x;
	eye.y = ay * factor + pos.y;
	eye.z = pz * factor + m_groundLevel;
	if (m_freeTilt && m_pitch > 0.0f && m_logic)
	{
		eye.z = clearOfGround(eye);
	}
	target.x = pos.x;
	target.y = pos.y;
	target.z = m_groundLevel;
	// lane FEAT-BLDFX-1: CameraShakerVolume's rotations (DONOR BFME2 0x65B09). Retail rotates the camera transform in place (Rotate_X / _Y / _Z);
	// here the eye stays and the look-at point turns by the local pitch and yaw (the roll goes to the presentation's up vector through
	// cameraShakeRoll). Presentation only.
	if (m_shakerAngles[0] != 0.0f || m_shakerAngles[1] != 0.0f)
	{
		float fx = target.x - eye.x, fy = target.y - eye.y, fz = target.z - eye.z;
		const float dist = std::sqrt(fx * fx + fy * fy + fz * fz);
		if (dist > 0.0f)
		{
			fx /= dist; fy /= dist; fz /= dist;
			// right = f x Z, up = right x f (the camera's local X and Y)
			float rx = fy * 1.0f - fz * 0.0f, ry = fz * 0.0f - fx * 1.0f, rz = 0.0f;
			float rl = std::sqrt(rx * rx + ry * ry + rz * rz);
			if (rl < 1e-6f)
			{
				rx = 1.0f; ry = 0.0f; rz = 0.0f;
				rl = 1.0f;
			}
			rx /= rl; ry /= rl; rz /= rl;
			const float ux = ry * fz - rz * fy, uy = rz * fx - rx * fz, uz = rx * fy - ry * fx;
			const float cp = std::cos(m_shakerAngles[0]), sp = std::sin(m_shakerAngles[0]);
			const float cy = std::cos(m_shakerAngles[1]), sy = std::sin(m_shakerAngles[1]);
			// Rx then Ry in the camera's local frame: forward = (sin(yaw) cos(pitch), -sin(pitch), cos(yaw) cos(pitch))
			const float lx = sy * cp, ly = -sp, lz = cy * cp;
			const float nx = rx * lx + ux * ly + fx * lz;
			const float ny = ry * lx + uy * ly + fy * lz;
			const float nz = rz * lx + uz * ly + fz * lz;
			target.x = eye.x + nx * dist;
			target.y = eye.y + ny * dist;
			target.z = eye.z + nz * dist;
		}
	}
}

void TacticalCamera::calcCameraConstraints()
{
	// RW 0x489364 (BFME1 W3DViewCalcCameraConstraintsBfme.cpp / ZH W3DView::calcCameraConstraints)
	if (!m_logic || !m_logic->terrain())
	{
		return;
	}
	m_constraintBoundary = m_logic->activeBoundary();
	float maxX = 0.0f, maxY = 0.0f;
	if (!m_logic->getActiveExtent(maxX, maxY)) // RW 0x489381: TheTerrainLogic vslot 0x20, the active boundary
	{
		return;
	}
	const ICoord2D s = m_pinhole.size();
	auto groundPoint = [&](float fracY, float &x, float &y) {
		ICoord2D px;
		px.x = (int)(0.5f * (float)s.x);
		px.y = (int)(fracY * (float)s.y);
		Coord3D o, d;
		m_pinhole.screenToRay(px, o, d);
		// Vector3::Find_X_At_Z / Find_Y_At_Z with a ray of any length
		const float t = (m_groundLevel - o.z) / d.z;
		x = o.x + d.x * t;
		y = o.y + d.y * t;
	};
	float cx, cy, bx, by;
	groundPoint(0.5f, cx, cy);
	groundPoint(0.95f, bx, by);
	const float dx = cx - bx, dy = cy - by;
	float offset = std::sqrt(dx * dx + dy * dy);
	if (std::isnan(offset))
	{
		offset = 0.0f;
	}
	if (offset > maxX * 0.25f)
	{
		offset = 0.0f;
	}
	m_constraintLo[0] = 0.0f + offset;
	m_constraintHi[0] = maxX - offset;
	m_constraintLo[1] = 0.0f + offset;
	m_constraintHi[1] = maxY - offset;
	m_constraintValid = true;
}

void TacticalCamera::setCameraTransform()
{
	// RW 0x48B7B1
	if (!m_constraintValid)
	{
		const float pitch = m_pitch;
		if (m_freeTilt)
		{
			m_pitch = 0.0f; // the edge of the map must not depend on the tilt: near the horizon it would jump
		}
		buildPose(m_eye, m_target);
		rebuildPinhole();
		calcCameraConstraints();
		m_pitch = pitch;
	}
	if (m_constraintValid && m_zoomLimited)
	{
		m_pos.x = std::min(m_constraintHi[0], std::max(m_constraintLo[0], m_pos.x));
		m_pos.y = std::min(m_constraintHi[1], std::max(m_constraintLo[1], m_pos.y));
	}
	buildPose(m_eye, m_target);
	rebuildPinhole();
}

void TacticalCamera::startMap(const GameLogic &logic, const WorldHeightMap &heights, const Dict *worldInfo, const Coord3D &start)
{
	m_logic = &logic;
	m_map = MapCameraValues::resolve(m_gd, worldInfo);
	// the settings object (RW 0x501162): min / max height, scroll scalar from the map or GameData
	m_minHeight = m_map.minHeight;
	m_maxHeight = m_map.maxHeight;
	m_scrollScalar = m_map.scrollSpeedScalar;
	m_field.build(heights, m_map.heightSmoothness, m_map.groundMinHeight, m_map.groundMaxHeight);
	m_pos = Coord3D{ 870.0f, 770.0f, 0.0f }; // RW 0x48B6A4: the view's position before the first look
	m_lockObject = INVALID_ID;
	m_followFactor = -1.0f;
	m_snapImmediate = false;
	m_pitch = m_defaultPitch;
	m_constraintValid = false;
	// RW 0x6311ED (the game start, between the load progress 0x5F and 0x61): setAngleAndPitchToDefault (view vslot 0x114), setZoomToDefault (0x13C), initHeightForMap (0x58),
	// setAngleAndPitchToDefault, setZoomToDefault, then resetCamera(waypoint, 0, 0, 0) (vslot 0xC8) with the local player's start waypoint or (50, 50, 0) (RW 0xBD88C4 = 50.0f)
	m_groundLevel = m_logic->getGroundHeight(m_pos.x, m_pos.y);
	computeCameraOffset(m_map, m_cameraOffset, m_angle, m_legacyOffset);
	setAngleAndPitchToDefault();
	setZoomToDefault();
	// initHeightForMap (BFME1 W3DViewInitHeightForMapBfme.cpp): the ground level under the position, never above 700; the settings' offset and angle
	m_groundLevel = std::min(m_logic->getGroundHeight(m_pos.x, m_pos.y), kMaxGroundLevel);
	computeCameraOffset(m_map, m_cameraOffset, m_angle, m_legacyOffset);
	m_constraintValid = false;
	setAngleAndPitchToDefault();
	setZoomToDefault();
	Coord3D where = start;
	where.z = 0.0f;
	resetCamera(&where);
	m_prevEye = m_committedEye = m_eye;
	m_prevTarget = m_committedTarget = m_target;
}

void TacticalCamera::lookAt(const Coord3D &world)
{
	// RW 0x48CEA3 / BFME2 W3DView::lookAt (0x48D55D): refresh the destination ground before rebuilding the view.
	m_pos.x = world.x;
	m_pos.y = world.y;
	m_pos.z = 0.0f;
	const float height = sampleTerrainHeight(m_pos.x, m_pos.y);
	if (height != m_groundLevel)
	{
		m_groundLevel = height;
		m_constraintValid = false;
	}
	setCameraTransform();
	// Retail jumps do not traverse the old view; both render endpoints must be the new pose, even between client frames.
	snapInterpolation();
	if (m_jumpHandler)
	{
		m_jumpHandler();
	}
}

void TacticalCamera::setLocation(const Coord3D &world, float angle, float pitch, float height)
{
	// ZH View::setLocation (bookmark restore, LookAtXlat CMSG_META_VIEW_VIEW1..8): apply position, ground level,
	// angle, pitch and height atomically before rebuilding the view, snapping interpolation, and notifying the
	// jump handler once with the complete restored pose.
	m_pos.x = world.x;
	m_pos.y = world.y;
	m_pos.z = 0.0f;
	const float terrain = sampleTerrainHeight(m_pos.x, m_pos.y);
	if (terrain != m_groundLevel)
	{
		m_groundLevel = terrain;
	}
	m_angle = normAngle(angle);
	m_pitch = pitch;
	if (m_freeTilt)
	{
		m_pitch += elevation() - std::min(kHighestView, std::max(kLowestView, elevation()));
	}
	else if (-kPitchLimit > m_pitch)
	{
		m_pitch = -kPitchLimit;
	}
	else if (m_pitch > kPitchLimit)
	{
		m_pitch = kPitchLimit;
	}
	m_heightAboveGround = height;
	if (m_zoomLimited)
	{
		if (m_heightAboveGround < m_minHeight)
		{
			m_heightAboveGround = m_minHeight;
		}
		if (m_heightAboveGround > zoomOutLimit())
		{
			m_heightAboveGround = zoomOutLimit();
		}
	}
	m_constraintValid = false;
	setCameraTransform();
	snapInterpolation();
	if (m_jumpHandler)
	{
		m_jumpHandler();
	}
}

void TacticalCamera::setAngle(float angle)
{
	m_angle = normAngle(angle);
	setCameraTransform();
}

void TacticalCamera::setPitch(float pitch)
{
	// RW 0x65E8D0
	m_pitch = pitch;
	if (-kPitchLimit > pitch)
	{
		m_pitch = -kPitchLimit;
	}
	else if (pitch > kPitchLimit)
	{
		m_pitch = kPitchLimit;
	}
	setCameraTransform();
}

void TacticalCamera::setAngleAndPitchToDefault()
{
	// RW 0x48CB99: View::setAngleAndPitchToDefault (the defaults), then the settings object's offset and angle
	m_angle = m_defaultAngle;
	m_pitch = m_defaultPitch;
	computeCameraOffset(m_map, m_cameraOffset, m_angle, m_legacyOffset);
	m_fov = 0.8726646f;
	setCameraTransform();
}

void TacticalCamera::setHeightAboveGround(float h)
{
	// RW 0x48CBFE
	m_heightAboveGround = h;
	if (m_zoomLimited)
	{
		if (m_heightAboveGround < m_minHeight)
		{
			m_heightAboveGround = m_minHeight;
		}
		if (m_heightAboveGround > zoomOutLimit()) // lane PLAY-1 / ZOOM-1: m_maxHeight unless the free camera or a zoom-out factor is on
		{
			m_heightAboveGround = zoomOutLimit();
		}
	}
	m_constraintValid = false;
	setCameraTransform();
}

// lane PLAY-1 (presentation option, not retail)
void TacticalCamera::setFreeCamera(bool on)
{
	if (m_free == on)
	{
		return;
	}
	m_free = on;
	if (!on && m_heightAboveGround > zoomOutLimit())
	{
		setHeightAboveGround(zoomOutLimit());
	}
	m_constraintValid = false;
}

// lane ZOOM-1 (presentation option, not retail)
void TacticalCamera::setZoomOutFactor(float factor)
{
	const float f = factor > 1.0f ? factor : 1.0f;
	if (f == m_zoomOutFactor)
	{
		return;
	}
	m_zoomOutFactor = f;
	if (m_zoomLimited && m_heightAboveGround > zoomOutLimit())
	{
		setHeightAboveGround(zoomOutLimit());
	}
	m_constraintValid = false;
}

float TacticalCamera::zoomOutLimit() const
{
	const float limit = m_maxHeight * m_zoomOutFactor;
	return m_free ? std::max(limit, freeMaxHeight()) : limit;
}

void TacticalCamera::setScrollFactor(float factor)
{
	m_gd.horizontalScrollSpeedFactor = factor;
	m_gd.verticalScrollSpeedFactor = factor;
}

float TacticalCamera::freeMaxHeight() const
{
	float maxX = 0.0f, maxY = 0.0f;
	if (m_logic && m_logic->terrain() && m_logic->terrain()->getExtent(0, maxX, maxY))
	{
		return std::max(m_maxHeight, std::max(maxX, maxY));
	}
	return m_maxHeight;
}

float TacticalCamera::farPlane() const
{
	return m_clipDepthMultiplier * 1800.0f + 2.0f * fogShift(); // RW 0x48B7B1: GlobalData + 0x950 (1.0) times 1800; lane PLAY-1 / ZOOM-1: the extra eye distance
}

float TacticalCamera::fogShift() const
{
	if ((!m_free && m_zoomOutFactor <= 1.0f) || m_cameraOffset.z <= 0.0f)
	{
		return 0.0f;
	}
	const float retailZoom = (m_maxHeight + m_terrainHeight) / m_cameraOffset.z;
	if (m_zoom <= retailZoom)
	{
		return 0.0f;
	}
	const float len = std::sqrt(m_cameraOffset.x * m_cameraOffset.x + m_cameraOffset.y * m_cameraOffset.y + m_cameraOffset.z * m_cameraOffset.z);
	return len * (m_zoom - retailZoom);
}

void TacticalCamera::zoomIn()
{
	setHeightAboveGround(m_heightAboveGround * 0.96f - 1.0f); // RW 0x65E803 (0xC0C320 = 0.96f)
}

void TacticalCamera::zoomOut()
{
	setHeightAboveGround(m_heightAboveGround * 1.05f + 1.0f); // RW 0x65E82A (0xBF3DCC = 1.05f)
}

void TacticalCamera::setZoomToDefault()
{
	// BFME1 W3DView::setZoomToDefault (retail 0x743060): the zoom that puts the camera at the maximum height over the terrain around the position
	float terrain = heightAroundPos(m_pos.x, m_pos.y);
	if (m_field.ready())
	{
		terrain = m_field.sample(m_pos.x, m_pos.y);
	}
	m_zoom = (m_maxHeight + terrain) / m_cameraOffset.z;
	m_heightAboveGround = m_maxHeight;
	m_constraintValid = false;
	setCameraTransform();
}

void TacticalCamera::resetCamera(const Coord3D *location)
{
	// BFME1 W3DView::resetCamera (retail 0x743640) with no duration (RW's click on the middle button: 0x83AD90, the game start: RW 0x63135B -> view slot 0xC8 = RW 0x48D26B)
	m_scrollDistance = 0.0f; // lane BFME2CAMP1: RW 0x48D286 -> RW 0x485126
	if (location)
	{
		m_pos = *location;
	}
	m_minHeight = m_map.minHeight;
	m_maxHeight = m_map.maxHeight;
	m_scrollScalar = m_map.scrollSpeedScalar;
	const float terrain = sampleTerrainHeight(m_pos.x, m_pos.y);
	if (terrain != m_groundLevel)
	{
		m_groundLevel = terrain;
	}
	m_zoom = (m_maxHeight + m_groundLevel) / m_cameraOffset.z;
	m_heightAboveGround = m_maxHeight;
	computeCameraOffset(m_map, m_cameraOffset, m_angle, m_legacyOffset);
	m_fov = 0.8726646f;
	m_pitch = 0.0f;
	setCameraTransform();
}

int TacticalCamera::scrollBy(float dx, float dy)
{
	// RW 0x48C774
	if (dx == 0.0f && dy == 0.0f)
	{
		return 0;
	}
	m_scrollX = dx;
	m_scrollY = dy;
	const ICoord2D s = m_pinhole.size();
	const int halfW = s.x / 2, halfH = s.y / 2;
	const float aspectInt = (float)(s.x / s.y);
	Coord3D o, d;
	m_pinhole.screenToRay({ halfW, halfH }, o, d);
	float fx = d.x, fy = d.y;
	const float len2 = fx * fx + fy * fy;
	if (len2 != 0.0f)
	{
		const float inv = 1.0f / std::sqrt(len2); // RW 0x441C56 is a fast inverse square root (S-452)
		fx *= inv;
		fy *= inv;
	}
	const float S = m_zoom * 0.25f * m_scrollScalar;
	const float moveX = (dx * fy + (-fx) * dy) * S;
	const float moveY = (dx * (-fx) * aspectInt + (-fy) * dy) * S;
	// lane BFME2CAMP1, RW 0x48C9B9 .. 0x48C9D4: + 0x24F4 += the move's length (Coord3D::length RW 0x403111, the z part 0), x87, stored as a float
	m_scrollDistance = (float)(std::sqrt((double)moveX * (double)moveX + (double)moveY * (double)moveY) + (double)m_scrollDistance);
	m_pos.x += moveX;
	m_pos.y += moveY;
	int mask = 0;
	if (m_constraintValid)
	{
		if (m_constraintLo[0] > m_pos.x)
		{
			mask |= 1;
		}
		if (m_pos.x > m_constraintHi[0])
		{
			mask |= 2;
		}
		if (m_constraintLo[1] > m_pos.y)
		{
			mask |= 4;
		}
		if (m_pos.y > m_constraintHi[1])
		{
			mask |= 8;
		}
	}
	setCameraTransform();
	return mask;
}

float TacticalCamera::elevation() const
{
	return std::atan2(m_cameraOffset.z, std::hypot(m_cameraOffset.x, m_cameraOffset.y)) - m_pitch;
}

void TacticalCamera::climb(float radians)
{
	m_freeTilt = true;
	const float now = elevation();
	m_pitch -= std::min(kHighestView, std::max(kLowestView, now + radians)) - now;
	setCameraTransform();
}

void TacticalCamera::setCameraLock(ObjectID id)
{
	m_lockObject = id;
	m_followFactor = -1.0f;
	if (id != INVALID_ID)
	{
		m_snapImmediate = false;
	}
}

int TacticalCamera::lockTarget(Coord3D &position) const
{
	if (m_objectSource)
	{
		return m_objectSource(m_lockObject, position);
	}
	const Object *obj = m_logic ? m_logic->findObjectByID(m_lockObject) : nullptr;
	if (!obj)
	{
		return 0;
	}
	position = *obj->getPosition();
	return 1;
}

// ---- lane PORT-439: FOCAL_LENGTH_CAMERA (script action 389) on the view ----

// RW 0x8DAEEE: 12 / tan(radians / 2); the argument is halved in float (RW 0xBD869C), the tangent is the x87 double form (RW 0xA3D698), and a
// zero tangent (fucompi) answers the pooled 1.0e10 (RW 0xBF7328) instead of dividing
float TacticalCamera::fovToFocalLength(float radians)
{
	const float half = radians * 0.5f; // RW 0x8DAEF3 * the pooled 0.5
	const double t = std::tan((double)half); // RW 0xA3D698, the msvcr71 double tan
	if (t == 0.0)
	{
		return 1.0e10f; // RW 0x8DAF1B: fld [0xBF7328]
	}
	return (float)(12.0 / t); // RW 0x8DAF12: fdivr the pooled 12.0 (RW 0xBD88D0)
}

// RW 0x8DAF22: a focal length <= 0 answers the pooled pi / 2 (RW 0xBD89D0, 1.5707964); else 2 * atan(12 / mm) (x87 double atan RW 0xA3D854,
// the doubling is fadd st0,st0, a float add of the result to itself)
float TacticalCamera::focalLengthToFov(float mm)
{
	if (mm <= 0.0f) // RW 0x8DAF28: comiss against the pooled 0.0 (RW 0xC1B594), jbe
	{
		return 1.5707964f;
	}
	const double a = std::atan(12.0 / (double)mm); // RW 0x8DAF31 fld 12.0, fdiv [esp+8], RW 0xA3D854
	const float f = (float)a;
	return f + f; // RW 0x8DAF46: fadd st(0), st(0)
}

// RW 0x8DAF6C: the same angle in degrees: focalLengthToFov(mm) * 57.295776 (the pooled 180 / pi, RW 0xBD18FC)
static float focalLengthToFovDegrees(float mm)
{
	return TacticalCamera::focalLengthToFov(mm) * 57.2957763671875f;
}

// RW 0x48885E View::setFocalLength(float focal, int msec, float easeInMs, float easeOutMs), called by RW 0x7BB627 from the action's case
void TacticalCamera::setFocalLength(float focalLengthMm, int milliseconds, float easeInMs, float easeOutMs)
{
	const int ms = milliseconds < 1 ? 1 : milliseconds; // RW 0x488866: cmp edi, 1 / cmovl 1
	m_focalActive = true;                               // RW 0x48886B: byte + 0x254 = 1
	m_focalFrames = ms / 33;                            // RW 0x48887A: idiv TheW3DFrameLengthInMsec (RW 0xDC7A8C)
	if (m_focalFrames < 1)
	{
		m_focalFrames = 1; // RW 0x488880: cmp eax, 1 / the floor of 1
	}
	m_focalFrame = 0; // RW 0x488898: and dword [esi + 0x230], 0
	m_fovFromDegrees = m_fov * 57.2957763671875f; // RW 0x488888: View + 0x6C * the pooled 57.295776 (RW 0xBD18FC) -> + 0x23C
	m_focalTo = focalLengthMm;                    // RW 0x4888E3: [ebp + 8] -> + 0x238
	m_fovToDegrees = focalLengthToFovDegrees(focalLengthMm); // RW 0x4888B5: vslot 0x21C (RW 0x65EB68) -> + 0x240
	m_focalFrom = fovToFocalLength(m_fov);                   // RW 0x4888CC: vslot 0x218 (RW 0x65EB57) -> + 0x234
	// RW 0x488905: the ease's fractions are ease / the action's milliseconds (the constructor's third argument, cvtsi2ss of edi's ms): the
	// argument order is (easeIn, easeOut, divisor) at [esp], [esp + 4], [esp + 8]
	m_focalEase.setEaseTimes(easeInMs / (float)ms, easeOutMs / (float)ms);
	if (m_focalFrames == 1)
	{
		updateFocalLength(); // RW 0x488911: frames == 1 runs one step at once
	}
}

// RW 0x4866A7: one client frame of the focal-length animation, the + 0x254 branch of the view's update RW 0x48A953
void TacticalCamera::updateFocalLength()
{
	if (!m_focalActive)
	{
		return; // the caller tests + 0x254
	}
	++m_focalFrame; // RW 0x4866AE: inc dword [esi + 0x230]
	if (m_disableCameraMovements)
	{
		// RW 0x4866C7: GlobalData + 0x9A4 (DisableCameraMovements) set -> jl 0x486755 / jmp 0x48674E: no angle is written at all this frame; the wait
		// frame (a >= frames) still ends the animation
		if (m_focalFrame >= m_focalFrames)
		{
			m_focalActive = false;
		}
		return;
	}
	const int f = m_focalFrame;
	if (f <= m_focalFrames) // RW 0x4866DD: cmp eax, ecx / jg 0x48672B (past the wait frame)
	{
		// RW 0x4866E1: the ease of the fraction frame / frames (cvtsi2ss, divss), RW 0x70FD72's parabolic form
		const float p = (float)f / (float)m_focalFrames;
		const float e = m_focalEase(p);
		// RW 0x486701: from + (to - from) * e, in degrees, then * 0.017453292 (RW 0xBD1900) into View + 0x6C
		m_fov = (m_fovFromDegrees + (m_fovToDegrees - m_fovFromDegrees) * e) * 0.01745329238474369f;
	}
	if (m_focalFrame >= m_focalFrames) // RW 0x48672B: the last frame writes the target angle exactly
	{
		m_fov = m_fovToDegrees * 0.01745329238474369f; // RW 0x486739: + 0x240 * 0.017453292
		m_focalActive = false;                         // RW 0x48674E: byte + 0x254 = 0
	}
}

void TacticalCamera::update(bool uiScrolling, bool gamePaused)
{
	// RW 0x48BCF2
	if (!m_logic)
	{
		return;
	}
	if (m_logic->terrain() && m_logic->activeBoundary() != m_constraintBoundary)
	{
		// MAP_SWITCH_BORDER: TerrainLogic::setActiveBoundary ends with TheTacticalView vslot 0x1B8 (RW 0x680EE6 -> 0x48B69F), calcCameraConstraints with the
		// camera as it is; the client sees the logic's switch at its next frame (S-7665). The next setCameraTransform clamps to the new constraints
		calcCameraConstraints();
	}
	++m_frame;
	// lane PORT-439: the view's per-frame camera steps (RW 0x48A953's branches); the focal-length one is + 0x254 -> RW 0x4866A7
	updateFocalLength();
	bool recalc = false, scripted = false;
	if (m_lockObject == INVALID_ID)
	{
		m_followFactor = -1.0f;
	}
	else
	{
		Coord3D lockPos;
		const int found = lockTarget(lockPos);
		if (found < 0)
		{
			// SMOOTH-1: the object is newer than the presented snapshot (created in a frame not shown yet): keep the lock, no move this frame
		}
		else if (found == 0)
		{
			m_lockObject = INVALID_ID; // RW: slot 0x19C (loses the lock)
			m_followFactor = -1.0f;
		}
		else
		{
			if (m_followFactor < 0.0f)
			{
				m_followFactor = 0.05f;
			}
			else
			{
				m_followFactor += 0.05f;
				if (m_followFactor > 1.0f)
				{
					m_followFactor = 1.0f;
				}
			}
			const Coord3D objPos = lockPos;
			Coord3D cur = m_pos;
			const float snapThresholdSq = m_gd.partitionCellSize * m_gd.partitionCellSize;
			const float distX = cur.x - objPos.x, distY = cur.y - objPos.y;
			const float curDistSq = distX * distX + distY * distY;
			if (m_snapImmediate)
			{
				cur.x = objPos.x;
				cur.y = objPos.y;
			}
			else
			{
				const float ddx = objPos.x - cur.x, ddy = objPos.y - cur.y;
				if (m_lockType == LOCK_TETHER)
				{
					if (curDistSq >= snapThresholdSq)
					{
						const float ratio = (1.0f - snapThresholdSq / curDistSq) * m_gd.easeFactor;
						cur.x += ddx * ratio;
						cur.y += ddy * ratio;
					}
					else
					{
						const float ratio = 0.01f * m_lockDistance;
						cur.x += (objPos.x - cur.x) * ratio;
						cur.y += (objPos.y - cur.y) * ratio;
					}
				}
				else
				{
					cur.x += ddx * m_followFactor;
					cur.y += ddy * m_followFactor;
				}
			}
			m_pos = cur;
			m_snapImmediate = false;
			m_groundLevel = objPos.z;
			scripted = true;
			recalc = true;
		}
	}

	// lane FX-4, RW 0x48C0E8 .. 0x48C16E: the shake. At or below 0.01 (RW 0xBE5600) it ends (intensity and offset 0, the view is not rebuilt for it); above,
	// the offset is the intensity along the angle, and (GlobalData + 0xEA6 / + 0xEA7, the panorama screenshot's slice flags, false / true outside one) the
	// intensity decays by 0.75 (RW 0xBDC628) and the angle turns half a turn; the view is rebuilt (RW vslot 0x198 asks for a scripted camera move: none here)
	if (m_shakeIntensity <= 0.01f)
	{
		m_shakeIntensity = 0.0f;
		m_shakeOffsetX = 0.0f;
		m_shakeOffsetY = 0.0f;
	}
	else
	{
		m_shakeOffsetX = m_shakeIntensity * m_shakeCos;
		m_shakeOffsetY = m_shakeSin * m_shakeIntensity;
		m_shakeIntensity = m_shakeIntensity * 0.75f;
		m_shakeCos = 0.0f - m_shakeCos;
		m_shakeSin = 0.0f - m_shakeSin;
		recalc = true;
	}
	// lane FEAT-BLDFX-1: the CameraShakerVolume rotations of this client frame (DONOR BFME2 0x65B09 Compute_Rotations over the active shakers), then
	// a 1/30 s step of their elapsed time (RW 0x65D52's Timestep). The distance test uses the camera's own position (the W3DView transform).
	{
		float angles[3];
		m_cameraShakers.anglesAt(m_eye, angles);
		const bool moved = angles[0] != m_shakerAngles[0] || angles[1] != m_shakerAngles[1] || angles[2] != m_shakerAngles[2];
		m_shakerAngles[0] = angles[0];
		m_shakerAngles[1] = angles[1];
		m_shakerAngles[2] = angles[2];
		if (moved || !m_cameraShakers.shakers().empty())
		{
			recalc = true;
		}
		m_cameraShakers.step(1.0f / 30.0f);
	}

	if (m_lockObject == INVALID_ID)
	{
		const float height = sampleTerrainHeight(m_pos.x, m_pos.y);
		float terrain = height;
		if (m_field.ready())
		{
			if (uiScrolling && !scripted)
			{
				terrain = std::min(height, 700.0f);
				if (terrain != m_groundLevel)
				{
					m_groundLevel = terrain;
					m_constraintValid = false;
				}
			}
		}
		m_terrainHeight = terrain;
		m_currentHeightAboveGround = m_cameraOffset.z * m_zoom - m_terrainHeight;
		if (m_okToAdjustHeight && !gamePaused)
		{
			float desiredZoom = (float)(((double)m_heightAboveGround + (double)m_terrainHeight) / (double)m_cameraOffset.z);
			if (scripted)
			{
				m_heightAboveGround = m_currentHeightAboveGround;
				desiredZoom = m_zoom;
			}
			if (uiScrolling)
			{
				const float scrollLen = std::sqrt(m_scrollX * m_scrollX + m_scrollY * m_scrollY);
				if (m_gd.scrollAmountCutoff > scrollLen || m_minHeight > m_currentHeightAboveGround
					|| (m_gd.enforceMaxCameraHeight && zoomOutLimit() < m_currentHeightAboveGround)) // lane PLAY-1 / ZOOM-1: m_maxHeight at retail settings
				{
					const float adj = (desiredZoom - m_zoom) * m_gd.cameraAdjustSpeed;
					if (std::fabs((double)adj) >= 0.0001)
					{
						m_zoom += adj;
						recalc = true;
					}
				}
			}
			else
			{
				const float adj = (m_zoom - desiredZoom) * m_gd.cameraAdjustSpeed;
				if (std::fabs((double)adj) >= 0.0001)
				{
					if (scripted)
					{
						m_zoom = desiredZoom;
					}
					else
					{
						m_zoom -= adj;
						recalc = true;
					}
				}
			}
		}
	}
	else
	{
		// the locked branch: the zoom that keeps the camera a lock height above the object (RW 0x485A9A: height / offset.z)
		Coord3D lockPos;
		if (lockTarget(lockPos) > 0)
		{
			const float h = lockPos.z + m_gd.lockHeightDelta;
			m_zoom = m_gd.defaultMaxHeight > 1.0f ? h / m_cameraOffset.z : 1.0f;
			recalc = true;
		}
	}
	refreshCameraOffset();
	if (recalc)
	{
		setCameraTransform();
	}
}

// lane FX-4: RW 0x486D86 W3DView::shake
void TacticalCamera::shake(const Coord3D &epicenter, int type, float angle)
{
	if (!m_gd.haveShake())
	{
		++m_shakesWithoutData;
		return;
	}
	m_shakeCos = (float)std::cos((double)angle); // MSVCR71 cos / sin (x87, double), stored as float
	m_shakeSin = (float)std::sin((double)angle);
	const float base = type >= 0 && type < 6 ? m_gd.shakeIntensity[type] : 0.0f;
	const float dx = epicenter.x - m_pos.x, dy = epicenter.y - m_pos.y;
	const float dist = (float)std::sqrt((double)(dx * dx + dy * dy));
	// a MaxShakeRange of 0 (no retail data) with the epicenter at the view would be 0 / 0 (a NaN view in retail too): presentation code, not shaken here
	if (dist <= m_gd.maxShakeRange && m_gd.maxShakeRange > 0.0f)
	{
		m_shakeIntensity = (1.0f - dist / m_gd.maxShakeRange) * base + m_shakeIntensity;
		if (m_gd.maxShakeIntensity <= m_shakeIntensity && m_shakeIntensity != m_gd.maxShakeIntensity)
		{
			m_shakeIntensity = m_gd.maxShakeIntensity;
		}
	}
}

std::vector<std::string> TacticalCamera::acceptanceStops()
{
	return {
		"[S-450] camera pose: the eye / target maths is RW 0x502858's mode 0 read against ZH W3DView::buildCameraTransform (the rotation about X then Z, the ground level factor); the movement "
		"modes 1 .. 4 of the state (scripted moves, rotate / zoom / pitch cameras, the waypoint path), the slave camera and the FXPitch / real-zoom variants are not ported; the "
		"shake (RW 0x486D86, lane FX-4) needs the GameData shake fields (a GameData without them does not shake); CameraShakerVolume is ported by lane FEAT-BLDFX-1 (RW 0x5DFE90 -> donor BFME2 0x65DAD Add_Camera_Shake / 0x65B09 Compute_Rotations; its random fudge uses a private fixed-seed generator, S-687)",
		"[S-451] GameData: the camera keys must all be present in the install's GameData (their constructor defaults at RW 0x642A00 .. 0x6437FF were resolved for the height, pitch and "
		"scroll limits only); a mod that deletes one gets an error here, retail would keep the constructor value",
		"[S-452] scrolling: RW 0x441C56 (the normalisation of the heading of the centre pick ray) is a fast inverse square root (magic 0xBE6EB508 and two Newton steps), the port divides by "
		"std::sqrt: the scroll length differs by about 1e-5; the camera maths is plain float32, not compared with an oracle run of the binary",
		"[S-453] game start: RW 0x6311ED (load progress 0x5F .. 0x61) calls setAngleAndPitchToDefault and setZoomToDefault (view vslots 0x114 / 0x13C), initHeightForMap (0x58), the same two "
		"again, then resetCamera (vslot 0xC8) at the local player's Player_N_Start waypoint (name built by RW 0x6311A0) or (50, 50, 0); ported in that order (differs from BFME1's "
		"lookAt + initHeightForMap); the AltCamera trigger area scale (RW View + 0xA0 / + 0xA8, GameLogic AI + 0xBC / + 0xC0) is not applied",
		"[S-454] LookAt translator (RW 0x83AC4A, 0x83B471; narrowed by lane BACKLOG3 with the BFME2 decomp's BfmeOwnVVD sources, tier A): ported: the scrolls, the "
		"rotation, the zoom, the bookmarks (INPUT-1), the input-disabled stop of a held scroll (InGameUI vslot 0x17C, + 0x810) and the keys following TheKeyboard's "
		"state (RW 0x83BAF8; INFERENCE: the keyboard is reset when the window loses the focus, as ZH's); TARGET FACT: the RMB anchor clamp (RW 0x83B75E) needs "
		"InGameUI + 0x8C4, which RotWK 2.01 never sets (only the constructor RW 0x6A7234 writes it, 0): there is nothing to port. Not ported: the object-follow "
		"view's branch (RW 0x83B029: View vslot 0x1CC = View + 0x2449, set by W3DView RW 0x48A72D and cleared by RW 0x486F76 / 0x48713E: rotation and pitch at the "
		"mouse region's edges), the view's mouse lock of a middle button rotation (View vslot 0x1A4), the right button scroll's end under InGameUI vslot 0xCC "
		"(+ 0x98C, set by vslot 0xC4 RW 0x69B507), the left-button test of the edge scroll's selecting gate (TheMouse's status), the bookmark message's slot "
		"number, the message 0x452 (View vslot 0x74), the scroll's other consumer (RW 0x83B851's global), the replay camera sample (RW 0x83B9FA: message 0x447), "
		"the War of the Ring strategic view (RW 0xDE4958, its own translator RW 0x838EBA / 0x8392A7)",
		"[S-455] field of view: the horizontal field of view is 50 degrees (View + 0x6C) and the view plane's height follows the viewport aspect (RW CameraClass +0xE8 is set elsewhere "
		"from the viewport: assumed equal to the window's)",
		"[S-456] timing: the camera and the scroll translator advance once per client frame at 30 frames a second (retail: UseFPSLimit Yes, FramesPerSecondLimit 30; the translator reads "
		"timeGetTime for the edge scroll ramp); the render interpolates between two client frames, retail does not",
		"[S-3501] Max zoom-out (lane ZOOM-1, an OpenBFME option, not retail): the player's zoom-out limit is the map's max height times OpenBFMEMaxZoomOut (default 2.5; "
		"retail is 1: RW 0x48CBFE); beyond 1x the far plane and the fog ranges move out by the extra eye distance, and the map's whole terrain is drawn (retail "
		"draws a window of it around the camera: GameData DrawEntireTerrain No) without model LOD switching (S-3402): RotWK has no picture from that height to compare with",
	};
}

void DisplayedCameraView::present(int width, int height, double alpha)
{
	// the device's applyCamera (lane SMOOTH-1): interpolate the completed client-frame interval
	// [previous, committed] by alpha so live mid-tick mutations do not jump ahead and snap back at commitFrame().
	const float a = (float)alpha;
	auto mix = [a](const Coord3D &p, const Coord3D &q) { return Coord3D{ p.x + (q.x - p.x) * a, p.y + (q.y - p.y) * a, p.z + (q.z - p.z) * a }; };
	setScreen(width, height);
	setFov(cam->verticalFov());
	set(mix(cam->previousEye(), cam->committedEye()), mix(cam->previousTarget(), cam->committedTarget()));
}

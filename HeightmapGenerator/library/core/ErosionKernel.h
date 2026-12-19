// Advanced Terrain Erosion Filter by Rune Skovbo Johansen, adapted for
// HeightmapGen's CPU height sources. The erosion and Phacelle noise algorithms
// are derived from https://www.shadertoy.com/view/wXcfWn and
// https://github.com/lpmitchell/AdvancedTerrainErosion.
// Copyright (c) 2025 Rune Skovbo Johansen; C# reference (c) 2026 Luke Mitchell.
// This file is subject to the Mozilla Public License, v. 2.0.
// See https://mozilla.org/MPL/2.0/.

#pragma once
#include "HeightmapGenAPI.h"
#include "WorldNoise.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace erosion {

constexpr double pi = 3.1415926535897932384626433832795;
constexpr double tau = 2.0 * pi;
constexpr double epsilon = 1e-10;

struct Vec2d {
	double x = 0.0;
	double y = 0.0;
	Vec2d operator+(Vec2d b) const { return {x + b.x, y + b.y}; }
	Vec2d operator-(Vec2d b) const { return {x - b.x, y - b.y}; }
	Vec2d operator*(double s) const { return {x * s, y * s}; }
	Vec2d& operator+=(Vec2d b) { x += b.x; y += b.y; return *this; }
};

struct PhacelleSample {
	double cosine;
	double sine;
	Vec2d side;
};

struct FilterSample {
	double heightDelta;
	double ridgeMap;
	double magnitude;
};

inline double clamp01(double x) { return std::clamp(x, 0.0, 1.0); }
inline double lerp(double a, double b, double t) { return a + (b - a) * t; }
inline double length(Vec2d v) { return std::sqrt(v.x * v.x + v.y * v.y); }
inline double dot(Vec2d a, Vec2d b) { return a.x * b.x + a.y * b.y; }

inline double easeOut(double t) {
	const double v = 1.0 - clamp01(t);
	return 1.0 - v * v;
}

inline double smoothStart(double t, double smoothing) {
	if (smoothing <= 0.0) return t;
	if (t >= smoothing) return t - 0.5 * smoothing;
	return 0.5 * t * t / smoothing;
}

inline double powInv(double t, double power) {
	return 1.0 - std::pow(1.0 - clamp01(t), power);
}

inline Vec2d cellOffset(int64_t x, int64_t y, uint64_t seed) {
	const uint64_t h = worldNoise::cellHash(x, y, seed);
	const uint64_t hx = worldNoise::mix(h);
	const uint64_t hy = worldNoise::mix(h ^ 0xd1b54a32d192ed03ULL);
	return {worldNoise::unit(hx) - 0.5, worldNoise::unit(hy) - 0.5};
}

inline PhacelleSample phacelleNoise(Vec2d p, Vec2d direction, double cellScale,
	double normalization, uint64_t seed) {
	const Vec2d side{-direction.y * cellScale * tau, direction.x * cellScale * tau};
	const double cellX = std::floor(p.x);
	const double cellY = std::floor(p.y);
	const Vec2d fraction{p.x - cellX, p.y - cellY};
	Vec2d phase{};
	double weightSum = 0.0;

	// Each cell has a stable world-coordinate pivot. The compactly supported
	// 4x4 blend avoids grid seams while allowing local stripe direction changes.
	for (int i = -1; i <= 2; ++i) {
		for (int j = -1; j <= 2; ++j) {
			const Vec2d random = cellOffset(int64_t(cellX) + i, int64_t(cellY) + j, seed);
			const Vec2d fromCell = fraction - Vec2d{double(i) + random.x, double(j) + random.y};
			const double distanceSquared = dot(fromCell, fromCell);
			// exp(-2*dÂ˛) - 0.01111 is zero beyond this radius.
			if (distanceSquared >= 2.249954837665299) continue;
			const double weight = std::exp(-2.0 * distanceSquared) - 0.01111;
			const double angle = dot(fromCell, side) + tau * 0.25;
			phase.x += std::cos(angle) * weight;
			phase.y += std::sin(angle) * weight;
			weightSum += weight;
		}
	}

	if (weightSum <= epsilon) return {0.0, 0.0, side};
	phase = phase * (1.0 / weightSum);
	const double magnitude = std::max({length(phase), 1.0 - normalization, epsilon});
	return {phase.x / magnitude, phase.y / magnitude, side};
}


struct State {
	double strength, frequency, roundingMultiplier, magnitude, heightDelta;
	double mask, ridgeMask, ridgeTarget;
	Vec2d gullySlope;
	double fadeTarget;
};

inline State initial(Vec2d inputSlope, double fade, const ErosionFilterSettings& cfg) {
	State s{};
	s.fadeTarget = fade;
	s.strength = double(cfg.strength) * cfg.erosionScale;
	s.frequency = 1.0 / (double(cfg.erosionScale) * cfg.cellScale);
	s.roundingMultiplier = 1.0;
	s.magnitude = 0.0;
	s.heightDelta = 0.0;
	s.fadeTarget = std::clamp(s.fadeTarget, -1.0, 1.0);

	const double slopeLength = std::max(length(inputSlope), epsilon);
	const double inputRounding = lerp(cfg.creaseRounding, cfg.ridgeRounding,
		clamp01(s.fadeTarget + 0.5)) * cfg.inputRounding;
	s.mask = easeOut(smoothStart(slopeLength * cfg.inputOnset,
		inputRounding * cfg.inputOnset));
	s.ridgeMask = easeOut(slopeLength * cfg.ridgeInputOnset);
	s.ridgeTarget = s.fadeTarget;

	const Vec2d assumed = inputSlope * (double(cfg.assumedSlope) / slopeLength);
	s.gullySlope = inputSlope * (1.0 - cfg.assumedSlopeMix)
		+ assumed * cfg.assumedSlopeMix;

	return s;
}

inline PhacelleSample oriented(Vec2d p, const State& s, const ErosionFilterSettings& cfg, uint64_t seed) {
	const double directionLength = length(s.gullySlope);
	const Vec2d direction = directionLength > epsilon
		? s.gullySlope * (1.0 / directionLength) : Vec2d{};
	PhacelleSample phacelle = phacelleNoise(p * s.frequency, direction,
		cfg.cellScale, cfg.normalization, seed);
	phacelle.side = phacelle.side * -s.frequency;
	return phacelle;
}

inline void advance(State& s, PhacelleSample phacelle, const ErosionFilterSettings& cfg) {
	const double sloping = std::abs(phacelle.sine);
	const double slopeSign = (phacelle.sine > 0.0) - (phacelle.sine < 0.0);
	s.gullySlope += phacelle.side * (slopeSign * s.strength * cfg.gullyWeight);

	const double fadedGully = lerp(s.fadeTarget, phacelle.cosine * cfg.gullyWeight, s.mask);
	s.heightDelta += fadedGully * s.strength;
	s.magnitude += s.strength;
	s.fadeTarget = fadedGully;

	const double octaveRounding = lerp(cfg.creaseRounding, cfg.ridgeRounding,
		clamp01(phacelle.cosine + 0.5)) * s.roundingMultiplier;
	const double newMask = easeOut(smoothStart(sloping * cfg.gullyOnset,
		octaveRounding * cfg.gullyOnset));
	s.mask = powInv(s.mask, cfg.detail) * newMask;

	s.ridgeTarget = lerp(s.ridgeTarget, phacelle.cosine, s.ridgeMask);
	s.ridgeMask *= easeOut(sloping * cfg.ridgeGullyOnset);

	s.strength *= cfg.gain;
	s.frequency *= cfg.lacunarity;
	s.roundingMultiplier *= cfg.octaveRounding;
}

inline FilterSample erosionFilter(Vec2d p, Vec2d inputSlope, double fadeTarget,
	const ErosionFilterSettings& cfg, uint64_t seed) {
	auto s = initial(inputSlope, fadeTarget, cfg);
	for (int octave = 0; octave < cfg.octaves; ++octave)
		advance(s, oriented(p, s, cfg, seed), cfg);
	return {s.heightDelta, s.ridgeTarget * (1.0 - s.ridgeMask), s.magnitude};
}

} // namespace erosion

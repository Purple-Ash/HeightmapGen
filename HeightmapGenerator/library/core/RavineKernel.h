// CPU, world-space adaptation of the slope-guided procedural ravines in
// Grenier et al., Computer Graphics Forum 43(1), 2024, doi:10.1111/cgf.14992.
// The sparse Gabor field is keyed by world cells instead of a fixed image UV.
// See differences.md for the differences from the paper and its demo.

#pragma once
#include "TerrainMath.h"
#include "WorldNoise.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ravines {

using terrainMath::pi;
using terrainMath::smoothstep;
using terrainMath::tau;
using terrainMath::Vec2d;

// Each noise field of one generator derives its own seed from the shared one.
constexpr uint64_t crestSeedSalt = 0xbb67ae8584caa73bULL;
constexpr uint64_t secondLevelSeedSalt = 0x3c6ef372fe94f82bULL;

// Crest detail has this many times the ravine frequency.
constexpr double crestFrequencyRatio = 4.0;

struct ComplexField {
	double real = 0, imag = 0;
	double realDx = 0, realDy = 0;
	double imagDx = 0, imagDy = 0;
};

struct Pattern {
	double height, gradX, gradY, ridge, phase;
};

inline double profile(double real, double imag, double rounding, bool radialAttenuation) {
	const double phi = std::atan2(imag, real);
	const double radius = std::hypot(real, imag);
	const double alpha = 1.0 + 2.0 * std::sqrt(rounding);
	const double angular = std::sqrt(alpha * (phi / pi) * (phi / pi) + rounding) - std::sqrt(rounding);
	const double radial = radialAttenuation ? (2.0 / pi) * std::atan(24.0 * radius) : 1.0;
	// 0.5 as in the authors' demo. The paper uses the average of the angular profile.
	return radial * angular + (1.0 - radial) * 0.5;
}

inline ComplexField gaborField(Vec2d p, Vec2d direction, double frequency, uint64_t seed) {
	// Each cell has one deterministic impulse. The Gaussian footprint is local,
	// so the same position is evaluated independently in any chunk order.
	const double sx = p.x * frequency, sy = p.y * frequency;
	const int64_t cellX = int64_t(std::floor(sx)), cellY = int64_t(std::floor(sy));
	const double sigma = 0.5 / frequency;
	const double inverseSigma2 = 1.0 / (sigma * sigma);
	ComplexField field{};
	// This window cuts off impulses that still weigh up to exp(-8).
	for (int oy = -2; oy <= 2; ++oy) {
		for (int ox = -2; ox <= 2; ++ox) {
			const int64_t ix = cellX + ox, iy = cellY + oy;
			const uint64_t h = worldNoise::cellHash(ix, iy, seed);
			const double px = (double(ix) + worldNoise::unit(worldNoise::mix(h))) / frequency;
			const double py = (double(iy) + worldNoise::unit(worldNoise::mix(h ^ 0x6a09e667f3bcc909ULL))) / frequency;
			const double dx = p.x - px, dy = p.y - py;
			const double gaussian = std::exp(-0.5 * (dx * dx + dy * dy) * inverseSigma2);
			if (gaussian < 1e-8) continue;
			const double angle = tau * frequency * (dx * direction.x + dy * direction.y);
			const double cosine = std::cos(angle), sine = std::sin(angle);
			const double gx = -dx * inverseSigma2, gy = -dy * inverseSigma2;
			const double ax = tau * frequency * direction.x, ay = tau * frequency * direction.y;
			field.real += gaussian * cosine;
			field.imag += gaussian * sine;
			field.realDx += gaussian * (gx * cosine - ax * sine);
			field.realDy += gaussian * (gy * cosine - ay * sine);
			field.imagDx += gaussian * (gx * sine + ax * cosine);
			field.imagDy += gaussian * (gy * sine + ay * cosine);
		}
	}
	return field;
}

inline Vec2d directionFor(Vec2d slope) {
	const double slopeLength = std::hypot(slope.x, slope.y);
	return slopeLength > 1e-12 ? Vec2d{-slope.y / slopeLength, slope.x / slopeLength} : Vec2d{1.0, 0.0};
}

inline Pattern shape(const ComplexField& field, double rounding, bool radialAttenuation) {
	const double epsilon = 1e-3;
	const double dhReal = (profile(field.real + epsilon, field.imag, rounding, radialAttenuation)
							  - profile(field.real - epsilon, field.imag, rounding, radialAttenuation))
						  / (2.0 * epsilon);
	const double dhImag = (profile(field.real, field.imag + epsilon, rounding, radialAttenuation)
							  - profile(field.real, field.imag - epsilon, rounding, radialAttenuation))
						  / (2.0 * epsilon);
	const double phase = std::atan2(field.imag, field.real);
	return {profile(field.real, field.imag, rounding, radialAttenuation), dhReal * field.realDx + dhImag * field.imagDx,
		dhReal * field.realDy + dhImag * field.imagDy, -std::cos(phase), phase};
}

// Crest detail fades in where the ravine phase approaches a ridge. The paper ends the
// fade at 3pi/4 and the authors' demo at pi.
inline double crestMask(double phase) { return smoothstep(0.25 * pi, 0.35 * pi, std::abs(phase)); }

// Takes coordinates already multiplied by the crest frequency.
inline double crestNoise(Vec2d p, uint64_t seed, int octaves) {
	return worldNoise::fractal(p.x, p.y, worldNoise::mix(seed ^ crestSeedSalt), octaves, 2.0, 0.5);
}

inline Pattern pattern(Vec2d p, Vec2d slope, double frequency, double rounding, bool radialAttenuation, uint64_t seed) {
	return shape(gaborField(p, directionFor(slope), frequency, seed), rounding, radialAttenuation);
}
} // namespace ravines

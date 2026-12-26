// The procedural ravines of Grenier et al., Computer Graphics Forum 43(1), 2024,
// doi:10.1111/cgf.14992, as in the authors' WebGL demo, for an unbounded world.
// See differences.md for the differences from the demo and the paper.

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

// Kernels weigh less than 2e-8 beyond this distance, in cells.
constexpr int kernelReach = 3;
constexpr float maxKernelDensity = 16.0f;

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

// Size and number of the Gabor kernels. Both ravine levels share them.
struct Kernels {
	double cellFrequency; // cells per scaled world unit. A kernel's sigma is half a cell.
	double density;		  // average number of kernels per cell
};

// The authors spread a fixed number of kernels evenly at random over their map. On an
// unbounded world that is a Poisson process: each cell has its own random number of kernels.
inline int kernelCount(double random, double density) {
	double probability = std::exp(-density), total = probability;
	int count = 0;
	while (random >= total && count < 64) {
		probability *= density / ++count;
		total += probability;
	}
	return count;
}

// Position in cells of one kernel of a cell with the given hash.
inline Vec2d kernelPosition(int64_t cellX, int64_t cellY, uint64_t cellHash, int index) {
	const uint64_t h = worldNoise::mix(cellHash + uint64_t(index) + 1);
	return {double(cellX) + worldNoise::unit(worldNoise::mix(h)),
		double(cellY) + worldNoise::unit(worldNoise::mix(h ^ 0x6a09e667f3bcc909ULL))};
}

inline ComplexField gaborField(Vec2d p, Vec2d direction, double frequency, const Kernels& kernels, uint64_t seed) {
	// Kernels belong to world cells and reach only a few of them, so the same
	// position gives the same result in any chunk order.
	const double cells = kernels.cellFrequency;
	const Vec2d local = p * cells;
	const int64_t cellX = int64_t(std::floor(local.x)), cellY = int64_t(std::floor(local.y));
	const double inverseSigma2 = 4.0 * cells * cells;
	const double ax = tau * frequency * direction.x, ay = tau * frequency * direction.y;
	ComplexField field{};
	for (int oy = -kernelReach; oy <= kernelReach; ++oy) {
		for (int ox = -kernelReach; ox <= kernelReach; ++ox) {
			const int64_t ix = cellX + ox, iy = cellY + oy;
			const uint64_t h = worldNoise::cellHash(ix, iy, seed);
			const int count = kernelCount(worldNoise::unit(worldNoise::mix(h)), kernels.density);
			for (int i = 0; i < count; ++i) {
				const Vec2d offset = local - kernelPosition(ix, iy, h, i);
				if (offset.x * offset.x + offset.y * offset.y >= kernelReach * kernelReach) continue;
				const double dx = offset.x / cells, dy = offset.y / cells;
				const double gaussian = std::exp(-0.5 * (dx * dx + dy * dy) * inverseSigma2);
				const double angle = dx * ax + dy * ay;
				const double cosine = std::cos(angle), sine = std::sin(angle);
				const double gx = -dx * inverseSigma2, gy = -dy * inverseSigma2;
				field.real += gaussian * cosine;
				field.imag += gaussian * sine;
				field.realDx += gaussian * (gx * cosine - ax * sine);
				field.realDy += gaussian * (gy * cosine - ay * sine);
				field.imagDx += gaussian * (gx * sine + ax * cosine);
				field.imagDy += gaussian * (gy * sine + ay * cosine);
			}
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

// Crest detail fades in toward the ridges, up to pi as in the authors' demo. The paper
// ends the fade at 3pi/4.
inline double crestMask(double phase) { return smoothstep(0.25 * pi, pi, std::abs(phase)); }

// Simplex noise as in the authors' demo: corner gradients are random points of a square.
inline double simplexNoise(Vec2d p, uint64_t seed) {
	constexpr double skew = 0.366025404, unskew = 0.211324865; // (sqrt(3) - 1) / 2, (3 - sqrt(3)) / 6
	const double s = (p.x + p.y) * skew;
	const double ix = std::floor(p.x + s), iy = std::floor(p.y + s);
	const Vec2d first{p.x - ix + (ix + iy) * unskew, p.y - iy + (ix + iy) * unskew};
	auto corner = [&](int dx, int dy) {
		const Vec2d d{first.x - dx + (dx + dy) * unskew, first.y - dy + (dx + dy) * unskew};
		const double weight = 0.5 - (d.x * d.x + d.y * d.y);
		if (weight <= 0) return 0.0;
		const uint64_t h = worldNoise::cellHash(int64_t(ix) + dx, int64_t(iy) + dy, seed);
		const double gx = 2.0 * worldNoise::unit(worldNoise::mix(h)) - 1.0;
		const double gy = 2.0 * worldNoise::unit(worldNoise::mix(h ^ 0x6a09e667f3bcc909ULL)) - 1.0;
		return weight * weight * weight * weight * (d.x * gx + d.y * gy);
	};
	const int right = first.x >= first.y;
	return 70.0 * (corner(0, 0) + corner(right, 1 - right) + corner(1, 1));
}

// Takes coordinates already multiplied by the crest frequency.
inline double crestNoise(Vec2d p, uint64_t seed, int octaves) {
	double total = 0.0, weight = 1.0;
	for (int i = 0; i < octaves; ++i) {
		total += weight * simplexNoise(p, worldNoise::mix(seed ^ crestSeedSalt));
		p = p * 2.0;
		weight *= 0.5;
	}
	return total;
}

inline Pattern pattern(Vec2d p, Vec2d slope, double frequency, const Kernels& kernels, double rounding,
	bool radialAttenuation, uint64_t seed) {
	return shape(gaborField(p, directionFor(slope), frequency, kernels, seed), rounding, radialAttenuation);
}
} // namespace ravines

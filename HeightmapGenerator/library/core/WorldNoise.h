// Shared world-coordinate noise helpers. The cell hash was extracted from
// ErosionFilterGenerator.cpp, adapted from Rune Skovbo Johansen's Advanced
// Terrain Erosion Filter. This file is subject to the Mozilla Public License,
// version 2.0. See https://mozilla.org/MPL/2.0/.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace worldNoise {

inline uint64_t mix(uint64_t value) {
	value += 0x9e3779b97f4a7c15ULL;
	value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
	value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
	return value ^ (value >> 31);
}

inline uint64_t cellHash(int64_t x, int64_t y, uint64_t seed) {
	return mix(seed ^ mix(uint64_t(x)) ^ (mix(uint64_t(y)) << 1));
}

inline double unit(uint64_t bits) { return double(bits >> 11) * (1.0 / 9007199254740992.0); }
inline double smooth(double t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }
inline double lerp(double a, double b, double t) { return a + (b - a) * t; }

inline double gradientDot(int64_t x, int64_t y, uint64_t seed, double dx, double dy) {
	constexpr double diagonal = 0.7071067811865475244;
	static constexpr std::array<std::array<double, 2>, 8> gradients{{
		{{1, 0}}, {{0, 1}}, {{-1, 0}}, {{0, -1}},
		{{diagonal, diagonal}}, {{-diagonal, diagonal}},
		{{-diagonal, -diagonal}}, {{diagonal, -diagonal}}
	}};
	const auto& g = gradients[cellHash(x, y, seed) & 7];
	return g[0] * dx + g[1] * dy;
}

inline double noise(double x, double y, uint64_t seed) {
	const int64_t ix = int64_t(std::floor(x));
	const int64_t iy = int64_t(std::floor(y));
	const double fx = x - double(ix);
	const double fy = y - double(iy);
	const double u = smooth(fx);
	const double v = smooth(fy);
	const double bottom = lerp(gradientDot(ix, iy, seed, fx, fy),
		gradientDot(ix + 1, iy, seed, fx - 1, fy), u);
	const double top = lerp(gradientDot(ix, iy + 1, seed, fx, fy - 1),
		gradientDot(ix + 1, iy + 1, seed, fx - 1, fy - 1), u);
	return std::clamp(lerp(bottom, top, v) * 1.6, -1.0, 1.0);
}

inline double fractal(double x, double y, uint64_t seed, int octaves,
	double lacunarity, double persistence) {
	double total = 0.0, weight = 1.0, weightSum = 0.0;
	for (int i = 0; i < octaves; ++i) {
		total += weight * noise(x, y, mix(seed + uint64_t(i)));
		weightSum += weight;
		x *= lacunarity;
		y *= lacunarity;
		weight *= persistence;
	}
	return weightSum > 0.0 ? total / weightSum : 0.0;
}

} // namespace worldNoise

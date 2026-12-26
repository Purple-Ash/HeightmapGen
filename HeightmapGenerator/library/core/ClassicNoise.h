#pragma once
#include "WorldNoise.h"

// Classic cubic Perlin noise with seed-local tables.
class ClassicNoise {
public:
	struct Point {
		double x, y, z;
	};
	explicit ClassicNoise(uint64_t seed);
	double noise(Point point) const;
	// Musgrave's VecNoise: three fields sampled at decorrelated offsets.
	Point vectorNoise(Point point) const;
	// Musgrave's DistNoise: noise at a point moved by vectorNoise.
	double distortedNoise(Point point, double distortion) const;

private:
	std::array<uint8_t, 256> permutation{};
	std::array<Point, 256> gradients{};
};

inline ClassicNoise::ClassicNoise(uint64_t seed) {
	// Build immutable, seed-local tables. Avoid the platform C RNG and any
	// dependence on creation order. Components use the classic 1/256 grid.
	uint64_t counter = seed;
	auto next = [&] { return worldNoise::mix(counter++); };
	auto component = [&] { return double(int(next() & 511) - 256); };
	for (int i = 0; i < 256; ++i) {
		permutation[i] = uint8_t(i);
		Point g;
		double length;
		do {
			g = {component(), component(), component()};
			length = std::sqrt(g.x * g.x + g.y * g.y + g.z * g.z);
		} while (length == 0);
		gradients[i] = {g.x / length, g.y / length, g.z / length};
	}
	for (int i = 255; i > 0; --i)
		std::swap(permutation[i], permutation[next() & 255]);
}

inline double ClassicNoise::noise(Point p) const {
	// With the classic 256-cell period only the low eight bits matter.
	// Very large external displacements can exceed the range of int64_t.
	auto cell = [](double base) { return std::abs(base) < 0x1p63 ? int(uint8_t(int64_t(base))) : 0; };
	const double x = std::floor(p.x), y = std::floor(p.y), z = std::floor(p.z);
	const int ix = cell(x), iy = cell(y), iz = cell(z);
	const double u = p.x - x, v = p.y - y, w = p.z - z;
	using terrainMath::cubicFade, terrainMath::lerp;
	const double tx = cubicFade(u), ty = cubicFade(v), tz = cubicFade(w);
	auto column = [&](int dx, int dy) {
		const int xy = permutation[(permutation[(ix + dx) & 255] + iy + dy) & 255];
		const Point& a = gradients[(xy + iz) & 255];
		const Point& b = gradients[(xy + iz + 1) & 255];
		const double horizontal = u - dx, vertical = v - dy;
		return lerp(
			a.x * horizontal + a.y * vertical + a.z * w, b.x * horizontal + b.y * vertical + b.z * (w - 1.0), tz);
	};
	return lerp(lerp(column(0, 0), column(1, 0), tx), lerp(column(0, 1), column(1, 1), tx), ty);
}

inline ClassicNoise::Point ClassicNoise::vectorNoise(Point p) const {
	auto component = [&](double offset) { return noise({p.x + 0.5 + offset, p.y + 0.5 + offset, p.z + 0.5 + offset}); };
	return {component(0.0), component(3.33), component(7.77)};
}

inline double ClassicNoise::distortedNoise(Point p, double distortion) const {
	const Point offset = vectorNoise(p);
	return noise({p.x + distortion * offset.x, p.y + distortion * offset.y, p.z + distortion * offset.z});
}

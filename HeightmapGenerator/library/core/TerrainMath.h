#pragma once
#include <algorithm>
#include <numbers>

// Math shared by the noise, erosion and ravine kernels.
namespace terrainMath {

constexpr double pi = std::numbers::pi;
constexpr double tau = 2.0 * pi;

struct Vec2d {
	double x = 0.0;
	double y = 0.0;
	Vec2d operator+(Vec2d b) const { return {x + b.x, y + b.y}; }
	Vec2d operator-(Vec2d b) const { return {x - b.x, y - b.y}; }
	Vec2d operator*(double s) const { return {x * s, y * s}; }
	Vec2d& operator+=(Vec2d b) {
		x += b.x;
		y += b.y;
		return *this;
	}
};

inline double clamp01(double x) { return std::clamp(x, 0.0, 1.0); }
inline double lerp(double a, double b, double t) { return a + (b - a) * t; }

// Cubic 3t^2 - 2t^3 curve for t in [0, 1].
inline double cubicFade(double t) { return t * t * (3.0 - 2.0 * t); }
inline double smoothstep(double low, double high, double x) { return cubicFade(clamp01((x - low) / (high - low))); }

} // namespace terrainMath

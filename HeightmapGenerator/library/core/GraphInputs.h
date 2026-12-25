#pragma once
#include "Generators.h"
#include <algorithm>
#include <cstdint>
#include <memory>
#include <stdexcept>

// Neighbor lookups stop at the edge of the 32-bit world.
inline int32_t clampedCoordinate(int64_t value) {
	return int32_t(std::clamp<int64_t>(value, INT32_MIN, INT32_MAX));
}

inline Vec2Int offsetPoint(Vec2Int pos, int64_t dx, int64_t dy) {
	return {clampedCoordinate(pos.x + dx), clampedCoordinate(pos.y + dy)};
}

// Heights one sample away on each axis, for central differences.
struct Neighbors {
	float right, left, up, down;
};
inline Neighbors sampleNeighbors(GeneratorImpl& source, Vec2Int pos) {
	return {source.getPoint(offsetPoint(pos, 1, 0), true), source.getPoint(offsetPoint(pos, -1, 0), true),
		source.getPoint(offsetPoint(pos, 0, 1), true), source.getPoint(offsetPoint(pos, 0, -1), true)};
}

// Slopes of amplitude-normalized heights per scaled world unit. The erosion
// filter subtracts in single precision, the ravines in double. Terrain depends
// on each rounding, so keep both.
struct Slope {
	double x, y;
};
inline Slope erosionSlope(const Neighbors& n, double amplitude, double scale) {
	const double inverse = 1.0 / (2.0 * amplitude * scale);
	return {(n.right - n.left) * inverse, (n.up - n.down) * inverse};
}
inline Slope ravineSlope(const Neighbors& n, double amplitude, double scale) {
	return {(double(n.right) - n.left) / (2.0 * amplitude) / scale,
		(double(n.up) - n.down) / (2.0 * amplitude) / scale};
}

// Constructors validate their settings and inputs. Invalid ones become a null handle.
template <class Impl, class Settings>
Generator createGenerator(Context ctx, const CommonSettings& common, const Settings& settings) {
	if (!ctx) return nullptr;
	try {
		return ctx->registerGenerator(std::make_shared<Impl>(ctx, common, settings));
	} catch (const std::exception&) {
		return nullptr;
	}
}

// Optional inputs may be null. Every connected input must belong to this context.
inline std::shared_ptr<GeneratorImpl> resolveInput(ContextImpl* ctx, Generator handle, bool required) {
	auto result = handle ? ctx->getGenerator(handle) : nullptr;
	if ((required && !result) || (handle && (!result || result->getContext() != ctx)))
		throw std::invalid_argument("Invalid graph input");
	return result;
}

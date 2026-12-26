#pragma once
#include "Generators.h"
#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>

// Neighbor lookups stop at the edge of the 32-bit world.
inline int32_t clampedCoordinate(int64_t value) { return int32_t(std::clamp<int64_t>(value, INT32_MIN, INT32_MAX)); }

inline Vec2Int offsetPoint(Vec2Int pos, int64_t dx, int64_t dy) {
	return {clampedCoordinate(pos.x + dx), clampedCoordinate(pos.y + dy)};
}

// First sample of a chunk, or nothing when the chunk leaves the 32-bit world.
inline std::optional<Vec2Int> chunkOrigin(Vec2Int chunk, int32_t resolution) {
	const int64_t stride = std::max(resolution - 1, 1);
	const int64_t x = chunk.x * stride, y = chunk.y * stride;
	if (std::min(x, y) < INT32_MIN || std::max(x, y) + resolution - 1 > INT32_MAX) return std::nullopt;
	return Vec2Int{int32_t(x), int32_t(y)};
}

// Optional inputs may be null. Every connected input must belong to this context.
inline std::shared_ptr<GeneratorImpl> resolveInput(ContextImpl* ctx, Generator handle, bool required) {
	auto result = handle ? ctx->getGenerator(handle) : nullptr;
	if ((required && !result) || (handle && (!result || result->getContext() != ctx)))
		throw std::invalid_argument("Invalid graph input");
	return result;
}

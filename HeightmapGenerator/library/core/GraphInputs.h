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

// Optional inputs may be null. Every connected input must belong to this context.
inline std::shared_ptr<GeneratorImpl> resolveInput(ContextImpl* ctx, Generator handle, bool required) {
	auto result = handle ? ctx->getGenerator(handle) : nullptr;
	if ((required && !result) || (handle && (!result || result->getContext() != ctx)))
		throw std::invalid_argument("Invalid graph input");
	return result;
}

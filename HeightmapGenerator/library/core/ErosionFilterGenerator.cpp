// Advanced Terrain Erosion Filter by Rune Skovbo Johansen, adapted for
// HeightmapGen's CPU height sources. The erosion and Phacelle noise algorithms
// are derived from https://www.shadertoy.com/view/wXcfWn and
// https://github.com/lpmitchell/AdvancedTerrainErosion.
// Copyright (c) 2025 Rune Skovbo Johansen; C# reference (c) 2026 Luke Mitchell.
// This file is subject to the Mozilla Public License, v. 2.0.
// See https://mozilla.org/MPL/2.0/.
// See differences.md for the differences from the original.

#include "HeightSlopes.h"
#include "ErosionKernel.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

using namespace erosion;

void outputSample(int64_t x, int64_t y, double height, Vec2d slope, const CommonSettings& common,
	const ErosionFilterSettings& cfg, float* output, double* extra = nullptr) {
	const Vec2d p{double(x) * common.scale, double(y) * common.scale};
	const double fade =
		std::clamp(2.0 * (height - cfg.valleyAltitude) / (cfg.peakAltitude - cfg.valleyAltitude) - 1.0, -1.0, 1.0);
	const FilterSample result = erosionFilter(p, slope, fade, cfg, common.seed);
	if (cfg.outputMode == 1) {
		output[0] = float(result.ridgeMap);
		return;
	}
	const double offset = lerp(cfg.heightOffset, -fade, cfg.heightOffsetFade) * result.magnitude;
	if (extra)
		extra[int32_t(FilterSocket::Delta) - firstExtraSocket] = (result.heightDelta + offset) * common.amplitude;
	output[0] = float((height + result.heightDelta + offset) * common.amplitude);
	if (common.requestedLayers & HG_LAYER_RIDGE_MAP) output[1] = float(result.ridgeMap);
}

bool valid(const ErosionFilterSettings& c) {
	const float values[] = {c.erosionScale, c.strength, c.gullyWeight, c.detail, c.ridgeRounding, c.creaseRounding,
		c.inputRounding, c.octaveRounding, c.inputOnset, c.gullyOnset, c.ridgeInputOnset, c.ridgeGullyOnset,
		c.assumedSlope, c.assumedSlopeMix, c.cellScale, c.normalization, c.gain, c.lacunarity, c.valleyAltitude,
		c.peakAltitude, c.heightOffset, c.heightOffsetFade};
	for (float value : values)
		if (!std::isfinite(value)) return false;
	return c.erosionScale > 0 && c.cellScale > 0 && c.octaves >= 0 && c.octaves <= 16 && c.strength >= 0
		   && c.gullyWeight >= 0 && c.detail > 0 && c.ridgeRounding >= 0 && c.creaseRounding >= 0
		   && c.inputRounding >= 0 && c.octaveRounding >= 0 && c.inputOnset >= 0 && c.gullyOnset >= 0
		   && c.ridgeInputOnset >= 0 && c.ridgeGullyOnset >= 0 && c.assumedSlope >= 0 && c.assumedSlopeMix >= 0
		   && c.assumedSlopeMix <= 1 && c.normalization >= 0 && c.normalization <= 1 && c.gain >= 0 && c.lacunarity >= 1
		   && c.peakAltitude > c.valleyAltitude && c.heightOffsetFade >= 0 && c.heightOffsetFade <= 1
		   && (c.outputMode == 0 || c.outputMode == 1);
}

} // namespace

ErosionFilterGeneratorImpl::ErosionFilterGeneratorImpl(
	ContextImpl* ctx, const CommonSettings& common, const ErosionFilterSettings& erosion)
	: GeneratorImpl(ctx, common), erosionSettings(erosion),
	  baseGenerator(ctx->getGenerator(erosion.baseGeneratorImpl)) {
	if (!baseGenerator || baseGenerator->getContext() != ctx || !std::isfinite(common.scale) || common.scale <= 0
		|| !std::isfinite(common.amplitude) || common.resolution < 1 || !std::isfinite(baseGenerator->heightAmplitude())
		|| baseGenerator->heightAmplitude() <= 0 || !valid(erosion))
		throw std::invalid_argument("Invalid erosion filter source or settings");
}

uint32_t ErosionFilterGeneratorImpl::outputLayerMask() const {
	return erosionSettings.outputMode == 0 ? settings.requestedLayers & HG_LAYER_RIDGE_MAP : 0;
}

float ErosionFilterGeneratorImpl::getHeight(Vec2Int pos) {
	float output[2]{};
	samplePointData(pos, output);
	return output[0];
}

void ErosionFilterGeneratorImpl::samplePointData(Vec2Int pos, float* output) { sampleSockets(pos, output, nullptr); }

int32_t ErosionFilterGeneratorImpl::socketCount() const { return int32_t(FilterSocket::Delta) + 1; }

void ErosionFilterGeneratorImpl::sampleSockets(Vec2Int pos, float* output, double* extra) {
	const double baseAmplitude = baseGenerator->heightAmplitude();
	const double height = baseGenerator->getPoint(pos, true) / baseAmplitude;
	const Vec2d slope = erosionSlope(sampleNeighbors(*baseGenerator, pos), baseAmplitude, settings.scale);
	outputSample(pos.x, pos.y, height, slope, settings, erosionSettings, output, extra);
}

void ErosionFilterGeneratorImpl::generateChunkData(Vec2Int chunkPos, float* buffer) {
	const int32_t resolution = settings.resolution;
	const int32_t outputStride = getOutputStride();
	const auto origin = chunkOrigin(chunkPos, resolution);
	if (!origin) {
		std::fill_n(buffer, size_t(resolution) * resolution * outputStride, std::numeric_limits<float>::quiet_NaN());
		return;
	}
	const PaddedHeights heights(*baseGenerator, *origin, resolution);
	const double baseAmplitude = baseGenerator->heightAmplitude();
	for (int32_t x = 0; x < resolution; ++x) {
		for (int32_t y = 0; y < resolution; ++y) {
			const Vec2d slope = erosionSlope(heights.neighbors(x, y), baseAmplitude, settings.scale);
			outputSample(origin->x + x, origin->y + y, heights.at(x, y) / baseAmplitude, slope, settings,
				erosionSettings, buffer + (size_t(x) * resolution + y) * outputStride);
		}
	}
}

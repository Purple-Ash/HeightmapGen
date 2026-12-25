// Advanced Terrain Erosion Filter by Rune Skovbo Johansen, adapted for
// HeightmapGen's CPU height sources. The erosion and Phacelle noise algorithms
// are derived from https://www.shadertoy.com/view/wXcfWn and
// https://github.com/lpmitchell/AdvancedTerrainErosion.
// Copyright (c) 2025 Rune Skovbo Johansen; C# reference (c) 2026 Luke Mitchell.
// This file is subject to the Mozilla Public License, v. 2.0.
// See https://mozilla.org/MPL/2.0/.

#include "Generators.h"
#include "ErosionKernel.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

using namespace erosion;

void outputSample(int64_t x, int64_t y, double height, double slopeX, double slopeY,
	const CommonSettings& common, const ErosionFilterSettings& cfg, float* output, double* extra = nullptr) {
	const Vec2d p{double(x) * common.scale, double(y) * common.scale};
	const double fade = std::clamp(
		2.0 * (height - cfg.valleyAltitude) / (cfg.peakAltitude - cfg.valleyAltitude) - 1.0,
		-1.0, 1.0);
	const FilterSample result = erosionFilter(p, {slopeX, slopeY}, fade, cfg, common.seed);
	if (cfg.outputMode == 1) {
		output[0] = float(result.ridgeMap);
		return;
	}
	const double offset = lerp(cfg.heightOffset, -fade, cfg.heightOffsetFade) * result.magnitude;
	if (extra) extra[0] = (result.heightDelta + offset) * common.amplitude;
	output[0] = float((height + result.heightDelta + offset) * common.amplitude);
	if (common.requestedLayers & HG_LAYER_RIDGE_MAP) output[1] = float(result.ridgeMap);
}

bool valid(const ErosionFilterSettings& c) {
	const float values[] = {c.erosionScale, c.strength, c.gullyWeight, c.detail,
		c.ridgeRounding, c.creaseRounding, c.inputRounding, c.octaveRounding,
		c.inputOnset, c.gullyOnset, c.ridgeInputOnset, c.ridgeGullyOnset,
		c.assumedSlope, c.assumedSlopeMix, c.cellScale, c.normalization,
		c.gain, c.lacunarity, c.valleyAltitude, c.peakAltitude,
		c.heightOffset, c.heightOffsetFade};
	for (float value : values) if (!std::isfinite(value)) return false;
	return c.erosionScale > 0 && c.cellScale > 0 && c.octaves >= 0 && c.octaves <= 16
		&& c.strength >= 0 && c.gullyWeight >= 0 && c.detail > 0
		&& c.ridgeRounding >= 0 && c.creaseRounding >= 0 && c.inputRounding >= 0
		&& c.octaveRounding >= 0 && c.inputOnset >= 0 && c.gullyOnset >= 0
		&& c.ridgeInputOnset >= 0 && c.ridgeGullyOnset >= 0 && c.assumedSlope >= 0
		&& c.assumedSlopeMix >= 0 && c.assumedSlopeMix <= 1
		&& c.normalization >= 0 && c.normalization <= 1
		&& c.gain >= 0 && c.lacunarity >= 1 && c.peakAltitude > c.valleyAltitude
		&& c.heightOffsetFade >= 0 && c.heightOffsetFade <= 1
		&& (c.outputMode == 0 || c.outputMode == 1);
}

int32_t clampedCoordinate(int64_t value) {
	return int32_t(std::clamp<int64_t>(value, INT32_MIN, INT32_MAX));
}

} // namespace

ErosionFilterGeneratorImpl::ErosionFilterGeneratorImpl(ContextImpl* ctx,
	const CommonSettings& common, const ErosionFilterSettings& erosion)
	: GeneratorImpl(ctx, common), erosionSettings(erosion),
	  baseGenerator(ctx->getGenerator(erosion.baseGeneratorImpl)) {
	if (!baseGenerator || baseGenerator->getContext() != ctx
		|| !std::isfinite(common.scale) || common.scale <= 0
		|| !std::isfinite(common.amplitude) || common.resolution < 1
		|| !std::isfinite(baseGenerator->getSettings().amplitude)
		|| baseGenerator->getSettings().amplitude <= 0 || !valid(erosion))
		throw std::invalid_argument("Invalid erosion filter source or settings");
}

uint32_t ErosionFilterGeneratorImpl::getOutputLayerMask() const {
	return erosionSettings.outputMode == 0 ? settings.requestedLayers & HG_LAYER_RIDGE_MAP : 0;
}

float ErosionFilterGeneratorImpl::getHeight(Vec2Int pos) {
	float output[2]{};
	samplePointData(pos, output);
	return output[0];
}

void ErosionFilterGeneratorImpl::samplePointData(Vec2Int pos, float* output) {
	evaluate(pos, output, nullptr);
}

void ErosionFilterGeneratorImpl::evaluate(Vec2Int pos, float* output, double* extra) {
	const double baseAmplitude = baseGenerator->getSettings().amplitude;
	const double inverseSlopeScale = 1.0 / (2.0 * baseAmplitude * settings.scale);
	const double height = baseGenerator->getPoint(pos, true) / baseAmplitude;
	const double slopeX = (baseGenerator->getPoint({clampedCoordinate(int64_t(pos.x) + 1), pos.y}, true)
		- baseGenerator->getPoint({clampedCoordinate(int64_t(pos.x) - 1), pos.y}, true))
		* inverseSlopeScale;
	const double slopeY = (baseGenerator->getPoint({pos.x, clampedCoordinate(int64_t(pos.y) + 1)}, true)
		- baseGenerator->getPoint({pos.x, clampedCoordinate(int64_t(pos.y) - 1)}, true))
		* inverseSlopeScale;
	outputSample(pos.x, pos.y, height, slopeX, slopeY, settings, erosionSettings, output, extra);
}

void ErosionFilterGeneratorImpl::generateChunkData(Vec2Int chunkPos, float* buffer) {
	const int32_t resolution = settings.resolution;
	const int32_t outputStride = getOutputStride();
	const int64_t stride = std::max<int64_t>(resolution - 1, 1);
	const int64_t originX = int64_t(chunkPos.x) * stride;
	const int64_t originY = int64_t(chunkPos.y) * stride;
	const int64_t lastX = originX + resolution - 1;
	const int64_t lastY = originY + resolution - 1;
	if (originX < INT32_MIN || originY < INT32_MIN || lastX > INT32_MAX || lastY > INT32_MAX) {
		std::fill_n(buffer, size_t(resolution) * resolution * outputStride,
			std::numeric_limits<float>::quiet_NaN());
		return;
	}

	const size_t padded = size_t(resolution) + 2;
	std::vector<float> heights(padded * padded);
	for (size_t x = 0; x < padded; ++x) {
		for (size_t y = 0; y < padded; ++y) {
			const Vec2Int point{clampedCoordinate(originX + int64_t(x) - 1),
				clampedCoordinate(originY + int64_t(y) - 1)};
			heights[x * padded + y] = baseGenerator->getPoint(point, true);
		}
	}

	const double baseAmplitude = baseGenerator->getSettings().amplitude;
	const double inverseSlopeScale = 1.0 / (2.0 * baseAmplitude * settings.scale);
	for (int32_t x = 0; x < resolution; ++x) {
		for (int32_t y = 0; y < resolution; ++y) {
			const size_t center = (size_t(x) + 1) * padded + size_t(y) + 1;
			const double height = heights[center] / baseAmplitude;
			const double slopeX = (heights[center + padded] - heights[center - padded]) * inverseSlopeScale;
			const double slopeY = (heights[center + 1] - heights[center - 1]) * inverseSlopeScale;
			outputSample(originX + x, originY + y, height, slopeX, slopeY,
				settings, erosionSettings,
				buffer + (size_t(x) * resolution + y) * outputStride);
		}
	}
}

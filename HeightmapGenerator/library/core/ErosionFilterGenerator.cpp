// Advanced Terrain Erosion Filter by Rune Skovbo Johansen, adapted for
// HeightmapGen's CPU height sources. The erosion and Phacelle noise algorithms
// are derived from https://www.shadertoy.com/view/wXcfWn and
// https://github.com/lpmitchell/AdvancedTerrainErosion.
// Copyright (c) 2025 Rune Skovbo Johansen; C# reference (c) 2026 Luke Mitchell.
// This file is subject to the Mozilla Public License, v. 2.0.
// See https://mozilla.org/MPL/2.0/.

#include "Generators.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

constexpr double pi = 3.1415926535897932384626433832795;
constexpr double tau = 2.0 * pi;
constexpr double epsilon = 1e-10;

struct Vec2d {
	double x = 0.0;
	double y = 0.0;
	Vec2d operator+(Vec2d b) const { return {x + b.x, y + b.y}; }
	Vec2d operator-(Vec2d b) const { return {x - b.x, y - b.y}; }
	Vec2d operator*(double s) const { return {x * s, y * s}; }
	Vec2d& operator+=(Vec2d b) { x += b.x; y += b.y; return *this; }
};

struct PhacelleSample {
	double cosine;
	double sine;
	Vec2d side;
};

struct FilterSample {
	double heightDelta;
	double ridgeMap;
	double magnitude;
};

double clamp01(double x) { return std::clamp(x, 0.0, 1.0); }
double lerp(double a, double b, double t) { return a + (b - a) * t; }
double length(Vec2d v) { return std::sqrt(v.x * v.x + v.y * v.y); }
double dot(Vec2d a, Vec2d b) { return a.x * b.x + a.y * b.y; }

double easeOut(double t) {
	const double v = 1.0 - clamp01(t);
	return 1.0 - v * v;
}

double smoothStart(double t, double smoothing) {
	if (smoothing <= 0.0) return t;
	if (t >= smoothing) return t - 0.5 * smoothing;
	return 0.5 * t * t / smoothing;
}

double powInv(double t, double power) {
	return 1.0 - std::pow(1.0 - clamp01(t), power);
}

uint64_t mixBits(uint64_t x) {
	x += 0x9e3779b97f4a7c15ULL;
	x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
	x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
	return x ^ (x >> 31);
}

Vec2d cellOffset(int64_t x, int64_t y, uint64_t seed) {
	const uint64_t h = mixBits(seed ^ mixBits(uint64_t(x)) ^ (mixBits(uint64_t(y)) << 1));
	const uint64_t hx = mixBits(h);
	const uint64_t hy = mixBits(h ^ 0xd1b54a32d192ed03ULL);
	constexpr double unit = 1.0 / 9007199254740992.0;
	return {(double(hx >> 11) * unit - 0.5), (double(hy >> 11) * unit - 0.5)};
}

PhacelleSample phacelleNoise(Vec2d p, Vec2d direction, double cellScale,
	double normalization, uint64_t seed) {
	const Vec2d side{-direction.y * cellScale * tau, direction.x * cellScale * tau};
	const double cellX = std::floor(p.x);
	const double cellY = std::floor(p.y);
	const Vec2d fraction{p.x - cellX, p.y - cellY};
	Vec2d phase{};
	double weightSum = 0.0;

	// Each cell has a stable world-coordinate pivot. The compactly supported
	// 4x4 blend avoids grid seams while allowing local stripe direction changes.
	for (int i = -1; i <= 2; ++i) {
		for (int j = -1; j <= 2; ++j) {
			const Vec2d random = cellOffset(int64_t(cellX) + i, int64_t(cellY) + j, seed);
			const Vec2d fromCell = fraction - Vec2d{double(i) + random.x, double(j) + random.y};
			const double distanceSquared = dot(fromCell, fromCell);
			// exp(-2*d²) - 0.01111 is zero beyond this radius.
			if (distanceSquared >= 2.249954837665299) continue;
			const double weight = std::exp(-2.0 * distanceSquared) - 0.01111;
			const double angle = dot(fromCell, side) + tau * 0.25;
			phase.x += std::cos(angle) * weight;
			phase.y += std::sin(angle) * weight;
			weightSum += weight;
		}
	}

	if (weightSum <= epsilon) return {0.0, 0.0, side};
	phase = phase * (1.0 / weightSum);
	const double magnitude = std::max({length(phase), 1.0 - normalization, epsilon});
	return {phase.x / magnitude, phase.y / magnitude, side};
}

FilterSample erosionFilter(Vec2d p, Vec2d inputSlope, double fadeTarget,
	const ErosionFilterSettings& cfg, uint64_t seed) {
	double strength = double(cfg.strength) * cfg.erosionScale;
	double frequency = 1.0 / (double(cfg.erosionScale) * cfg.cellScale);
	double roundingMultiplier = 1.0;
	double magnitude = 0.0;
	double heightDelta = 0.0;
	fadeTarget = std::clamp(fadeTarget, -1.0, 1.0);

	const double slopeLength = std::max(length(inputSlope), epsilon);
	const double inputRounding = lerp(cfg.creaseRounding, cfg.ridgeRounding,
		clamp01(fadeTarget + 0.5)) * cfg.inputRounding;
	double mask = easeOut(smoothStart(slopeLength * cfg.inputOnset,
		inputRounding * cfg.inputOnset));
	double ridgeMask = easeOut(slopeLength * cfg.ridgeInputOnset);
	double ridgeTarget = fadeTarget;

	const Vec2d assumed = inputSlope * (double(cfg.assumedSlope) / slopeLength);
	Vec2d gullySlope = inputSlope * (1.0 - cfg.assumedSlopeMix)
		+ assumed * cfg.assumedSlopeMix;

	for (int octave = 0; octave < cfg.octaves; ++octave) {
		const double directionLength = length(gullySlope);
		const Vec2d direction = directionLength > epsilon
			? gullySlope * (1.0 / directionLength) : Vec2d{};
		PhacelleSample phacelle = phacelleNoise(p * frequency, direction,
			cfg.cellScale, cfg.normalization, seed);
		phacelle.side = phacelle.side * -frequency;

		const double sloping = std::abs(phacelle.sine);
		const double slopeSign = (phacelle.sine > 0.0) - (phacelle.sine < 0.0);
		gullySlope += phacelle.side * (slopeSign * strength * cfg.gullyWeight);

		const double fadedGully = lerp(fadeTarget, phacelle.cosine * cfg.gullyWeight, mask);
		heightDelta += fadedGully * strength;
		magnitude += strength;
		fadeTarget = fadedGully;

		const double octaveRounding = lerp(cfg.creaseRounding, cfg.ridgeRounding,
			clamp01(phacelle.cosine + 0.5)) * roundingMultiplier;
		const double newMask = easeOut(smoothStart(sloping * cfg.gullyOnset,
			octaveRounding * cfg.gullyOnset));
		mask = powInv(mask, cfg.detail) * newMask;

		ridgeTarget = lerp(ridgeTarget, phacelle.cosine, ridgeMask);
		ridgeMask *= easeOut(sloping * cfg.ridgeGullyOnset);

		strength *= cfg.gain;
		frequency *= cfg.lacunarity;
		roundingMultiplier *= cfg.octaveRounding;
	}

	return {heightDelta, ridgeTarget * (1.0 - ridgeMask), magnitude};
}

void outputSample(int64_t x, int64_t y, double height, double slopeX, double slopeY,
	const CommonSettings& common, const ErosionFilterSettings& cfg, float* output) {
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
	const double baseAmplitude = baseGenerator->getSettings().amplitude;
	const double inverseSlopeScale = 1.0 / (2.0 * baseAmplitude * settings.scale);
	const double height = baseGenerator->getPoint(pos, true) / baseAmplitude;
	const double slopeX = (baseGenerator->getPoint({clampedCoordinate(int64_t(pos.x) + 1), pos.y}, true)
		- baseGenerator->getPoint({clampedCoordinate(int64_t(pos.x) - 1), pos.y}, true))
		* inverseSlopeScale;
	const double slopeY = (baseGenerator->getPoint({pos.x, clampedCoordinate(int64_t(pos.y) + 1)}, true)
		- baseGenerator->getPoint({pos.x, clampedCoordinate(int64_t(pos.y) - 1)}, true))
		* inverseSlopeScale;
	outputSample(pos.x, pos.y, height, slopeX, slopeY, settings, erosionSettings, output);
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

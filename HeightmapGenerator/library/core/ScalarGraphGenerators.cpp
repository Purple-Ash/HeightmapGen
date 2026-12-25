#include "Generators.h"
#include "WorldNoise.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace {

using worldNoise::lerp;

bool validCommon(const CommonSettings& common) {
	return common.resolution >= 2 && std::isfinite(common.scale) && common.scale > 0
		&& common.scale <= 1000000.0f
		&& std::isfinite(common.amplitude);
}

int32_t clampedCoordinate(int64_t value) {
	return int32_t(std::clamp<int64_t>(value, INT32_MIN, INT32_MAX));
}

struct BilinearPosition {
	Vec2Int p00, p10, p01, p11;
	double fx, fy;
};

BilinearPosition bilinearPosition(double x, double y) {
	x = std::clamp(x, double(INT32_MIN), double(INT32_MAX));
	y = std::clamp(y, double(INT32_MIN), double(INT32_MAX));
	const int64_t ix = int64_t(std::floor(x));
	const int64_t iy = int64_t(std::floor(y));
	const int32_t x0 = clampedCoordinate(ix), x1 = clampedCoordinate(ix + 1);
	const int32_t y0 = clampedCoordinate(iy), y1 = clampedCoordinate(iy + 1);
	return {{x0, y0}, {x1, y0}, {x0, y1}, {x1, y1}, x - double(ix), y - double(iy)};
}

float bilinearHeight(const std::shared_ptr<GeneratorImpl>& source, double x, double y) {
	const BilinearPosition p = bilinearPosition(x, y);
	const double a = lerp(source->getPoint(p.p00, true), source->getPoint(p.p10, true), p.fx);
	const double b = lerp(source->getPoint(p.p01, true), source->getPoint(p.p11, true), p.fx);
	return float(lerp(a, b, p.fy));
}

void bilinearData(const std::shared_ptr<GeneratorImpl>& source, double x, double y,
	uint32_t outputMask, float* buffer) {
	const BilinearPosition p = bilinearPosition(x, y);
	std::array<float, 33> a{}, b{}, c{}, d{};
	source->getPointData(p.p00, a.data(), true);
	source->getPointData(p.p10, b.data(), true);
	source->getPointData(p.p01, c.data(), true);
	source->getPointData(p.p11, d.data(), true);
	const uint32_t sourceMask = source->outputLayerMask();
	buffer[0] = float(lerp(lerp(a[0], b[0], p.fx), lerp(c[0], d[0], p.fx), p.fy));
	int outputChannel = 1;
	for (int bit = 0; bit < 32; ++bit) {
		const uint32_t flag = 1u << bit;
		if (!(outputMask & flag)) continue;
		const int sourceChannel = 1 + std::popcount(sourceMask & (flag - 1u));
		buffer[outputChannel++] = float(lerp(
			lerp(a[sourceChannel], b[sourceChannel], p.fx),
			lerp(c[sourceChannel], d[sourceChannel], p.fx), p.fy));
	}
}

std::shared_ptr<GeneratorImpl> resolve(ContextImpl* ctx, Generator handle, bool required) {
	auto result = handle ? ctx->getGenerator(handle) : nullptr;
	if ((required && !result) || (handle && (!result || result->getContext() != ctx)))
		throw std::invalid_argument("Invalid graph input");
	return result;
}

} // namespace

ScalarNoiseGeneratorImpl::ScalarNoiseGeneratorImpl(ContextImpl* ctx,
	const CommonSettings& common, const ScalarNoiseSettings& noiseSettings)
	: GeneratorImpl(ctx, common), noiseSettings(noiseSettings) {
	if (!validCommon(common) || noiseSettings.octaves < 1 || noiseSettings.octaves > 16
		|| !std::isfinite(noiseSettings.lacunarity) || noiseSettings.lacunarity < 1
		|| noiseSettings.lacunarity > 16
		|| !std::isfinite(noiseSettings.persistence) || noiseSettings.persistence < 0
		|| noiseSettings.persistence > 1
		|| double(common.scale) * std::pow(double(noiseSettings.lacunarity),
			noiseSettings.octaves - 1) > 1000000.0)
		throw std::invalid_argument("Invalid scalar noise settings");
}

CoordinateAxisGeneratorImpl::CoordinateAxisGeneratorImpl(ContextImpl* ctx,
	const CommonSettings& common, const CoordinateAxisSettings& axis)
	: GeneratorImpl(ctx, common), axisSettings(axis) {
	if (!validCommon(common) || axis.axis < 0 || axis.axis > 1)
		throw std::invalid_argument("Invalid coordinate axis settings");
}

float CoordinateAxisGeneratorImpl::getHeight(Vec2Int pos) {
	return float((axisSettings.axis == 0 ? double(pos.x) : double(pos.y))
		* settings.scale * settings.amplitude);
}

float ScalarNoiseGeneratorImpl::getHeight(Vec2Int pos) {
	const double value = worldNoise::fractal(double(pos.x) * settings.scale,
		double(pos.y) * settings.scale, settings.seed, noiseSettings.octaves,
		noiseSettings.lacunarity, noiseSettings.persistence);
	return float((noiseSettings.signedOutput ? value : 0.5 * (value + 1.0)) * settings.amplitude);
}

DomainWarpGeneratorImpl::DomainWarpGeneratorImpl(ContextImpl* ctx,
	const CommonSettings& common, const DomainWarpSettings& warp)
	: GeneratorImpl(ctx, common), warpSettings(warp),
	  source(resolve(ctx, warp.source, true)), warpX(resolve(ctx, warp.warpX, false)),
	  warpY(resolve(ctx, warp.warpY, false)) {
	if (!validCommon(common) || !std::isfinite(warp.strengthX)
		|| !std::isfinite(warp.strengthY) || std::abs(warp.strengthX) > 1000000.0f
		|| std::abs(warp.strengthY) > 1000000.0f)
		throw std::invalid_argument("Invalid domain warp settings");
}

uint32_t DomainWarpGeneratorImpl::getOutputLayerMask() const {
	return settings.requestedLayers & source->outputLayerMask();
}

float DomainWarpGeneratorImpl::getHeight(Vec2Int pos) {
	const double dx = warpX ? double(warpX->getPoint(pos, true)) * warpSettings.strengthX : 0.0;
	const double dy = warpY ? double(warpY->getPoint(pos, true)) * warpSettings.strengthY : 0.0;
	return bilinearHeight(source, double(pos.x) + dx, double(pos.y) + dy);
}

void DomainWarpGeneratorImpl::samplePointData(Vec2Int pos, float* buffer) {
	const double dx = warpX ? double(warpX->getPoint(pos, true)) * warpSettings.strengthX : 0.0;
	const double dy = warpY ? double(warpY->getPoint(pos, true)) * warpSettings.strengthY : 0.0;
	const double x = double(pos.x) + dx, y = double(pos.y) + dy;
	if (getOutputStride() == 1) buffer[0] = bilinearHeight(source, x, y);
	else bilinearData(source, x, y, getOutputLayerMask(), buffer);
}

GradientGeneratorImpl::GradientGeneratorImpl(ContextImpl* ctx,
	const CommonSettings& common, const GradientSettings& gradient)
	: GeneratorImpl(ctx, common), gradientSettings(gradient),
	  source(resolve(ctx, gradient.source, true)) {
	if (!validCommon(common) || gradient.axis < 0 || gradient.axis > 1
		|| gradient.step < 1 || gradient.step > 1024)
		throw std::invalid_argument("Invalid gradient settings");
}

float GradientGeneratorImpl::getHeight(Vec2Int pos) {
	const int64_t step = gradientSettings.step;
	const Vec2Int positive = gradientSettings.axis == 0
		? Vec2Int{clampedCoordinate(int64_t(pos.x) + step), pos.y}
		: Vec2Int{pos.x, clampedCoordinate(int64_t(pos.y) + step)};
	const Vec2Int negative = gradientSettings.axis == 0
		? Vec2Int{clampedCoordinate(int64_t(pos.x) - step), pos.y}
		: Vec2Int{pos.x, clampedCoordinate(int64_t(pos.y) - step)};
	return float((double(source->getPoint(positive, true)) - source->getPoint(negative, true))
		* settings.amplitude / (2.0 * step));
}

CombineGeneratorImpl::CombineGeneratorImpl(ContextImpl* ctx,
	const CommonSettings& common, const CombineSettings& combine)
	: GeneratorImpl(ctx, common), combineSettings(combine),
	  first(resolve(ctx, combine.first, true)), second(resolve(ctx, combine.second, true)),
	  mask(resolve(ctx, combine.mask, false)) {
	if (!validCommon(common) || combine.operation < 0 || combine.operation > 2
		|| !std::isfinite(combine.factor))
		throw std::invalid_argument("Invalid combine settings");
}

float CombineGeneratorImpl::getHeight(Vec2Int pos) {
	const double a = first->getPoint(pos, true), b = second->getPoint(pos, true);
	double value = 0.0;
	switch (combineSettings.operation) {
	case 0: value = a + b; break;
	case 1: value = a * b; break;
	case 2: {
		const double t = std::clamp(mask ? double(mask->getPoint(pos, true))
			: double(combineSettings.factor), 0.0, 1.0);
		value = lerp(a, b, t);
		break;
	}
	}
	return float(value * settings.amplitude);
}

ConstantGeneratorImpl::ConstantGeneratorImpl(ContextImpl* ctx,
	const CommonSettings& common, const ConstantSettings& constant)
	: GeneratorImpl(ctx, common), constantSettings(constant) {
	if (!validCommon(common) || !std::isfinite(constant.value))
		throw std::invalid_argument("Invalid constant settings");
}

float ConstantGeneratorImpl::getHeight(Vec2Int) {
	return float(double(constantSettings.value) * settings.amplitude);
}

SubtractGeneratorImpl::SubtractGeneratorImpl(ContextImpl* ctx,
	const CommonSettings& common, const SubtractSettings& subtract)
	: GeneratorImpl(ctx, common),
	  first(resolve(ctx, subtract.first, true)), second(resolve(ctx, subtract.second, true)) {
	if (!validCommon(common))
		throw std::invalid_argument("Invalid subtract settings");
}

float SubtractGeneratorImpl::getHeight(Vec2Int pos) {
	const double a = first->getPoint(pos, true), b = second->getPoint(pos, true);
	return float((a - b) * settings.amplitude);
}

MultiplyGeneratorImpl::MultiplyGeneratorImpl(ContextImpl* ctx,
	const CommonSettings& common, const MultiplySettings& multiply)
	: GeneratorImpl(ctx, common),
	  first(resolve(ctx, multiply.first, true)), second(resolve(ctx, multiply.second, true)) {
	if (!validCommon(common))
		throw std::invalid_argument("Invalid multiply settings");
}

float MultiplyGeneratorImpl::getHeight(Vec2Int pos) {
	const double a = first->getPoint(pos, true), b = second->getPoint(pos, true);
	return float((a * b) * settings.amplitude);
}
// CPU, world-space adaptation of the slope-guided procedural ravines in
// Grenier et al., Computer Graphics Forum 43(1), 2024, doi:10.1111/cgf.14992.
// The sparse Gabor field is keyed by world cells instead of a fixed image UV.

#include "Generators.h"
#include "RavineKernel.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace {

using namespace ravines;
int32_t clampedCoordinate(int64_t value) {
	return int32_t(std::clamp<int64_t>(value, INT32_MIN, INT32_MAX));
}

bool valid(const GrenierSettings& c, const CommonSettings& common) {
	return common.resolution >= 2 && std::isfinite(common.scale) && common.scale > 0
		&& common.scale <= 1000000.0f
		&& std::isfinite(common.amplitude) && std::isfinite(c.frequency) && c.frequency > 0
		&& double(common.scale) * c.frequency * c.secondFrequencyRatio <= 1000000.0
		&& double(common.scale) * c.frequency * 4.0
			* std::pow(2.0, c.crestOctaves - 1) <= 1000000.0
		&& std::isfinite(c.amplitude) && c.amplitude >= 0
		&& std::isfinite(c.secondFrequencyRatio) && c.secondFrequencyRatio >= 1
		&& std::isfinite(c.secondAmplitudeRatio) && c.secondAmplitudeRatio >= 0
		&& std::isfinite(c.rounding) && c.rounding >= 0 && c.rounding <= 1
		&& std::isfinite(c.crestAmplitude) && c.crestAmplitude >= 0
		&& c.crestOctaves >= 1 && c.crestOctaves <= 12
		&& ((c.slopeX == nullptr) == (c.slopeY == nullptr));
}

std::shared_ptr<GeneratorImpl> resolve(ContextImpl* ctx, Generator handle, bool required) {
	auto result = handle ? ctx->getGenerator(handle) : nullptr;
	if ((required && !result) || (handle && (!result || result->getContext() != ctx)))
		throw std::invalid_argument("Invalid Grenier graph input");
	return result;
}

} // namespace

GrenierGeneratorImpl::GrenierGeneratorImpl(ContextImpl* ctx,
	const CommonSettings& common, const GrenierSettings& grenier)
	: GeneratorImpl(ctx, common), grenierSettings(grenier),
	  source(resolve(ctx, grenier.source, true)),
	  slopeX(resolve(ctx, grenier.slopeX, false)),
	  slopeY(resolve(ctx, grenier.slopeY, false)),
	  amplitudeMask(resolve(ctx, grenier.amplitudeMask, false)) {
	if (!valid(grenier, common) || !std::isfinite(source->getSettings().amplitude)
		|| source->getSettings().amplitude <= 0)
		throw std::invalid_argument("Invalid Grenier settings");
}

uint32_t GrenierGeneratorImpl::getOutputLayerMask() const {
	return settings.requestedLayers & HG_LAYER_RIDGE_MAP;
}

float GrenierGeneratorImpl::getHeight(Vec2Int pos) {
	float output[2]{};
	samplePointData(pos, output);
	return output[0];
}

void GrenierGeneratorImpl::samplePointData(Vec2Int pos, float* buffer) {
	evaluate(pos, buffer, nullptr);
}

void GrenierGeneratorImpl::evaluate(Vec2Int pos, float* buffer, double* extra) {
	const double baseAmplitude = source->getSettings().amplitude;
	const double height = source->getPoint(pos, true) / baseAmplitude;
	Vec2d slope{};
	if (slopeX && slopeY) {
		slope.x = slopeX->getPoint(pos, true) / baseAmplitude;
		slope.y = slopeY->getPoint(pos, true) / baseAmplitude;
	} else {
		slope.x = (double(source->getPoint({clampedCoordinate(int64_t(pos.x) + 1), pos.y}, true))
			- source->getPoint({clampedCoordinate(int64_t(pos.x) - 1), pos.y}, true))
			/ (2.0 * baseAmplitude);
		slope.y = (double(source->getPoint({pos.x, clampedCoordinate(int64_t(pos.y) + 1)}, true))
			- source->getPoint({pos.x, clampedCoordinate(int64_t(pos.y) - 1)}, true))
			/ (2.0 * baseAmplitude);
	}
	// Gradients and Gabor derivatives are both expressed per scaled world unit.
	slope.x /= settings.scale;
	slope.y /= settings.scale;
	const double mask = amplitudeMask
		? std::clamp(double(amplitudeMask->getPoint(pos, true)), 0.0, 1.0) : 1.0;
	const double amplitude = double(grenierSettings.amplitude) * mask;
	const Vec2d p{double(pos.x) * settings.scale, double(pos.y) * settings.scale};
	const Pattern first = pattern(p, slope, grenierSettings.frequency,
		grenierSettings.rounding, grenierSettings.radialAttenuation,
		worldNoise::mix(settings.seed));
	double detail = amplitude * first.height;
	if (grenierSettings.crestAmplitude > 0) {
		const double crestMask = smoothstep(0.25 * pi, 0.35 * pi, std::abs(first.phase));
		const double crest = worldNoise::fractal(p.x * grenierSettings.frequency * 4.0,
			p.y * grenierSettings.frequency * 4.0,
			worldNoise::mix(settings.seed ^ 0xbb67ae8584caa73bULL),
			grenierSettings.crestOctaves, 2.0, 0.5);
		detail += amplitude * grenierSettings.crestAmplitude * crestMask * crest;
	}
	if (grenierSettings.secondLevel) {
		const Vec2d enhancedSlope{slope.x + amplitude * first.gradX,
			slope.y + amplitude * first.gradY};
		const Pattern second = pattern(p, enhancedSlope,
			grenierSettings.frequency * grenierSettings.secondFrequencyRatio,
			grenierSettings.rounding, grenierSettings.radialAttenuation,
			worldNoise::mix(settings.seed ^ 0x3c6ef372fe94f82bULL));
		detail += amplitude * grenierSettings.secondAmplitudeRatio * first.height * second.height;
	}
	if (extra) {
		extra[0] = detail * settings.amplitude;
		extra[1] = first.phase;
	}
	buffer[0] = float((height + detail) * settings.amplitude);
	if (getOutputLayerMask() & HG_LAYER_RIDGE_MAP) buffer[1] = float(first.ridge);
}

// Adds the ravines of RavineKernel.h to a source, along the slopes of its blurred heights.
// See differences.md for the differences from Grenier et al.

#include "HeightSlopes.h"
#include "RavineKernel.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace {

using namespace ravines;

bool valid(const GrenierSettings& c, const CommonSettings& common) {
	return common.resolution >= 2 && std::isfinite(common.scale) && common.scale > 0 && common.scale <= 1000000.0f
		   && std::isfinite(common.amplitude) && std::isfinite(c.frequency) && c.frequency > 0
		   && double(common.scale) * c.frequency * c.secondFrequencyRatio <= 1000000.0
		   && double(common.scale) * c.frequency * c.crestFrequencyRatio * std::pow(2.0, c.crestOctaves - 1)
				  <= 1000000.0
		   && std::isfinite(c.amplitude) && c.amplitude >= 0 && std::isfinite(c.secondFrequencyRatio)
		   && c.secondFrequencyRatio >= 1 && std::isfinite(c.secondAmplitudeRatio) && c.secondAmplitudeRatio >= 0
		   && std::isfinite(c.rounding) && c.rounding >= 0 && c.rounding <= 1 && std::isfinite(c.crestAmplitude)
		   && c.crestAmplitude >= 0 && c.crestOctaves >= 1 && c.crestOctaves <= 12
		   && std::isfinite(c.crestFrequencyRatio) && c.crestFrequencyRatio > 0 && std::isfinite(c.kernelDensity)
		   && c.kernelDensity > 0 && c.kernelDensity <= maxKernelDensity
		   && ((c.slopeX == nullptr) == (c.slopeY == nullptr));
}

} // namespace

GrenierGeneratorImpl::GrenierGeneratorImpl(
	ContextImpl* ctx, const CommonSettings& common, const GrenierSettings& grenier)
	: GeneratorImpl(ctx, common), grenierSettings(grenier), source(resolveInput(ctx, grenier.source, true)),
	  slopeX(resolveInput(ctx, grenier.slopeX, false)), slopeY(resolveInput(ctx, grenier.slopeY, false)),
	  amplitudeMask(resolveInput(ctx, grenier.amplitudeMask, false)) {
	if (!valid(grenier, common) || !std::isfinite(source->heightAmplitude()) || source->heightAmplitude() <= 0)
		throw std::invalid_argument("Invalid Grenier settings");
	if (grenier.blurPasses != 0) {
		CommonSettings blur = common;
		blur.cacheable = false;
		smoothed = std::make_shared<BlurGeneratorImpl>(ctx, blur, BlurSettings{grenier.source, grenier.blurPasses});
	} else {
		smoothed = source;
	}
}

uint32_t GrenierGeneratorImpl::outputLayerMask() const { return settings.requestedLayers & HG_LAYER_RIDGE_MAP; }

float GrenierGeneratorImpl::getHeight(Vec2Int pos) {
	float output[2]{};
	samplePointData(pos, output);
	return output[0];
}

void GrenierGeneratorImpl::samplePointData(Vec2Int pos, float* buffer) { sampleSockets(pos, buffer, nullptr); }

int32_t GrenierGeneratorImpl::socketCount() const { return int32_t(FilterSocket::Phase) + 1; }

void GrenierGeneratorImpl::sampleSockets(Vec2Int pos, float* pixel, double* extra) {
	const double baseAmplitude = source->heightAmplitude();
	const float height = smoothed->getPoint(pos, true);
	// Gradients and Gabor derivatives are both expressed per scaled world unit.
	const Vec2d slope = slopeX && slopeY ? Vec2d{slopeX->getPoint(pos, true) / baseAmplitude / settings.scale,
											   slopeY->getPoint(pos, true) / baseAmplitude / settings.scale}
										 : ravineSlope(sampleNeighbors(*smoothed, pos), baseAmplitude, settings.scale);
	carve(pos, height, slope, pixel, extra);
}

void GrenierGeneratorImpl::generateChunkData(Vec2Int chunkPos, float* buffer) {
	const auto origin = chunkOrigin(chunkPos, settings.resolution);
	if ((slopeX && slopeY) || !origin) {
		GeneratorImpl::generateChunkData(chunkPos, buffer);
		return;
	}
	const PaddedHeights heights(*smoothed, *origin, settings.resolution);
	const double baseAmplitude = source->heightAmplitude();
	const int32_t stride = getOutputStride();
	for (int32_t x = 0; x < settings.resolution; ++x) {
		for (int32_t y = 0; y < settings.resolution; ++y) {
			const Vec2d slope = ravineSlope(heights.neighbors(x, y), baseAmplitude, settings.scale);
			carve(*origin + Vec2Int{x, y}, heights.at(x, y), slope,
				buffer + (size_t(x) * settings.resolution + y) * stride, nullptr);
		}
	}
}

void GrenierGeneratorImpl::clearAllCache() {
	GeneratorImpl::clearAllCache();
	if (smoothed != source) smoothed->clearAllCache();
}

// Adds the ravines of one point to its smoothed height.
void GrenierGeneratorImpl::carve(Vec2Int pos, float smoothedHeight, Vec2d slope, float* pixel, double* extra) {
	const double baseAmplitude = source->heightAmplitude();
	double height = smoothedHeight / baseAmplitude;
	double mask = 1.0;
	if (amplitudeMask) {
		// Ravines replace the bumps of the source. Where there are none, the source stays as it is.
		mask = std::clamp(double(amplitudeMask->getPoint(pos, true)), 0.0, 1.0);
		if (mask < 1.0) height = height * mask + source->getPoint(pos, true) / baseAmplitude * (1.0 - mask);
	}
	const double amplitude = double(grenierSettings.amplitude) * mask;
	const Vec2d p{double(pos.x) * settings.scale, double(pos.y) * settings.scale};
	const Kernels kernels{grenierSettings.frequency, grenierSettings.kernelDensity};
	const Pattern first = pattern(p, slope, grenierSettings.frequency, kernels, grenierSettings.rounding,
		grenierSettings.radialAttenuation, worldNoise::mix(settings.seed));
	double detail = amplitude * first.height;
	const double crestWeight = crestMask(first.phase);
	if (grenierSettings.crestAmplitude > 0 && crestWeight > 0) {
		const double frequency = double(grenierSettings.frequency) * grenierSettings.crestFrequencyRatio;
		const double crest = crestNoise(p * frequency, settings.seed, grenierSettings.crestOctaves);
		detail += amplitude * grenierSettings.crestAmplitude * (crestWeight * crest);
	}
	if (grenierSettings.secondLevel) {
		const Vec2d enhancedSlope{slope.x + amplitude * first.gradX, slope.y + amplitude * first.gradY};
		const Pattern second = pattern(p, enhancedSlope,
			double(grenierSettings.frequency) * grenierSettings.secondFrequencyRatio, kernels, grenierSettings.rounding,
			grenierSettings.radialAttenuation, worldNoise::mix(settings.seed ^ secondLevelSeedSalt));
		detail += amplitude * grenierSettings.secondAmplitudeRatio * first.height * second.height;
	}
	if (extra) {
		extra[int32_t(FilterSocket::Delta) - firstExtraSocket] = detail * settings.amplitude;
		extra[int32_t(FilterSocket::Phase) - firstExtraSocket] = first.phase;
	}
	pixel[0] = float((height + detail) * settings.amplitude);
	if (outputLayerMask() & HG_LAYER_RIDGE_MAP) pixel[1] = float(first.ridge);
}

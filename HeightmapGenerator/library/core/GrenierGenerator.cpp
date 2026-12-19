// CPU, world-space adaptation of the slope-guided procedural ravines in
// Grenier et al., Computer Graphics Forum 43(1), 2024, doi:10.1111/cgf.14992.
// The sparse Gabor field is keyed by world cells instead of a fixed image UV.

#include "Generators.h"
#include "WorldNoise.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace {

constexpr double pi = 3.1415926535897932384626433832795;
constexpr double tau = 2.0 * pi;

struct Vec2d {
	double x, y;
};

struct ComplexField {
	double real = 0, imag = 0;
	double realDx = 0, realDy = 0;
	double imagDx = 0, imagDy = 0;
};

struct Pattern {
	double height, gradX, gradY, ridge, phase;
};

int32_t clampedCoordinate(int64_t value) {
	return int32_t(std::clamp<int64_t>(value, INT32_MIN, INT32_MAX));
}

double profile(double real, double imag, double rounding, bool radialAttenuation) {
	const double phi = std::atan2(imag, real);
	const double radius = std::hypot(real, imag);
	const double alpha = 1.0 + 2.0 * std::sqrt(rounding);
	const double angular = std::sqrt(alpha * (phi / pi) * (phi / pi) + rounding)
		- std::sqrt(rounding);
	const double radial = radialAttenuation ? (2.0 / pi) * std::atan(24.0 * radius) : 1.0;
	return radial * angular + (1.0 - radial) * 0.5;
}

ComplexField gaborField(Vec2d p, Vec2d direction, double frequency, uint64_t seed) {
	// Each cell has one deterministic impulse. The Gaussian footprint is local,
	// so the same position is evaluated independently in any chunk order.
	const double sx = p.x * frequency, sy = p.y * frequency;
	const int64_t cellX = int64_t(std::floor(sx)), cellY = int64_t(std::floor(sy));
	const double sigma = 0.5 / frequency;
	const double inverseSigma2 = 1.0 / (sigma * sigma);
	ComplexField field{};
	for (int oy = -2; oy <= 2; ++oy) {
		for (int ox = -2; ox <= 2; ++ox) {
			const int64_t ix = cellX + ox, iy = cellY + oy;
			const uint64_t h = worldNoise::cellHash(ix, iy, seed);
			const double px = (double(ix) + worldNoise::unit(worldNoise::mix(h))) / frequency;
			const double py = (double(iy) + worldNoise::unit(worldNoise::mix(h ^ 0x6a09e667f3bcc909ULL))) / frequency;
			const double dx = p.x - px, dy = p.y - py;
			const double gaussian = std::exp(-0.5 * (dx * dx + dy * dy) * inverseSigma2);
			if (gaussian < 1e-8) continue;
			const double angle = tau * frequency * (dx * direction.x + dy * direction.y);
			const double cosine = std::cos(angle), sine = std::sin(angle);
			const double gx = -dx * inverseSigma2, gy = -dy * inverseSigma2;
			const double ax = tau * frequency * direction.x, ay = tau * frequency * direction.y;
			field.real += gaussian * cosine;
			field.imag += gaussian * sine;
			field.realDx += gaussian * (gx * cosine - ax * sine);
			field.realDy += gaussian * (gy * cosine - ay * sine);
			field.imagDx += gaussian * (gx * sine + ax * cosine);
			field.imagDy += gaussian * (gy * sine + ay * cosine);
		}
	}
	return field;
}

Pattern pattern(Vec2d p, Vec2d slope, double frequency, double rounding,
	bool radialAttenuation, uint64_t seed) {
	const double slopeLength = std::hypot(slope.x, slope.y);
	const Vec2d direction = slopeLength > 1e-12
		? Vec2d{-slope.y / slopeLength, slope.x / slopeLength} : Vec2d{1.0, 0.0};
	const ComplexField field = gaborField(p, direction, frequency, seed);
	const double epsilon = 1e-3;
	const double dhReal = (profile(field.real + epsilon, field.imag, rounding, radialAttenuation)
		- profile(field.real - epsilon, field.imag, rounding, radialAttenuation)) / (2.0 * epsilon);
	const double dhImag = (profile(field.real, field.imag + epsilon, rounding, radialAttenuation)
		- profile(field.real, field.imag - epsilon, rounding, radialAttenuation)) / (2.0 * epsilon);
	const double phase = std::atan2(field.imag, field.real);
	return {
		profile(field.real, field.imag, rounding, radialAttenuation),
		dhReal * field.realDx + dhImag * field.imagDx,
		dhReal * field.realDy + dhImag * field.imagDy,
		-std::cos(phase), phase
	};
}

double smoothstep(double a, double b, double x) {
	const double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
	return t * t * (3.0 - 2.0 * t);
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
	buffer[0] = float((height + detail) * settings.amplitude);
	if (getOutputLayerMask() & HG_LAYER_RIDGE_MAP) buffer[1] = float(first.ridge);
}

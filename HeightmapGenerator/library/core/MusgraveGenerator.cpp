// F. Kenton Musgrave, Texturing & Modeling: A Procedural Approach, 3rd ed.
// DistNoise / VecNoise (pp. 450-451) applied once before RidgedMultifractal
// (pp. 504-505). The noise basis follows Ken Perlin's classic noise3.
#include "Generators.h"
#include "WorldNoise.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

MusgraveGeneratorImpl::MusgraveGeneratorImpl(ContextImpl* ctx,
	const CommonSettings& common, const MusgraveSettings& m)
	: GeneratorImpl(ctx, common), model(m), basis(common.seed),
	  warpX(ctx->getGenerator(m.warpX)), warpY(ctx->getGenerator(m.warpY)) {
	if ((m.warpX && !warpX) || (m.warpY && !warpY)
		|| common.resolution < 2 || !std::isfinite(common.scale) || common.scale <= 0
		|| !std::isfinite(common.amplitude) || m.octaves < 1 || m.octaves > int(spectrum.size())
		|| !std::isfinite(m.lacunarity) || m.lacunarity < 1 || m.lacunarity > 16
		|| !std::isfinite(m.hurst) || m.hurst < 0 || !std::isfinite(m.offset)
		|| !std::isfinite(m.gain) || m.gain < 0 || !std::isfinite(m.distortion))
		throw std::invalid_argument("Invalid Musgrave settings");

	double frequency = 1.0, sum = 0.0;
	for (int i = 0; i < m.octaves; ++i) {
		spectrum[i] = std::pow(frequency, -double(m.hurst));
		sum += spectrum[i];
		frequency *= m.lacunarity;
	}
	const double bound = std::abs(double(m.offset)) + 2.0;
	if (common.scale * frequency / m.lacunarity > 1e6
		|| sum * bound * bound * std::abs(common.amplitude) > std::numeric_limits<float>::max())
		throw std::invalid_argument("Musgrave frequency or amplitude out of range");

}

uint32_t MusgraveGeneratorImpl::getOutputLayerMask() const {
	return settings.requestedLayers & HG_LAYER_RIDGE_MAP;
}

float MusgraveGeneratorImpl::getHeight(Vec2Int pos) {
	float sample[2];
	samplePointData(pos, sample);
	return sample[0];
}

void MusgraveGeneratorImpl::samplePointData(Vec2Int pos, float* buffer) {
	Point p{double(pos.x) * settings.scale, double(pos.y) * settings.scale, 0.0};
	const double strength = model.distortion;
	if (strength != 0.0) {
		if (warpX || warpY) {
			if (warpX) p.x += strength * warpX->getPoint(pos, true);
			if (warpY) p.y += strength * warpY->getPoint(pos, true);
		} else {
			// Evaluate all components at the original point before displacing it.
			const Point q{p.x + 0.5, p.y + 0.5, p.z + 0.5};
			p.x += strength * basis.noise(q);
			p.y += strength * basis.noise({q.x + 3.33, q.y + 3.33, q.z + 3.33});
			p.z += strength * basis.noise({q.x + 7.77, q.y + 7.77, q.z + 7.77});
		}
	}

	double total = 0.0, weight = 1.0;
	for (int i = 0; i < model.octaves; ++i) {
		const double ridge = model.offset - std::abs(basis.noise(p));
		const double signal = ridge * ridge * weight;
		if (i == 0 && (getOutputLayerMask() & HG_LAYER_RIDGE_MAP))
			buffer[1] = float(2.0 * std::clamp(signal, 0.0, 1.0) - 1.0);
		total += spectrum[i] * signal;
		// The feedback uses the weighted signal BEFORE spectral attenuation.
		weight = std::clamp(signal * model.gain, 0.0, 1.0);
		if (weight == 0.0) break;
		p.x *= model.lacunarity;
		p.y *= model.lacunarity;
		p.z *= model.lacunarity;
	}
	buffer[0] = float(total * settings.amplitude);
}

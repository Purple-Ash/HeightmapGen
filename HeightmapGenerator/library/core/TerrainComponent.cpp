// Scalar sockets are evaluated in topological order, once per world point.
// A chunk owns its scratch space. There is no mutable cross-request cache.
#include "HeightSlopes.h"
#include "ErosionKernel.h"
#include "RavineKernel.h"
#include "TerrainComponentLayout.h"
#include <algorithm>
#include <stdexcept>
#include <unordered_map>

namespace {
using namespace terrainComponent;
using terrainMath::Vec2d;
using Op = TerrainOp;

// Outputs of one component. The erosion state is the widest set.
using Row = std::array<double, StateSize>;
static_assert(
	std::all_of(std::begin(layouts), std::end(layouts), [](const Layout& l) { return l.outputs <= StateSize; }));

void check(bool valid) {
	if (!valid) throw std::invalid_argument("Invalid component settings");
}

erosion::State loadState(const double* v) {
	return {
		.strength = v[Strength],
		.frequency = v[Frequency],
		.roundingMultiplier = v[Rounding],
		.magnitude = v[Magnitude],
		.heightDelta = v[Delta],
		.mask = v[Mask],
		.ridgeMask = v[RidgeMask],
		.ridgeTarget = v[RidgeTarget],
		.gullySlope = {v[SlopeX], v[SlopeY]},
		.fadeTarget = v[FadeTarget],
	};
}
Row saveState(const erosion::State& s) {
	Row row;
	row[Delta] = s.heightDelta;
	row[Magnitude] = s.magnitude;
	row[SlopeX] = s.gullySlope.x;
	row[SlopeY] = s.gullySlope.y;
	row[Mask] = s.mask;
	row[RidgeMask] = s.ridgeMask;
	row[RidgeTarget] = s.ridgeTarget;
	row[FadeTarget] = s.fadeTarget;
	row[Strength] = s.strength;
	row[Frequency] = s.frequency;
	row[Rounding] = s.roundingMultiplier;
	return row;
}

class Component final : public GeneratorImpl {
	struct Step {
		Generator source;
		const Component* component;
		int slots[HG_MAX_COMPONENT_INPUTS]{};
	};
	TerrainComponentSettings spec;
	const Layout* layout = nullptr;
	std::shared_ptr<GeneratorImpl> parents[HG_MAX_COMPONENT_INPUTS];
	std::vector<Step> plan;
	// Most reconstructions have one scalar base. Cache a three-column
	// sliding window for its central differences when sampling a chunk.
	Generator surfaceSource = nullptr;
	struct Window {
		std::vector<float> columns[3];
		int y = 0;
	};
	std::unique_ptr<ClassicNoise> basis;
	ErosionFilterSettings cfg;
	double spectralWeight = 1.0;
	using Index = std::unordered_map<Generator, int>;

	int compile(Generator source, Index& indices) {
		if (auto found = indices.find(source); found != indices.end()) return found->second;
		auto* component = dynamic_cast<Component*>(source);
		Step step{source, component};
		if (component) {
			for (int i = 0; i < component->layout->inputs; ++i)
				if (auto handle = component->spec.inputs[i]) step.slots[i] = compile(handle, indices);
		}
		plan.push_back(step);
		return indices[source] = int(plan.size()); // slot 0 is a constant zero
	}

	void prepare() {
		const auto* p = spec.parameters;
		for (float value : spec.parameters)
			check(std::isfinite(value));
		auto integer = [](float x, int lo, int hi) { return x >= lo && x <= hi && x == std::floor(x); };
		switch (spec.operation) {
		case Op::Clamp:
			check(p[param::clamp::minimum] <= p[param::clamp::maximum]);
			break;
		case Op::Smoothstep:
			check(p[param::smoothstep::low] < p[param::smoothstep::high]);
			break;
		case Op::Fade:
			check(p[param::fade::valleyAltitude] < p[param::fade::peakAltitude]);
			break;
		case Op::Coordinates:
			// Octave 0 ignores the lacunarity, which callers of the C API may leave at 0.
			check(integer(p[param::coordinates::octave], 0, 15)
				  && (p[param::coordinates::octave] == 0
					  || (p[param::coordinates::lacunarity] >= 1 && p[param::coordinates::lacunarity] <= 16)));
			break;
		case Op::Perlin3: {
			const float lacunarity = p[param::perlin3::lacunarity];
			check(integer(p[param::perlin3::octave], 0, 15) && lacunarity >= 1 && lacunarity <= 16);
			basis = std::make_unique<ClassicNoise>(settings.seed);
			break;
		}
		case Op::VectorNoise:
			basis = std::make_unique<ClassicNoise>(settings.seed);
			break;
		case Op::RidgeOctave: {
			using namespace param::ridgeOctave;
			check(integer(p[octave], 0, 15) && p[hurst] >= 0 && p[lacunarity] >= 1 && p[lacunarity] <= 16
				  && p[gain] >= 0);
			double frequency = 1;
			for (int i = 0; i < p[octave]; ++i)
				frequency *= p[lacunarity];
			spectralWeight = std::pow(frequency, -double(p[hurst]));
			break;
		}
		case Op::Surface:
			check(spec.ports[0] == 0 && parents[0]->heightAmplitude() > 0);
			break;
		case Op::Gabor:
			check(p[param::gabor::frequency] > 0 && p[param::gabor::ratio] >= 1 && p[param::gabor::kernelDensity] > 0
				  && p[param::gabor::kernelDensity] <= ravines::maxKernelDensity);
			break;
		case Op::Profile:
			check(p[param::profile::rounding] >= 0 && p[param::profile::rounding] <= 1);
			break;
		case Op::Crest:
			check(p[param::crest::frequency] > 0 && integer(p[param::crest::octaves], 1, 12)
				  && p[param::crest::frequencyRatio] > 0);
			break;
		case Op::Compose:
			check(parents[0] || parents[1]);
			break;
		case Op::ErosionStart: {
			using namespace param::erosionStart;
			check(p[erosionScale] > 0 && p[strength] >= 0 && p[cellScale] > 0 && p[assumedSlopeMix] >= 0
				  && p[assumedSlopeMix] <= 1);
			cfg.erosionScale = p[erosionScale];
			cfg.strength = p[strength];
			cfg.cellScale = p[cellScale];
			cfg.creaseRounding = p[creaseRounding];
			cfg.ridgeRounding = p[ridgeRounding];
			cfg.inputRounding = p[inputRounding];
			cfg.inputOnset = p[inputOnset];
			cfg.ridgeInputOnset = p[ridgeInputOnset];
			cfg.assumedSlope = p[assumedSlope];
			cfg.assumedSlopeMix = p[assumedSlopeMix];
			break;
		}
		case Op::Phacelle: {
			using namespace param::phacelle;
			check(p[cellScale] > 0 && p[normalization] >= 0 && p[normalization] <= 1);
			cfg.cellScale = p[cellScale];
			cfg.normalization = p[normalization];
			break;
		}
		case Op::ErosionStack: {
			using namespace param::erosionStack;
			check(p[cellScale] > 0 && p[normalization] >= 0 && p[normalization] <= 1 && integer(p[octaves], 0, 16));
			cfg.cellScale = p[cellScale];
			cfg.normalization = p[normalization];
			cfg.octaves = int(p[octaves]);
			[[fallthrough]];
		}
		case Op::ErosionStep: {
			using namespace param::erosionStep;
			check(p[detail] > 0 && p[gain] >= 0 && p[lacunarity] >= 1);
			cfg.gullyWeight = p[gullyWeight];
			cfg.detail = p[detail];
			cfg.creaseRounding = p[creaseRounding];
			cfg.ridgeRounding = p[ridgeRounding];
			cfg.gullyOnset = p[gullyOnset];
			cfg.ridgeGullyOnset = p[ridgeGullyOnset];
			cfg.gain = p[gain];
			cfg.lacunarity = p[lacunarity];
			cfg.octaveRounding = p[octaveRounding];
			break;
		}
		default:
			break;
		}
	}

	void compute(Vec2Int pos, const double* v, Row& out, const Window* window) const {
		const float* p = spec.parameters;
		const auto seed = settings.seed;
		// Coordinates ultimately converted to int64 lattice cells need headroom
		// for neighbour lookups. Report invalid fields through the finite check.
		auto safe = [](double x, double y) { return std::abs(x) < 0x1p62 && std::abs(y) < 0x1p62; };
		switch (spec.operation) {
		case Op::Select:
			out[0] = v[0];
			break;
		case Op::Pack:
			out[0] = float(v[0]);
			out[1] = float(v[1]);
			break;
		case Op::Absolute:
			out[0] = std::abs(v[0]);
			break;
		case Op::Clamp:
			out[0] = std::clamp(v[0], double(p[param::clamp::minimum]), double(p[param::clamp::maximum]));
			break;
		case Op::Power:
			out[0] = std::pow(v[0], p[param::power::exponent]);
			break;
		case Op::Sum:
			out[0] = v[0] + v[1];
			break;
		case Op::Product:
			out[0] = v[0] * v[1];
			break;
		case Op::Difference:
			out[0] = v[0] - v[1];
			break;
		case Op::Smoothstep:
			out[0] = terrainMath::smoothstep(p[param::smoothstep::low], p[param::smoothstep::high], v[0]);
			break;
		case Op::Coordinates:
			out = {double(pos.x) * settings.scale, double(pos.y) * settings.scale, p[param::coordinates::z]};
			for (int i = 0; i < p[param::coordinates::octave]; ++i)
				for (int axis = 0; axis < 3; ++axis)
					out[axis] *= p[param::coordinates::lacunarity];
			break;
		case Op::VectorNoise: {
			const auto noise = basis->vectorNoise({v[0], v[1], v[2]});
			out = {noise.x, noise.y, noise.z};
			break;
		}
		case Op::Displace:
			for (int i = 0; i < 3; ++i)
				out[i] = v[i] + p[param::displace::distortion] * v[i + 3];
			break;
		case Op::Perlin3: {
			using namespace param::perlin3;
			ClassicNoise::Point point{v[0], v[1], v[2]};
			for (int i = 0; i < p[octave]; ++i) {
				point.x *= p[lacunarity];
				point.y *= p[lacunarity];
				point.z *= p[lacunarity];
			}
			out[0] = basis->noise(point);
			break;
		}
		case Op::RidgeProfile: {
			double r = p[param::ridgeProfile::offset] - std::abs(v[0]);
			out = {r * r, 2 * std::clamp(r * r, 0.0, 1.0) - 1};
			break;
		}
		case Op::RidgeOctave: {
			double signal = v[0] * (parents[2] ? v[2] : 1.0);
			out = {v[1] + signal * spectralWeight, std::clamp(signal * p[param::ridgeOctave::gain], 0.0, 1.0)};
			break;
		}
		case Op::Surface: {
			auto& base = parents[0];
			const double amplitude = base->heightAmplitude();
			Neighbors neighbors;
			if (window) {
				const auto& columns = window->columns;
				const int y = window->y;
				neighbors = {columns[2][y], columns[0][y], columns[1][y + 1], columns[1][y - 1]};
			} else {
				neighbors = sampleNeighbors(*base, pos);
			}
			const Vec2d slope = p[param::surface::johansenPrecision]
									? erosionSlope(neighbors, amplitude, settings.scale)
									: ravineSlope(neighbors, amplitude, settings.scale);
			out = {v[0] / amplitude, slope.x, slope.y};
			break;
		}
		case Op::Direction: {
			auto d = ravines::directionFor({v[0], v[1]});
			out = {d.x, d.y};
			break;
		}
		case Op::Gabor: {
			using namespace param::gabor;
			const double waves = double(p[frequency]) * (p[second] ? p[ratio] : 1.0);
			if (!safe(v[0] * p[frequency], v[1] * p[frequency])) {
				out.fill(NAN);
				break;
			}
			auto field = ravines::gaborField({v[0], v[1]}, {v[2], v[3]}, waves, {p[frequency], p[kernelDensity]},
				worldNoise::mix(seed ^ (p[second] ? ravines::secondLevelSeedSalt : 0)));
			out = {field.real, field.imag, field.realDx, field.realDy, field.imagDx, field.imagDy};
			break;
		}
		case Op::Profile: {
			using namespace param::profile;
			auto r = ravines::shape({v[0], v[1], v[2], v[3], v[4], v[5]}, p[rounding], p[radialAttenuation] != 0);
			out = {r.height, r.gradX, r.gradY, r.ridge, r.phase};
			break;
		}
		case Op::EnhancedSlope:
			out = {v[0] + v[4] * v[2], v[1] + v[4] * v[3]};
			break;
		case Op::Crest: {
			const int octaves = int(p[param::crest::octaves]);
			const Vec2d point =
				Vec2d{v[0], v[1]} * (double(p[param::crest::frequency]) * p[param::crest::frequencyRatio]);
			if (!safe(std::ldexp(point.x, octaves), std::ldexp(point.y, octaves))) {
				out.fill(NAN);
				break;
			}
			const double mask = ravines::crestMask(v[2]);
			out = {mask > 0 ? mask * ravines::crestNoise(point, seed, octaves) : 0, mask};
			break;
		}
		case Op::Detail:
			out[0] = v[1] * v[0] + v[1] * p[param::detail::crestAmplitude] * v[2]
					 + v[1] * p[param::detail::secondAmplitudeRatio] * v[0] * v[3];
			break;
		case Op::Compose:
			out = {float((v[0] + v[1]) * settings.amplitude), float(v[2]), v[1] * settings.amplitude};
			break;
		case Op::Fade: {
			const float valley = p[param::fade::valleyAltitude], peak = p[param::fade::peakAltitude];
			out[0] = std::clamp(2 * (v[0] - valley) / (peak - valley) - 1, -1.0, 1.0);
			break;
		}
		case Op::ErosionStart:
			out = saveState(erosion::initial({v[0], v[1]}, v[2], cfg));
			break;
		case Op::Phacelle: {
			erosion::State state{};
			state.gullySlope = {v[2], v[3]};
			state.frequency = v[4];
			if (!safe(v[0] * v[4], v[1] * v[4])) {
				out.fill(NAN);
				break;
			}
			auto wave = erosion::oriented({v[0], v[1]}, state, cfg, seed);
			out = {wave.cosine, wave.sine, wave.side.x, wave.side.y};
			break;
		}
		case Op::ErosionStep: {
			auto s = loadState(v);
			const double* wave = v + StateSize; // a Phacelle sample follows the state
			erosion::advance(s, {wave[0], wave[1], {wave[2], wave[3]}}, cfg);
			out = saveState(s);
			break;
		}
		case Op::ErosionStack: {
			auto s = loadState(v);
			const Vec2d point{v[StateSize], v[StateSize + 1]}; // coordinates follow the state
			for (int i = 0; i < cfg.octaves; ++i) {
				if (!safe(point.x * s.frequency, point.y * s.frequency)) {
					out.fill(NAN);
					return;
				}
				erosion::advance(s, erosion::oriented(point, s, cfg, seed), cfg);
			}
			out = saveState(s);
			break;
		}
		case Op::ErosionEnd: {
			const double offset =
				terrainMath::lerp(p[param::erosionEnd::heightOffset], -v[4], p[param::erosionEnd::heightOffsetFade])
				* v[1];
			out = {v[0] + offset, v[2] * (1 - v[3]), offset};
			break;
		}
		case Op::Normalize: {
			const double length = std::hypot(v[0], v[1]);
			out = length > 0 ? Row{v[0] / length, v[1] / length, length} : Row{};
			break;
		}
		}
	}

	void run(Vec2Int pos, Row* rows, float* buffer, const Window* window = nullptr) const {
		int slot = 1;
		for (const auto& step : plan) {
			auto& out = rows[slot++];
			if (auto* node = step.component) {
				double inputs[HG_MAX_COMPONENT_INPUTS];
				for (int i = 0; i < node->layout->inputs; ++i)
					inputs[i] = rows[step.slots[i]][node->spec.ports[i]];
				node->compute(pos, inputs, out, window && node->spec.inputs[0] == surfaceSource ? window : nullptr);
			} else if (window && step.source == surfaceSource) {
				out[0] = window->columns[1][window->y];
			} else {
				float sample[maxOutputStride]{};
				step.source->sampleSockets(pos, sample, &out[firstExtraSocket]);
				out[0] = sample[0];
				out[1] = sample[1];
			}
		}
		const auto& last = rows[plan.size()];
		buffer[0] = float(last[0]);
		if (outputLayerMask()) buffer[1] = float(last[1]);
	}

	float getHeight(Vec2Int pos) override {
		float sample[2];
		samplePointData(pos, sample);
		return sample[0];
	}
	void samplePointData(Vec2Int pos, float* buffer) override {
		std::vector<Row> rows(plan.size() + 1);
		run(pos, rows.data(), buffer);
	}
	void generateChunkData(Vec2Int chunk, float* buffer) override {
		std::vector<Row> rows(plan.size() + 1);
		const int n = settings.resolution, stride = getOutputStride();
		const auto origin = chunkOrigin(chunk, n);
		if (!origin) {
			std::fill_n(buffer, size_t(n) * n * stride, NAN);
			return;
		}
		const int64_t x0 = origin->x, y0 = origin->y;
		Window window;
		auto fillColumn = [&](int64_t x, std::vector<float>& column) {
			column.resize(size_t(n) + 2);
			for (int y = -1; y <= n; ++y)
				column[y + 1] = surfaceSource->getPoint({clampedCoordinate(x), clampedCoordinate(y0 + y)}, true);
		};
		auto& columns = window.columns;
		if (surfaceSource) {
			fillColumn(x0 - 1, columns[1]);
			fillColumn(x0, columns[2]);
		}
		for (int x = 0; x < n; ++x) {
			if (surfaceSource) {
				columns[0].swap(columns[1]);
				columns[1].swap(columns[2]);
				fillColumn(x0 + x + 1, columns[2]);
			}
			for (int y = 0; y < n; ++y) {
				window.y = y + 1;
				run({int32_t(x0 + x), int32_t(y0 + y)}, rows.data(), buffer + (size_t(x) * n + y) * stride,
					surfaceSource ? &window : nullptr);
			}
		}
	}
	int32_t socketCount() const override { return layout->outputs; }
	float heightAmplitude() const override {
		const bool copiesHeight = spec.operation == Op::Select && spec.ports[0] == int(FilterSocket::Height);
		return copiesHeight ? parents[0]->heightAmplitude() : settings.amplitude;
	}
	uint32_t outputLayerMask() const override {
		return (spec.operation == Op::Pack || (spec.operation == Op::Compose && parents[2]))
				   ? settings.requestedLayers & HG_LAYER_RIDGE_MAP
				   : 0;
	}

public:
	Component(Context ctx, const CommonSettings& common, const TerrainComponentSettings& op)
		: GeneratorImpl(ctx, common), spec(op) {
		check(size_t(op.operation) < std::size(layouts) && common.resolution >= 2 && std::isfinite(common.amplitude)
			  && std::isfinite(common.scale) && common.scale > 0);
		layout = &layouts[size_t(op.operation)];
		for (int i = 0; i < layout->inputs; ++i) {
			const auto input = op.inputs[i];
			if (!input) {
				check(i >= layout->required && op.ports[i] == 0);
				continue;
			}
			parents[i] = ctx->getGenerator(input);
			check(parents[i] != nullptr);
			check(op.ports[i] >= 0 && op.ports[i] < input->socketCount());
			// A generator's socket 1 is always the ridge map, which it may not emit.
			if (op.ports[i] == int(FilterSocket::Ridge) && !dynamic_cast<Component*>(input))
				check(input->outputLayerMask() & HG_LAYER_RIDGE_MAP);
		}
		prepare();
		Index index;
		compile(this, index);
		for (const auto& step : plan) {
			if (step.component && step.component->spec.operation == Op::Surface) {
				const auto& base = plan[step.slots[0] - 1];
				if (!base.component && base.source->socketCount() == 1) {
					surfaceSource = base.source;
					break;
				}
			}
		}
	}
};
} // namespace

HG_API Generator createTerrainComponent(Context ctx, CommonSettings common, TerrainComponentSettings op) {
	return createGenerator<Component>(ctx, common, op);
}

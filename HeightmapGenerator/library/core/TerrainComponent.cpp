// Scalar sockets are evaluated in topological order, once per world point.
// A chunk owns its scratch space. There is no mutable cross-request cache.
#include "Generators.h"
#include "ErosionKernel.h"
#include "RavineKernel.h"
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <unordered_map>

namespace {
using Op = TerrainOp;
using Row = std::array<double, 11>;
struct Layout {
	int inputs, outputs, required;
};
// Required inputs form a prefix. See tools/terrain_components.py.
constexpr Layout layouts[] = {{1, 1, 1},  {2, 2, 2}, {1, 1, 1},	   {1, 1, 1},	 {1, 1, 1}, {2, 1, 2},
							  {2, 1, 2},  {2, 1, 2}, {1, 1, 1},	   {0, 3, 0},	 {3, 3, 3}, {6, 3, 3},
							  {3, 1, 3},  {1, 2, 1}, {3, 2, 1},	   {1, 3, 1},	 {2, 2, 2}, {4, 6, 4},
							  {6, 5, 6},  {5, 2, 5}, {3, 2, 3},	   {4, 1, 2},	 {3, 3, 0}, {1, 1, 1},
							  {3, 11, 3}, {5, 4, 5}, {15, 11, 15}, {13, 11, 13}, {5, 3, 5}, {2, 3, 2}};
void check(bool valid) {
	if (!valid)
		throw std::invalid_argument("Invalid component settings");
}

erosion::State loadState(const double* v) {
	return {v[8], v[9], v[10], v[1], v[0], v[4], v[5], v[6], {v[2], v[3]}, v[7]};
}
Row saveState(const erosion::State& s) {
	return {s.heightDelta, s.magnitude, s.gullySlope.x,		 s.gullySlope.y,
			s.mask,		   s.ridgeMask, s.ridgeTarget,		 s.fadeTarget,
			s.strength,	   s.frequency, s.roundingMultiplier};
}

class Component final : public GeneratorImpl {
	struct Step {
		Generator source;
		const Component* component;
		int slots[16]{};
		GrenierGeneratorImpl* grenier;
		ErosionFilterGeneratorImpl* johansen;
	};
	TerrainComponentSettings spec;
	Layout layout;
	std::shared_ptr<GeneratorImpl> parents[16];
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
		if (auto found = indices.find(source); found != indices.end())
			return found->second;
		auto* component = dynamic_cast<Component*>(source);
		Step step{source,
				  component,
				  {},
				  dynamic_cast<GrenierGeneratorImpl*>(source),
				  dynamic_cast<ErosionFilterGeneratorImpl*>(source)};
		if (component) {
			for (int i = 0; i < component->layout.inputs; ++i)
				if (auto handle = component->spec.inputs[i])
					step.slots[i] = compile(handle, indices);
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
			check(p[0] <= p[1]);
			break;
		case Op::Smoothstep:
		case Op::Fade:
			check(p[0] < p[1]);
			break;
		case Op::Perlin3:
			check(integer(p[0], 0, 15) && p[1] >= 1 && p[1] <= 16);
			[[fallthrough]];
		case Op::VectorNoise:
			basis = std::make_unique<ClassicNoise>(settings.seed);
			break;
		case Op::RidgeOctave: {
			check(integer(p[0], 0, 15) && p[1] >= 0 && p[2] >= 1 && p[2] <= 16 && p[3] >= 0);
			double frequency = 1;
			for (int i = 0; i < p[0]; ++i)
				frequency *= p[2];
			spectralWeight = std::pow(frequency, -double(p[1]));
			break;
		}
		case Op::Surface:
			check(spec.ports[0] == 0 && parents[0]->getSettings().amplitude > 0);
			break;
		case Op::Gabor:
			check(p[0] > 0 && p[2] >= 1);
			break;
		case Op::Profile:
			check(p[0] >= 0 && p[0] <= 1);
			break;
		case Op::Crest:
			check(p[0] > 0 && integer(p[1], 1, 12));
			break;
		case Op::Compose:
			check(parents[0] || parents[1]);
			break;
		case Op::ErosionStart:
			check(p[0] > 0 && p[1] >= 0 && p[2] > 0 && p[9] >= 0 && p[9] <= 1);
			cfg.erosionScale = p[0];
			cfg.strength = p[1];
			cfg.cellScale = p[2];
			cfg.creaseRounding = p[3];
			cfg.ridgeRounding = p[4];
			cfg.inputRounding = p[5];
			cfg.inputOnset = p[6];
			cfg.ridgeInputOnset = p[7];
			cfg.assumedSlope = p[8];
			cfg.assumedSlopeMix = p[9];
			break;
		case Op::Phacelle:
			check(p[0] > 0 && p[1] >= 0 && p[1] <= 1);
			cfg.cellScale = p[0];
			cfg.normalization = p[1];
			break;
		case Op::ErosionStack:
			check(p[9] > 0 && p[10] >= 0 && p[10] <= 1 && integer(p[11], 0, 16));
			cfg.cellScale = p[9];
			cfg.normalization = p[10];
			cfg.octaves = int(p[11]);
			[[fallthrough]];
		case Op::ErosionStep:
			check(p[1] > 0 && p[6] >= 0 && p[7] >= 1);
			cfg.gullyWeight = p[0];
			cfg.detail = p[1];
			cfg.creaseRounding = p[2];
			cfg.ridgeRounding = p[3];
			cfg.gullyOnset = p[4];
			cfg.ridgeGullyOnset = p[5];
			cfg.gain = p[6];
			cfg.lacunarity = p[7];
			cfg.octaveRounding = p[8];
			break;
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
			out[0] = std::clamp(v[0], double(p[0]), double(p[1]));
			break;
		case Op::Power:
			out[0] = std::pow(v[0], p[0]);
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
			out[0] = ravines::smoothstep(p[0], p[1], v[0]);
			break;
		case Op::Coordinates:
			out = {double(pos.x) * settings.scale, double(pos.y) * settings.scale, p[0]};
			break;
		case Op::VectorNoise:
			for (int i = 0; i < 3; ++i) {
				const double shift = i == 0 ? 0.0 : i == 1 ? 3.33 : 7.77;
				out[i] = basis->noise({v[0] + 0.5 + shift, v[1] + 0.5 + shift, v[2] + 0.5 + shift});
			}
			break;
		case Op::Displace:
			for (int i = 0; i < 3; ++i)
				out[i] = v[i] + p[0] * v[i + 3];
			break;
		case Op::Perlin3: {
			ClassicNoise::Point point{v[0], v[1], v[2]};
			for (int i = 0; i < p[0]; ++i) {
				point.x *= p[1];
				point.y *= p[1];
				point.z *= p[1];
			}
			out[0] = basis->noise(point);
			break;
		}
		case Op::RidgeProfile: {
			double r = p[0] - std::abs(v[0]);
			out = {r * r, 2 * std::clamp(r * r, 0.0, 1.0) - 1};
			break;
		}
		case Op::RidgeOctave: {
			double signal = v[0] * (parents[2] ? v[2] : 1.0);
			out = {v[1] + signal * spectralWeight, std::clamp(signal * p[3], 0.0, 1.0)};
			break;
		}
		case Op::Surface: {
			auto& base = parents[0];
			const double amplitude = base->getSettings().amplitude;
			out[0] = v[0] / amplitude;
			auto offset = [](int x, int d) {
				return int32_t(std::clamp<int64_t>(int64_t(x) + d, INT32_MIN, INT32_MAX));
			};
			auto slope = [&](float a, float b) {
				return p[0] ? double(a - b) * (1.0 / (2 * amplitude * settings.scale))
							: (double(a) - b) / (2 * amplitude) / settings.scale;
			};
			if (window) {
				auto& columns = window->columns;
				int y = window->y;
				out[1] = slope(columns[2][y], columns[0][y]);
				out[2] = slope(columns[1][y + 1], columns[1][y - 1]);
			} else {
				out[1] = slope(base->getPoint({offset(pos.x, 1), pos.y}, true),
							   base->getPoint({offset(pos.x, -1), pos.y}, true));
				out[2] = slope(base->getPoint({pos.x, offset(pos.y, 1)}, true),
							   base->getPoint({pos.x, offset(pos.y, -1)}, true));
			}
			break;
		}
		case Op::Direction: {
			auto d = ravines::directionFor({v[0], v[1]});
			out = {d.x, d.y};
			break;
		}
		case Op::Gabor: {
			double f = double(p[0]) * (p[1] ? p[2] : 1.0);
			if (!safe(v[0] * f, v[1] * f)) {
				out.fill(NAN);
				break;
			}
			auto field = ravines::gaborField({v[0], v[1]}, {v[2], v[3]}, f,
											 worldNoise::mix(seed ^ (p[1] ? 0x3c6ef372fe94f82bULL : 0ULL)));
			out = {field.real, field.imag, field.realDx, field.realDy, field.imagDx, field.imagDy};
			break;
		}
		case Op::Profile: {
			auto r = ravines::shape({v[0], v[1], v[2], v[3], v[4], v[5]}, p[0], p[1] != 0);
			out = {r.height, r.gradX, r.gradY, r.ridge, r.phase};
			break;
		}
		case Op::EnhancedSlope:
			out = {v[0] + v[4] * v[2], v[1] + v[4] * v[3]};
			break;
		case Op::Crest: {
			const double x = v[0] * p[0] * 4, y = v[1] * p[0] * 4;
			if (!safe(std::ldexp(x, int(p[1])), std::ldexp(y, int(p[1])))) {
				out.fill(NAN);
				break;
			}
			double mask = ravines::smoothstep(0.25 * ravines::pi, 0.35 * ravines::pi, std::abs(v[2]));
			out = {mask * worldNoise::fractal(x, y, worldNoise::mix(seed ^ 0xbb67ae8584caa73bULL), int(p[1]),
											  2, 0.5),
				   mask};
			break;
		}
		case Op::Detail:
			out[0] = v[1] * v[0] + v[1] * p[0] * v[2] + v[1] * p[1] * v[0] * v[3];
			break;
		case Op::Compose:
			out = {float((v[0] + v[1]) * settings.amplitude), float(v[2]), v[1] * settings.amplitude};
			break;
		case Op::Fade:
			out[0] = std::clamp(2 * (v[0] - p[0]) / (p[1] - p[0]) - 1, -1.0, 1.0);
			break;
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
			erosion::advance(s, {v[11], v[12], {v[13], v[14]}}, cfg);
			out = saveState(s);
			break;
		}
		case Op::ErosionStack: {
			auto s = loadState(v);
			for (int i = 0; i < cfg.octaves; ++i) {
				if (!safe(v[11] * s.frequency, v[12] * s.frequency)) {
					out.fill(NAN);
					return;
				}
				erosion::advance(s, erosion::oriented({v[11], v[12]}, s, cfg, seed), cfg);
			}
			out = saveState(s);
			break;
		}
		case Op::ErosionEnd: {
			const double offset = erosion::lerp(p[0], -v[4], p[1]) * v[1];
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
				double inputs[16];
				for (int i = 0; i < node->layout.inputs; ++i)
					inputs[i] = rows[step.slots[i]][node->spec.ports[i]];
				node->compute(pos, inputs, out,
							  window && node->spec.inputs[0] == surfaceSource ? window : nullptr);
			} else if (window && step.source == surfaceSource) {
				out[0] = window->columns[1][window->y];
			} else {
				float sample[33]{};
				if (step.grenier)
					step.grenier->evaluate(pos, sample, &out[2]);
				else if (step.johansen)
					step.johansen->evaluate(pos, sample, &out[2]);
				else
					step.source->getPointData(pos, sample, true);
				out[0] = sample[0];
				out[1] = sample[1];
			}
		}
		const auto& last = rows[plan.size()];
		buffer[0] = float(last[0]);
		if (getOutputLayerMask())
			buffer[1] = float(last[1]);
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
		const int64_t x0 = int64_t(chunk.x) * (n - 1), y0 = int64_t(chunk.y) * (n - 1);
		if (x0 < INT32_MIN || y0 < INT32_MIN || x0 + n - 1 > INT32_MAX || y0 + n - 1 > INT32_MAX) {
			std::fill_n(buffer, size_t(n) * n * stride, NAN);
			return;
		}
		Window window;
		auto fillColumn = [&](int64_t x, std::vector<float>& column) {
			auto clamp = [](int64_t a) { return int32_t(std::clamp<int64_t>(a, INT32_MIN, INT32_MAX)); };
			column.resize(size_t(n) + 2);
			for (int y = -1; y <= n; ++y)
				column[y + 1] = surfaceSource->getPoint({clamp(x), clamp(y0 + y)}, true);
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
	uint32_t getOutputLayerMask() const override {
		return (spec.operation == Op::Pack || (spec.operation == Op::Compose && parents[2]))
				   ? settings.requestedLayers & HG_LAYER_RIDGE_MAP
				   : 0;
	}

  public:
	Component(Context ctx, const CommonSettings& common, const TerrainComponentSettings& op)
		: GeneratorImpl(ctx, common), spec(op) {
		check(size_t(op.operation) < std::size(layouts) && common.resolution >= 2 &&
			  std::isfinite(common.amplitude) && std::isfinite(common.scale) && common.scale > 0);
		layout = layouts[size_t(op.operation)];
		for (int i = 0; i < layout.inputs; ++i) {
			const auto input = op.inputs[i];
			if (!input) {
				check(i >= layout.required && op.ports[i] == 0);
				continue;
			}
			parents[i] = ctx->getGenerator(input);
			check(parents[i] != nullptr);
			auto* mod = dynamic_cast<Component*>(input);
			int count = mod												   ? mod->layout.outputs
						: dynamic_cast<GrenierGeneratorImpl*>(input)	   ? 4
						: dynamic_cast<ErosionFilterGeneratorImpl*>(input) ? 3
																		   : input->getOutputStride();
			check(op.ports[i] >= 0 && op.ports[i] < count);
			if (!mod && op.ports[i] == 1)
				check(input->outputLayerMask() & HG_LAYER_RIDGE_MAP);
		}
		prepare();
		Index index;
		compile(this, index);
		for (const auto& step : plan) {
			if (step.component && step.component->spec.operation == Op::Surface) {
				const auto& base = plan[step.slots[0] - 1];
				if (!base.component && !base.grenier && !base.johansen &&
					base.source->getOutputStride() == 1) {
					surfaceSource = base.source;
					break;
				}
			}
		}
	}
};
} // namespace

HG_API Generator createTerrainComponent(Context ctx, CommonSettings common, TerrainComponentSettings op) {
	if (!ctx)
		return nullptr;
	try {
		return ctx->registerGenerator(std::make_shared<Component>(ctx, common, op));
	} catch (const std::exception&) {
		return nullptr;
	}
}

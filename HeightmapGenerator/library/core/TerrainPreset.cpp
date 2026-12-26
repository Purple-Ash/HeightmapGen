#include "HeightmapGenAPI.h"
#include "Generators.h"
#include "Helpers.h"
#include "TerrainComponentLayout.h"
#include "TerrainMath.h"
#include <functional>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>

namespace {
using Json = nlohmann::ordered_json;
using std::string;

const Json& schema() {
	static const Json specs = Json::parse(
#include "TerrainPresetSchema.inc"
	);
	return specs;
}

void require(bool ok, const string& message) {
	if (!ok) throw std::invalid_argument(message);
}

template <class T, class F> T checked(char* error, int size, F action) noexcept {
	if (error && size > 0) *error = 0;
	try {
		return action();
	} catch (const std::exception& e) {
		if (error && size > 0) std::snprintf(error, size, "%s", e.what());
	} catch (...) {
		if (error && size > 0) std::snprintf(error, size, "Unknown preset error");
	}
	return T{};
}

// Largest chunk index, in either direction, whose samples stay inside 32-bit
// world coordinates. The margin covers warps, padding and neighbor lookups.
int chunkLimit(int resolution) {
	constexpr int margin = 16384;
	return (INT32_MAX - margin) / std::max(1, resolution - 1) - 2;
}

int integer(const Json& value, const string& name, int min = INT32_MIN, int max = INT32_MAX) {
	require(value.is_number() && value >= min && value <= max && std::trunc(value.get<double>()) == value.get<double>(),
		"Invalid integer: " + name);
	return value.get<int>();
}

// Scalars are evaluated once, before grid inspection and generator creation.
// Keep integers out of floating-point buffers, including during seed mixing.
Json scalar(const Json& value, const string& type) {
	if (type == "int") {
		require(value.is_number_integer() && (!value.is_number_unsigned() || value.get<uint64_t>() <= INT64_MAX),
			"Expected signed 64-bit scalar");
		return value.get<int64_t>();
	}
	require(type == "float" && value.is_number() && std::isfinite(value.get<float>()), "Expected finite float scalar");
	return value.get<double>();
}

Json absoluteScalar(const Json& value) {
	if (value.is_number_float()) return std::abs(value.get<double>());
	const int64_t x = value.get<int64_t>();
	require(x != INT64_MIN, "Absolute value exceeds signed 64-bit range");
	return std::abs(x);
}

Json calculate(const string& op, const Json& a, const Json& b) {
	if (a.is_number_float()) {
		double x = a.get<double>(), y = b.get<double>();
		if (op == "add") return scalar(x + y, "float");
		if (op == "subtract") return scalar(x - y, "float");
		if (op == "multiply") return scalar(x * y, "float");
		require(op == "divide" && y != 0, "Invalid float operation or zero divisor");
		return scalar(x / y, "float");
	}
	int64_t x = a.get<int64_t>(), y = b.get<int64_t>();
	// Unsigned intermediates give defined two's complement wrapping.
	if (op == "add") return int64_t(uint64_t(x) + uint64_t(y));
	if (op == "subtract") return int64_t(uint64_t(x) - uint64_t(y));
	if (op == "multiply") return int64_t(uint64_t(x) * uint64_t(y));
	if (op == "xor") return x ^ y;
	if (op == "and") return x & y;
	if (op == "or") return x | y;
	if (op == "shift_left" || op == "shift_right") {
		require(y >= 0 && y < 64, "Shift count must be between 0 and 63");
		return op == "shift_left" ? int64_t(uint64_t(x) << y) : x >> y;
	}
	require((op == "divide" || op == "remainder") && y != 0, "Invalid integer operation or zero divisor");
	if (x == INT64_MIN && y == -1) {
		require(op == "remainder", "Integer division overflow");
		return 0;
	}
	return op == "divide" ? x / y : x % y;
}

void resolveScalars(Json& graph) {
	std::map<string, Json*> nodes;
	std::map<std::pair<string, string>, Json> values;
	bool hasInput = false;
	for (auto& n : graph.at("nodes")) {
		const string id = n.at("id"), type = n.at("type");
		require(!id.empty() && nodes.emplace(id, &n).second && schema().contains(type),
			id + ": unknown type or duplicate id");
		if (type == "input" || type == "scalar_math") {
			require(graph.at("output") != id && n.value("inputs", Json::object()).empty()
						&& n.value("ports", Json::object()).empty(),
				id + ": expected scalar connections only");
		}
		if (type != "input") continue;
		require(!hasInput && n.at("fields").is_array(), "Use a single Input block");
		hasInput = true;
		for (const auto& f : n.at("fields")) {
			const string name = f.at("name"), kind = f.at("type");
			auto fallback = scalar(f.at("default"), kind);
			auto value = f.contains("value") ? scalar(f.at("value"), kind) : fallback;
			require(!name.empty() && values.try_emplace({id, name}, std::move(value)).second,
				"Invalid or duplicate input " + name);
		}
	}

	std::set<string> active, done;
	auto visit = [&](auto&& self, const string& id) -> void {
		if (done.count(id)) return;
		require(active.size() < 128 && active.insert(id).second, id + ": scalar cycle or excessive depth");
		auto& n = *nodes.at(id);
		const string type = n.at("type");
		const auto& defaults = schema().at(type).at("params");
		const bool math = type == "scalar_math";
		const string kind = n.value("dtype", "int");
		auto params = n.value("params", Json::object());
		auto links = n.value("scalars", Json::object());
		require(params.is_object() && links.is_object(), id + ": malformed parameters or scalar links");
		const bool absolute = math && params.value("operation", "add") == "absolute";
		require(!absolute || !links.contains("b"), id + ": absolute only accepts input a");
		for (const auto& [key, link] : links.items()) {
			const auto& def = defaults.at(key);
			require(def.is_number() && link.is_array() && link.size() == 2, id + ": invalid scalar " + key);
			const string parent = link.at(0), pin = link.at(1);
			require(nodes.count(parent), "Missing scalar node " + parent);
			self(self, parent);
			auto it = values.find({parent, pin});
			require(it != values.end()
						&& it->second.is_number_integer() == (math ? kind == "int" : def.is_number_integer()),
				id + ": wrong scalar type for " + key);
			params[key] = it->second;
		}
		if (math) {
			auto arg = [&](const char* key) { return scalar(params.value(key, defaults.at(key)), kind); };
			values[{id, "result"}] =
				absolute ? absoluteScalar(arg("a")) : calculate(params.value("operation", "add"), arg("a"), arg("b"));
			// Scalar nodes have no terrain sockets and never reach the factory.
			n["params"] = Json::object();
		} else if (!links.empty())
			n["params"] = std::move(params);
		active.erase(id);
		done.insert(id);
	};
	for (auto& [id, n] : nodes)
		if (n->contains("scalars") || n->at("type") == "scalar_math") visit(visit, id);
}

Json parse(const char* text) {
	require(text && *text, "Empty terrain preset");
	auto graph = Json::parse(text, [](int depth, auto, auto&) {
		require(depth < 64, "JSON nesting too deep");
		return true;
	});
	require(graph.is_object() && graph.contains("version") && graph.contains("nodes") && graph.at("nodes").is_array()
				&& graph.at("nodes").size() <= 2048 && graph.contains("output") && graph.at("output").is_string(),
		"Expected a saved terrain graph (not PNG export metadata)");
	integer(graph.at("version"), "version", 1, 2);
	resolveScalars(graph);
	return graph;
}

struct Wire {
	Generator handle = nullptr;
	int port = 0;
};

struct Node {
	string kind;
	Json params, links, ports;
	Generator handle = nullptr;
	bool scalarSeed = false; // the seed is wired from a scalar node
	bool visiting = false;
	bool needsRidge = false;
	bool chunk = false;
	bool blended = false;
};

// A chunk's last sample belongs to that chunk even when an adjacent chunk has
// a different erosion result. Never look up these inputs by global point.
class ChunkMath final : public GeneratorImpl {
	using Function = std::function<double(double, double, double)>;
	std::array<std::shared_ptr<GeneratorImpl>, 3> inputs;
	Function compute;

	static Function operation(const Node& n) {
		const auto& p = n.params;
		auto k = n.kind;
		if (k == "combine") {
			k = p.at("operation").get<string>();
			require(k == "add" || k == "multiply" || k == "mix", "Invalid combine operation");
			if (k == "mix") {
				const double factor = p.at("factor").get<float>();
				const bool mask = n.links.contains("mask");
				return [=](double a, double b, double m) {
					return terrainMath::lerp(a, b, std::clamp(mask ? m : factor, 0.0, 1.0));
				};
			}
		}
		if (k == "add") return [](double a, double b, double) { return a + b; };
		if (k == "subtract" || k == "difference") return [](double a, double b, double) { return a - b; };
		if (k == "multiply" || k == "product") return [](double a, double b, double) { return a * b; };
		if (k == "absolute") return [](double a, double, double) { return std::abs(a); };
		if (k == "power") {
			const double exponent = p.at("exponent").get<float>();
			return [=](double a, double, double) { return std::pow(a, exponent); };
		}
		if (k == "clamp") {
			const double lo = p.at("minimum").get<float>(), hi = p.at("maximum").get<float>();
			require(lo <= hi, "Invalid clamp range");
			return [=](double a, double, double) { return std::clamp(a, lo, hi); };
		}
		if (k == "smoothstep") {
			const double lo = p.at("low").get<float>(), hi = p.at("high").get<float>();
			require(lo < hi, "Invalid smoothstep range");
			return [=](double a, double, double) { return terrainMath::smoothstep(lo, hi, a); };
		}
		throw std::invalid_argument("Unknown chunk math operation");
	}

	// One small instruction per distinct node, one full buffer per distinct
	// input. Fan-out does not multiply simulations or allocate per-math-node grids.
	struct Step {
		const ChunkMath* math = nullptr;
		std::array<size_t, 3> args{};
		std::vector<float> samples;
		int stride = 1;
	};

	void generateChunkData(Vec2Int pos, float* buffer) override {
		const size_t count = size_t(settings.resolution) * settings.resolution;
		std::vector<Step> steps(1); // slot zero stands for an absent mask
		std::map<GeneratorImpl*, size_t> slots;
		auto append = [&](auto&& self, GeneratorImpl* gen) -> size_t {
			if (!gen) return 0;
			if (auto it = slots.find(gen); it != slots.end()) return it->second;
			Step step;
			if (auto math = dynamic_cast<ChunkMath*>(gen)) {
				step.math = math;
				for (size_t j = 0; j < step.args.size(); ++j)
					step.args[j] = self(self, math->inputs[j].get());
			} else {
				step.stride = gen->getOutputStride();
				step.samples.resize(count * step.stride);
				gen->getChunk(pos, step.samples.data(), true);
			}
			steps.push_back(std::move(step));
			return slots[gen] = steps.size() - 1;
		};
		append(append, this);
		std::vector<float> values(steps.size());
		for (size_t i = 0; i < count; ++i) {
			for (size_t j = 1; j < steps.size(); ++j) {
				const auto& s = steps[j];
				values[j] = s.math ? float(s.math->compute(values[s.args[0]], values[s.args[1]], values[s.args[2]]))
								   : s.samples[i * s.stride];
			}
			buffer[i] = values.back();
		}
	}

	float getHeight(Vec2Int pos) override {
		const auto chunk = pointToChunk(pos);
		const auto local = pos - chunk * (settings.resolution - 1);
		std::vector<float> pixels(size_t(settings.resolution) * settings.resolution);
		generateChunkData(chunk, pixels.data());
		return pixels[size_t(local.x) * settings.resolution + local.y];
	}

public:
	ChunkMath(Context ctx, CommonSettings common, const Node& n, std::array<Generator, 3> sources)
		: GeneratorImpl(ctx, common), compute(operation(n)) {
		for (size_t i = 0; i < inputs.size(); ++i)
			if (sources[i]) inputs[i] = ctx->getGenerator(sources[i]);
	}
};

class Builder {
	Context ctx;
	const char* modelDirectory;
	int resolution;
	bool ridge, cacheable;
	std::map<string, Node> nodes;
	std::map<std::pair<Generator, int>, Generator> selections;
	std::vector<string> order;

	void visit(const string& id, int depth) {
		auto& n = nodes.at(id);
		require(depth <= 128 && !n.visiting, id + ": cycle or excessive graph depth");
		if (n.handle || std::find(order.begin(), order.end(), id) != order.end()) return;
		n.visiting = true;
		n.chunk = schema().at(n.kind).at("chunk").get<bool>();
		n.blended = n.kind == "blender";
		for (const string& pin : schema().at(n.kind).at("required").get<std::vector<string>>())
			require(n.links.contains(pin), id + " needs input '" + pin + "'");
		if (n.kind == "grenier")
			require(n.links.contains("slope_x") == n.links.contains("slope_y"), id + ": connect both slopes");
		if (n.kind == "compose")
			require(n.links.contains("base") || n.links.contains("delta"), id + ": connect base or delta");
		for (const auto& [pin, source] : n.links.items()) {
			if (n.kind == "output" && pin == "ridge" && !ridge) continue;
			const auto key = source.get<string>();
			if (n.ports.value(pin, "") == "ridge") nodes.at(key).needsRidge = true;
			visit(key, depth + 1);
			const auto& parent = nodes.at(key);
			if (parent.chunk) {
				require(schema().at(n.kind).value("chunkMath", false)
							|| (n.kind == "output" && pin == "source" && !n.links.contains("ridge"))
							|| (n.kind == "blender" && !parent.blended),
					id + ": expected chunk math, a single Blender or height-only Output");
				n.chunk = true;
				n.blended |= parent.blended;
			}
		}
		n.visiting = false;
		order.push_back(id);
	}

	Wire edge(const Node& n, const string& pin) const {
		if (!n.links.contains(pin)) return {};
		const auto& parent = nodes.at(n.links.at(pin).get<string>());
		const auto& names = schema().at(parent.kind).at("outputs");
		const auto name = n.ports.value(pin, names.at(0).get<string>());
		return {parent.handle, int(std::find(names.begin(), names.end(), name) - names.begin())};
	}

	Generator select(Wire wire) {
		if (!wire.port) return wire.handle;
		auto& result = selections[{wire.handle, wire.port}];
		if (!result) {
			TerrainComponentSettings op{TerrainOp::Select};
			op.inputs[0] = wire.handle;
			op.ports[0] = wire.port;
			result = createTerrainComponent(ctx, {0, 1, 1, resolution, false}, op);
			require(result != nullptr, "Invalid selected output socket");
		}
		return result;
	}

	bool showsRidge(const Node& n) const { return n.kind == "output" && ridge && n.links.contains("ridge"); }

	bool passthrough(const Node& n) const {
		return n.kind == "output" && !showsRidge(n) && (!n.ports.contains("source") || n.chunk);
	}

	Generator input(const Node& n, const string& pin) { return select(edge(n, pin)); }

	Generator create(const Node& n, const CommonSettings& c) {
		if (passthrough(n)) return input(n, "source");
		const auto& spec = schema().at(n.kind);
		if (n.chunk && spec.value("chunkMath", false)) return chunkMath(n, c);
		if (n.kind == "output" || spec.at("op") >= 0) return component(n, c);
		const auto factory = factories().find(n.kind);
		require(factory != factories().end(), "Unsupported node type " + n.kind);
		return (this->*factory->second)(n, c);
	}

	Generator chunkMath(const Node& n, const CommonSettings& c) {
		std::array<Generator, 3> sources{};
		size_t index = 0;
		for (const auto& pin : schema().at(n.kind).at("inputs"))
			sources.at(index++) = input(n, pin.get<string>());
		return ctx->registerGenerator(std::make_shared<ChunkMath>(ctx, c, n, sources));
	}

	Generator component(const Node& n, const CommonSettings& c) {
		const auto& spec = schema().at(n.kind);
		TerrainComponentSettings op{};
		if (n.kind == "output")
			op.operation = showsRidge(n) ? TerrainOp::Pack : TerrainOp::Select;
		else
			op.operation = TerrainOp(spec.at("op").get<int>());
		const auto& layout = terrainComponent::layouts[size_t(op.operation)];

		// Sockets are wired by position. An Output without a ridge only uses its first pin.
		for (int i = 0; i < layout.inputs; ++i) {
			auto wire = edge(n, spec.at("inputs").at(i).get<string>());
			if (op.operation == TerrainOp::Surface && wire.port) wire = {select(wire), 0};
			op.inputs[i] = wire.handle;
			op.ports[i] = wire.port;
		}
		for (const auto& [name, value] : n.params.items()) {
			if (terrainComponent::isCommonSetting(name)) continue;
			const int slot = terrainComponent::parameterSlot(layout, name);
			require(slot >= 0, "No component parameter " + name);
			op.parameters[slot] = value.is_boolean() ? float(value.get<bool>()) : value.get<float>();
		}
		return createTerrainComponent(ctx, c, op);
	}

	// Legacy noise ignores a seed typed into the preset, because saved terrain
	// was made with the fixed permutation. Only a seed wired from a scalar node
	// changes it.
	Generator legacyPerlin(const Node& n, const CommonSettings& c) {
		return ctx->registerGenerator(std::make_shared<PerlinGeneratorImpl>(ctx, c, n.scalarSeed));
	}

	Generator legacyBrownian(const Node& n, const CommonSettings& c) {
		return ctx->registerGenerator(std::make_shared<BrownianPerlinGeneratorImpl>(ctx, c, n.scalarSeed));
	}

	Generator whiteNoise(const Node&, const CommonSettings& c) { return createWhiteNoiseGenerator(ctx, c); }
	Generator voronoi(const Node&, const CommonSettings& c) { return createVoronoiGenerator(ctx, c); }

	Generator worldAxis(const Node& n, const CommonSettings& c) {
		return createCoordinateAxisGenerator(ctx, c, {int(n.kind == "world_y")});
	}

	Generator scalarNoise(const Node& n, const CommonSettings& c) {
		const auto& p = n.params;
		return createScalarNoiseGenerator(
			ctx, c, {p.at("octaves"), p.at("lacunarity"), p.at("persistence"), p.at("signed")});
	}

	Generator musgrave(const Node& n, const CommonSettings& c) {
		const auto& p = n.params;
		return createMusgraveGenerator(ctx, c,
			{p.at("octaves"), p.at("lacunarity"), p.at("hurst"), p.at("offset"), p.at("gain"), p.at("distortion"),
				input(n, "warp_x"), input(n, "warp_y")});
	}

	Generator domainWarp(const Node& n, const CommonSettings& c) {
		return createDomainWarpGenerator(ctx, c,
			{input(n, "source"), input(n, "warp_x"), input(n, "warp_y"), n.params.at("strength_x"),
				n.params.at("strength_y")});
	}

	Generator gradient(const Node& n, const CommonSettings& c) {
		return createGradientGenerator(ctx, c, {input(n, "source"), int(n.kind == "gradient_y"), n.params.at("step")});
	}

	Generator blur(const Node& n, const CommonSettings& c) {
		return createBlurGenerator(ctx, c, {input(n, "source"), n.params.at("passes")});
	}

	Generator constant(const Node& n, const CommonSettings& c) {
		return createConstantGenerator(ctx, c, {n.params.at("value")});
	}

	Generator subtract(const Node& n, const CommonSettings& c) {
		return createSubtractGenerator(ctx, c, {input(n, "first"), input(n, "second")});
	}

	Generator multiply(const Node& n, const CommonSettings& c) {
		return createMultiplyGenerator(ctx, c, {input(n, "first"), input(n, "second")});
	}

	Generator combine(const Node& n, const CommonSettings& c) {
		const auto name = n.params.at("operation").get<string>();
		require(name == "add" || name == "multiply" || name == "mix", "Invalid combine operation");
		const int operation = name == "add" ? 0 : name == "multiply" ? 1 : 2; // CombineSettings::operation
		return createCombineGenerator(
			ctx, c, {input(n, "first"), input(n, "second"), input(n, "mask"), operation, n.params.at("factor")});
	}

	Generator grenier(const Node& n, const CommonSettings& c) {
		const auto& p = n.params;
		return createGrenierGenerator(ctx, c,
			{input(n, "source"), input(n, "slope_x"), input(n, "slope_y"), input(n, "amplitude_mask"),
				p.at("frequency"), p.at("ravine_amplitude"), p.at("second_frequency_ratio"),
				p.at("second_amplitude_ratio"), p.at("rounding"), p.at("crest_amplitude"), p.at("crest_octaves"),
				p.at("second_level"), p.at("radial_attenuation"), p.at("blur_passes"), p.at("kernel_density"),
				p.at("crest_frequency_ratio")});
	}

	Generator erosionFilter(const Node& n, const CommonSettings& c) {
		ErosionFilterSettings filter{};
		filter.baseGeneratorImpl = input(n, "source");
		filter.erosionScale = n.params.at("erosion_scale");
		filter.strength = n.params.at("strength");
		filter.octaves = n.params.at("octaves");
		return createErosionFilterGenerator(ctx, c, filter);
	}

	Generator blender(const Node& n, const CommonSettings& c) {
		const int r = integer(n.params.at("blending_radius"), "blending_radius", 1, resolution / 2);
		const int d = integer(n.params.at("edge_sampling_radius"), "edge_sampling_radius", 1, resolution);
		return createBlenderGenerator(ctx, c, {r, d, input(n, "source")});
	}

	Generator hydraulicErosion(const Node& n, const CommonSettings& c) {
		const auto& p = n.params;
		HydraulicErosionSettings s{};
		s.baseGeneratorImpl = input(n, "source");
		require(s.baseGeneratorImpl->heightAmplitude() > 0, "Hydraulic source amplitude must be positive");
		s.seed = integer(p.at("seed"), "seed");
		s.erosionRadius = integer(p.at("erosion_radius"), "erosion_radius", 1, 256);
		s.padding = integer(p.at("padding"), "padding", 0, 4096);
		const int side = resolution + 2 * s.padding - 1;
		s.numIterations = integer(p.at("iterations"), "iterations", 0, INT32_MAX / (side * side));
		s.maxDropletLifetime = integer(p.at("max_droplet_lifetime"), "max_droplet_lifetime", 1, 100000);
		s.inertia = p.at("inertia");
		s.sedimentCapacityFactor = p.at("sediment_capacity_factor");
		s.minSedimentCapacity = p.at("min_sediment_capacity");
		s.erodeSpeed = p.at("erode_speed");
		s.depositSpeed = p.at("deposit_speed");
		s.evaporateSpeed = p.at("evaporate_speed");
		s.gravity = p.at("gravity");
		s.initialSpeed = p.at("initial_speed");
		s.initialWaterVolume = p.at("initial_water_volume");
		for (float v : {s.inertia, s.erodeSpeed, s.depositSpeed, s.evaporateSpeed})
			require(v >= 0 && v <= 1, "Hydraulic rates must be between 0 and 1");
		for (float v :
			{s.sedimentCapacityFactor, s.minSedimentCapacity, s.gravity, s.initialSpeed, s.initialWaterVolume})
			require(v >= 0, "Hydraulic parameters must be nonnegative");
		return createHydraulicErosionGenerator(ctx, c, s);
	}

	// Presets name a file inside the model directory, never a path. Returns UTF-8.
	string modelPath(const Node& n) const {
		namespace fs = std::filesystem;
		const auto file = n.params.at("model").get<string>();
		require(modelDirectory && *modelDirectory && !file.empty() && file.find_first_of("/\\:") == string::npos
					&& file.find('\0') == string::npos && pathFromUtf8(file).extension() == ".onnx",
			"Choose a .onnx filename in StreamingAssets");
		const auto path = pathFromUtf8(modelDirectory) / pathFromUtf8(file);
		require(fs::is_regular_file(path), "Missing model in StreamingAssets: " + file);
		const auto bytes = path.u8string();
		return string(bytes.begin(), bytes.end());
	}

	// Model generators are built directly, so that the preset error keeps the
	// reason a model was rejected.
	Generator bp(const Node& n, const CommonSettings& c) {
		const auto path = modelPath(n);
		return ctx->registerGenerator(std::make_shared<BPGeneratorImpl>(ctx, c, BPGeneratorSettings{path.c_str()}));
	}

	Generator modelErosion(const Node& n, const CommonSettings& c) {
		const auto path = modelPath(n);
		return ctx->registerGenerator(std::make_shared<ModelErosionGeneratorImpl>(
			ctx, c, ModelErosionSettings{input(n, "source"), path.c_str()}));
	}

	// Every node type that is not a component. Those are listed in terrainComponent::layouts.
	using Factory = Generator (Builder::*)(const Node&, const CommonSettings&);
	static const std::map<string, Factory>& factories() {
		static const std::map<string, Factory> table{
			{"world_x", &Builder::worldAxis},
			{"world_y", &Builder::worldAxis},
			{"noise", &Builder::scalarNoise},
			{"musgrave", &Builder::musgrave},
			{"legacy_perlin", &Builder::legacyPerlin},
			{"legacy_brownian", &Builder::legacyBrownian},
			{"voronoi", &Builder::voronoi},
			{"white_noise", &Builder::whiteNoise},
			{"domain_warp", &Builder::domainWarp},
			{"gradient_x", &Builder::gradient},
			{"gradient_y", &Builder::gradient},
			{"blur", &Builder::blur},
			{"erosion_filter", &Builder::erosionFilter},
			{"grenier", &Builder::grenier},
			{"combine", &Builder::combine},
			{"constant", &Builder::constant},
			{"subtract", &Builder::subtract},
			{"multiply", &Builder::multiply},
			{"hydraulic_erosion", &Builder::hydraulicErosion},
			{"model_erosion", &Builder::modelErosion},
			{"bp", &Builder::bp},
			{"blender", &Builder::blender},
		};
		return table;
	}

public:
	Builder(Context ctx, const char* dir, int r, bool ridge, bool cacheable)
		: ctx(ctx), modelDirectory(dir), resolution(r), ridge(ridge), cacheable(cacheable) {}

	Generator build(const Json& graph) {
		require(ctx && resolution >= 2 && resolution <= 4096, "Invalid preset context or resolution");
		const auto output = graph.at("output").get<string>();
		for (const auto& data : graph.at("nodes")) {
			const string id = data.at("id"), k = data.at("type");
			require(!id.empty() && schema().contains(k) && !nodes.count(id), id + ": unknown type or duplicate id");
			const auto& spec = schema().at(k);
			require(graph.at("version") == 2 || !spec.at("chunk").get<bool>(), id + ": chunk nodes require version 2");
			auto& n = nodes[id];
			n.kind = k;
			n.scalarSeed = data.contains("scalars") && data.at("scalars").contains("seed");
			n.links = data.value("inputs", Json::object());
			n.ports = data.value("ports", Json::object());
			n.params = spec.at("params");
			const auto params = data.value("params", Json::object());
			require(n.links.is_object() && n.ports.is_object() && params.is_object(), id + ": malformed node");
			for (const auto& [key, val] : params.items()) {
				const auto label = id + "." + key;
				require(n.params.contains(key), "Unknown parameter " + label);
				auto& def = n.params.at(key);
				if (key == "seed" && k != "hydraulic_erosion")
					require(val.is_number_integer(), "Invalid seed: " + label);
				else if (def.is_number_integer())
					integer(val, label);
				else if (def.is_number_float())
					require(val.is_number() && std::isfinite(val.get<float>()), "Invalid number: " + label);
				else
					require(def.type() == val.type(), "Invalid type: " + label);
				def = val;
			}
		}
		require(nodes.count(output), "Unknown graph output");
		for (const auto& [id, n] : nodes) {
			const auto& allowed = schema().at(n.kind).at("inputs");
			for (const auto& [pin, wire] : n.links.items()) {
				require(std::find(allowed.begin(), allowed.end(), pin) != allowed.end() && wire.is_string()
							&& nodes.count(wire.get<string>()),
					id + ": invalid input " + pin);
				const auto& parent = nodes.at(wire.get<string>());
				const auto& spec = schema().at(parent.kind);
				const auto& names = spec.at("outputs");
				require(!names.empty()
							&& (!n.ports.contains(pin)
								|| std::find(names.begin(), names.end(), n.ports.at(pin)) != names.end()),
					id + ": invalid socket " + pin);
			}
			for (const auto& [pin, port] : n.ports.items())
				require(n.links.contains(pin) && port.is_string(), id + ": disconnected socket " + pin);
		}
		visit(output, 0);
		const auto& last = nodes.at(output);
		const auto root = passthrough(last) ? last.links.at("source").get<string>() : output;
		for (const auto& id : order) {
			auto& n = nodes.at(id);
			const auto& p = n.params;
			CommonSettings common{p.value("seed", uint64_t{}), p.value("scale", 1.f), p.value("amplitude", 1.f),
				resolution, cacheable && id == root, (ridge || n.needsRidge) ? HG_LAYER_RIDGE_MAP : 0u};
			try {
				n.handle = create(n, common);
				require(n.handle != nullptr, "Generator rejected settings or sockets");
			} catch (const std::exception& e) {
				throw std::invalid_argument(id + " (" + n.kind + "): " + e.what());
			}
		}
		return last.handle;
	}
};
} // namespace

HG_API bool readTerrainPresetGrid(const char* text, TerrainPresetGrid* grid, char* error, int32_t capacity) {
	return checked<bool>(error, capacity, [&] {
		require(grid, "Missing grid output");
		const auto graph = parse(text);
		auto e = graph.value("export", Json::object());
		require(e.is_object(), "Invalid export settings");
		auto field = [&](const char* key, int fallback, int lo, int hi) {
			return e.contains(key) ? integer(e.at(key), key, lo, hi) : fallback;
		};
		const int r = field("resolution", 127, 2, 4096);
		const int maxOffset = chunkLimit(r);
		*grid = {r, field("chunks_x", 2, 1, 100000), field("chunks_y", 2, 1, 100000),
			field("start_x", 0, -maxOffset, maxOffset), field("start_y", 0, -maxOffset, maxOffset),
			int(e.value("ridge", false))};
		// Math may follow Blender. Inspect the active height branches only.
		std::map<string, const Json*> nodes;
		for (const auto& node : graph.at("nodes"))
			nodes.emplace(node.at("id").get<string>(), &node);
		std::vector<string> pending{graph.at("output").get<string>()};
		std::set<string> seen;
		while (!pending.empty()) {
			auto id = pending.back();
			pending.pop_back();
			if (!seen.insert(id).second) continue;
			const auto& node = *nodes.at(id);
			if (node.at("type") == "blender") {
				const auto p = node.value("params", Json::object());
				const auto& defaults = schema().at("blender").at("params");
				const int radius = p.value("blending_radius", defaults.at("blending_radius").get<int>());
				const int depth = p.value("edge_sampling_radius", defaults.at("edge_sampling_radius").get<int>());
				if (grid->blendRadius && (grid->blendRadius != radius || grid->samplingRadius != depth)) {
					grid->blendRadius =
						HG_MIXED_BLEND_RADII; // Interactive preview is valid, study policy is inconsistent.
					break;
				}
				grid->blendRadius = radius;
				grid->samplingRadius = depth;
			} else if (node.at("type") == "output") {
				pending.push_back(node.at("inputs").at("source").get<string>());
			} else if (node.contains("inputs")) {
				for (const auto& source : node.at("inputs"))
					pending.push_back(source.get<string>());
			}
		}
		require(int64_t(grid->chunksX) * grid->chunksY * r * r <= 100000000 && grid->startX + grid->chunksX <= maxOffset
					&& grid->startY + grid->chunksY <= maxOffset,
			"Preset grid too large or outside world bounds");
		return true;
	});
}

HG_API Generator createTerrainPreset(Context ctx, const char* text, const char* directory, int32_t resolution,
	bool ridge, bool cacheable, char* error, int32_t capacity) {
	return checked<Generator>(
		error, capacity, [&] { return Builder(ctx, directory, resolution, ridge, cacheable).build(parse(text)); });
}

HG_API bool readTerrainPresetChunk(
	Generator output, int32_t x, int32_t y, float* buffer, int32_t length, char* error, int32_t capacity) {
	return checked<bool>(error, capacity, [&] {
		require(output && buffer, "Missing preset or buffer");
		const auto r = output->getSettings().resolution;
		require(int64_t(r) * r * output->getOutputStride() == length, "Incorrect preset buffer length");
		const int limit = chunkLimit(r);
		require(x >= -limit && x <= limit && y >= -limit && y <= limit, "Coordinates outside world bounds");
		output->getChunk({x, y}, buffer);
		require(std::all_of(buffer, buffer + length, [](float v) { return std::isfinite(v); }),
			"Generator returned non-finite terrain data. A power node returns it for a negative height with a "
			"fractional exponent, or for zero with a negative one");
		return true;
	});
}

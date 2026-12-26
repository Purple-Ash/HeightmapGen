#include "HeightmapGenAPI.h"
#include <gtest/gtest.h>
#include <array>
#include <string>

namespace {
class PresetTest : public testing::Test {
protected:
	Context ctx = createContext(2);
	char error[1024]{};
	Generator load(const char* json, int r = 3) {
		return createTerrainPreset(ctx, json, ".", r, false, true, error, sizeof(error));
	}
	void TearDown() override { destroyContext(ctx); }
};

TEST_F(PresetTest, GridAndHydraulicBlendMatchExistingFactories) {
	constexpr auto graph = R"({"version":2, "nodes":[
		{"id":"source","type":"noise","params":{"seed":42}},
		{"id":"erosion","type":"hydraulic_erosion","inputs":{"source":"source"}},
		{"id":"blend","type":"blender","inputs":{"source":"erosion"}},
		{"id":"out","type":"output","inputs":{"source":"blend"},"ports":{"source":"height"}}],
		"output":"out","export":{"resolution":17,"chunks_x":3,"chunks_y":1,"start_x":-3,"start_y":7}})";
	TerrainPresetGrid grid{};
	ASSERT_TRUE(readTerrainPresetGrid(graph, &grid, error, sizeof(error))) << error;
	EXPECT_EQ(grid.startX, -3);
	EXPECT_EQ(grid.startY, 7);
	EXPECT_EQ(grid.chunksX, 3);
	EXPECT_EQ(grid.chunksY, 1);
	EXPECT_EQ(grid.blendRadius, 3);
	EXPECT_EQ(grid.samplingRadius, 2);
	Generator actual = load(graph, grid.resolution);
	ASSERT_NE(actual, nullptr) << error;
	CommonSettings settings{42, 0.025f, 1, 17, false};
	HydraulicErosionSettings s{};
	s.numIterations = 10;
	s.baseGeneratorImpl = createScalarNoiseGenerator(ctx, settings, {});
	Generator eroded = createHydraulicErosionGenerator(ctx, settings, s);
	Generator expected = createBlenderGenerator(ctx, settings, {3, 2, eroded});
	ASSERT_NE(expected, nullptr);
	std::array<float, 17 * 17> a{}, b{};
	requestChunk(actual, -3, 7);
	ASSERT_FALSE(readTerrainPresetChunk(actual, -3, 7, a.data(), 3, error, sizeof(error)));
	ASSERT_TRUE(readTerrainPresetChunk(actual, -3, 7, a.data(), int(a.size()), error, sizeof(error))) << error;
	getChunk(expected, -3, 7, b.data());
	EXPECT_EQ(a, b);
	destroyGenerator(actual);
}

TEST_F(PresetTest, ModelErosionAndBpUseActualOnnxRuntime) {
	constexpr auto erosion = R"({"version":2,"nodes":[
		{"id":"base","type":"constant","params":{"value":0.625}},
		{"id":"model","type":"model_erosion","inputs":{"source":"base"},"params":{"model":"identity.onnx"}}],
		"output":"model"})";
	auto gen = load(erosion);
	ASSERT_NE(gen, nullptr) << error;
	float values[9]{};
	ASSERT_TRUE(readTerrainPresetChunk(gen, 1, -3, values, 9, error, sizeof(error))) << error;
	for (float v : values)
		EXPECT_EQ(v, 0.625f);
	EXPECT_FALSE(load(erosion, 5));
	EXPECT_NE(std::string(error).find("resolution"), std::string::npos);
	constexpr auto bp = R"({"version":2,"nodes":[
		{"id":"ai","type":"bp","params":{"model":"identity.onnx","seed":1099511627777}},
		{"id":"blend","type":"blender","inputs":{"source":"ai"},"params":{"blending_radius":1,"edge_sampling_radius":1}}],
		"output":"blend"})";
	auto model = load(bp);
	ASSERT_NE(model, nullptr) << error;
	float right[9]{};
	ASSERT_TRUE(readTerrainPresetChunk(model, 0, 0, values, 9, error, sizeof(error))) << error;
	ASSERT_TRUE(readTerrainPresetChunk(model, 1, 0, right, 9, error, sizeof(error))) << error;
	for (int i = 0; i < 3; ++i)
		EXPECT_NEAR(values[6 + i], right[i], 1e-6f);
}

TEST_F(PresetTest, MathPreservesChunkBordersAndBlendPolicy) {
	constexpr auto graph = R"({"version":2, "nodes":[
		{"id":"source","type":"noise"},
		{"id":"erosion","type":"hydraulic_erosion","inputs":{"source":"source"},"params":{"iterations":1,"padding":2}},
		{"id":"blend","type":"blender","inputs":{"source":"erosion"}},
		{"id":"delta","type":"subtract","inputs":{"first":"source","second":"blend"}},
		{"id":"mag","type":"absolute","inputs":{"value":"delta"}},
		{"id":"out","type":"output","inputs":{"source":"mag"},"ports":{"source":"value"}}],
		"output":"out","export":{"resolution":17}})";
	TerrainPresetGrid grid{};
	ASSERT_TRUE(readTerrainPresetGrid(graph, &grid, error, sizeof(error))) << error;
	EXPECT_EQ(grid.blendRadius, 3);
	EXPECT_EQ(grid.samplingRadius, 2);
	auto gen = load(graph, 17);
	ASSERT_NE(gen, nullptr) << error;
	std::array<float, 17 * 17> left{}, right{};
	requestChunk(gen, -1, 0);
	requestChunk(gen, 0, 0);
	ASSERT_TRUE(readTerrainPresetChunk(gen, 0, 0, right.data(), int(right.size()), error, sizeof(error))) << error;
	ASSERT_TRUE(readTerrainPresetChunk(gen, -1, 0, left.data(), int(left.size()), error, sizeof(error))) << error;
	for (int i = 0; i < 17; ++i)
		EXPECT_NEAR(left[16 * 17 + i], right[i], 1e-6f);
	std::string bad(graph);
	bad.replace(bad.find("absolute"), 8, "gradient_x");
	bad.replace(bad.find(R"("value":"delta")"), 7, R"("source")");
	bad.replace(bad.find(R"("source":"value")"), 16, R"("source":"height")");
	EXPECT_FALSE(load(bad.c_str(), 17));
	EXPECT_NE(std::string(error).find("chunk math"), std::string::npos);
}

TEST_F(PresetTest, ScalarInputsResolveBeforeBuildingTheGridAndGenerators) {
	constexpr auto graph = R"({"version":2, "nodes":[
		{"id":"source","type":"noise","scalars":{"seed":["mix","result"],"scale":["in","scale"]}},
		{"id":"blend","type":"blender","scalars":{"blending_radius":["in","radius"]},"inputs":{"source":"source"}},
		{"id":"mix","type":"scalar_math","params":{"operation":"shift_left","b":35},"scalars":{"a":["in","Seed"]}},
		{"id":"in","type":"input","fields":[{"name":"Seed","type":"int","default":42,"value":7},
			{"name":"scale","type":"float","default":0.07},{"name":"radius","type":"int","default":2}]}],
		"output":"blend","export":{"resolution":17}})";
	TerrainPresetGrid grid{};
	ASSERT_TRUE(readTerrainPresetGrid(graph, &grid, error, sizeof(error))) << error;
	EXPECT_EQ(grid.blendRadius, 2);
	auto actual = load(graph, 17);
	ASSERT_NE(actual, nullptr) << error;
	CommonSettings settings{7ULL << 35, .07f, 1, 17, false};
	auto base = createScalarNoiseGenerator(ctx, settings, {});
	auto expected = createBlenderGenerator(ctx, settings, {2, 2, base});
	std::array<float, 17 * 17> a{}, b{};
	getChunk(actual, 1, -1, a.data());
	getChunk(expected, 1, -1, b.data());
	EXPECT_EQ(a, b);
	for (const char* invalid : {R"(["in","scale"])", R"(["mix","result"])", R"(["source","height"])"}) {
		std::string bad(graph);
		const std::string from = R"(["in","Seed"])";
		bad.replace(bad.find(from), from.size(), invalid);
		EXPECT_FALSE(load(bad.c_str(), 17));
	}
}

TEST_F(PresetTest, AbsoluteScalarsPreserveIntegerPrecisionAndRejectOverflow) {
	const char* graph = R"({"version":1,"nodes":[
		{"id":"seed","type":"scalar_math","params":{"operation":"absolute","a":-9007199254740993}},
		{"id":"gain","type":"scalar_math","dtype":"float","params":{"operation":"absolute","a":-0.75}},
		{"id":"n","type":"noise","scalars":{"seed":["seed","result"],"amplitude":["gain","result"]}}],
		"output":"n"})";
	auto actual = load(graph);
	ASSERT_NE(actual, nullptr) << error;
	auto expected = load(R"({"version":1,"nodes":[{"id":"n","type":"noise",
		"params":{"seed":9007199254740993,"amplitude":0.75}}],"output":"n"})");
	ASSERT_NE(expected, nullptr) << error;
	std::array<float, 9> a{}, b{};
	getChunk(actual, 2, -1, a.data());
	getChunk(expected, 2, -1, b.data());
	EXPECT_EQ(a, b);
	std::string overflow(graph);
	const std::string value = "-9007199254740993";
	overflow.replace(overflow.find(value), value.size(), "-9223372036854775808");
	EXPECT_FALSE(load(overflow.c_str()));
	EXPECT_NE(std::string(error).find("Absolute value"), std::string::npos);
}

TEST_F(PresetTest, RejectsInvalidGraphsWithoutAHandle) {
	for (auto graph :
		{R"({"image":"terrain.png"})",
			R"({"version":1,"output":"a","nodes":[{"id":"a","type":"gradient_x","inputs":{"source":"a"}}]})",
			R"({"version":1,"output":"a","nodes":[{"id":"a","type":"noise","params":{"unknown":12}}]})",
			R"({"version":2,"output":"a","nodes":[{"id":"a","type":"bp","params":{"model":"../identity.onnx"}}]})",
			R"({"version":2,"output":"a","nodes":[{"id":"a","type":"gradient_x","inputs":{"source":"b"}},{"id":"b","type":"bp"}]})"}) {
		EXPECT_FALSE(load(graph));
		EXPECT_NE(error[0], '\0');
	}
}

TEST_F(PresetTest, NonFiniteTerrainErrorMentionsPower) {
	auto gen = load(R"({"version":2,"output":"p","nodes":[
		{"id":"n","type":"constant","params":{"value":-0.5}},
		{"id":"p","type":"power","params":{"exponent":1.5},"inputs":{"value":"n"}}]})");
	ASSERT_NE(gen, nullptr) << error;
	float values[9]{};
	EXPECT_FALSE(readTerrainPresetChunk(gen, 0, 0, values, 9, error, sizeof(error)));
	EXPECT_NE(std::string(error).find("power"), std::string::npos);
}

// The example in docs/terrain-preset-format.md.
TEST_F(PresetTest, DocumentedExampleLoads) {
	constexpr auto graph = R"({
		"version": 2,
		"nodes": [
			{"id": "in", "type": "input", "fields": [{"name": "Seed", "type": "int", "default": 42}]},
			{"id": "base", "type": "noise", "params": {"scale": 0.02}, "scalars": {"seed": ["in", "Seed"]}},
			{"id": "ravines", "type": "grenier", "params": {"ravine_amplitude": 0.1}, "inputs": {"source": "base"}},
			{"id": "out", "type": "output",
				"inputs": {"source": "ravines", "ridge": "ravines"},
				"ports": {"source": "height", "ridge": "ridge"}}
		],
		"output": "out",
		"export": {"resolution": 129, "chunks_x": 2, "chunks_y": 2, "start_x": 0, "start_y": 0, "ridge": true}
	})";
	TerrainPresetGrid grid{};
	ASSERT_TRUE(readTerrainPresetGrid(graph, &grid, error, sizeof(error))) << error;
	EXPECT_EQ(grid.resolution, 129);
	auto gen = createTerrainPreset(ctx, graph, "", 17, true, true, error, sizeof(error));
	ASSERT_NE(gen, nullptr) << error;
	EXPECT_EQ(getOutputStride(gen), 2);
	std::array<float, 17 * 17 * 2> values{};
	EXPECT_TRUE(readTerrainPresetChunk(gen, 1, 0, values.data(), int(values.size()), error, sizeof(error))) << error;
}
} // namespace

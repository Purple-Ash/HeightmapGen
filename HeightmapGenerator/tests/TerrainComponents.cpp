#include "HeightmapGenAPI.h"
#include "../library/core/TerrainComponentLayout.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {
class TerrainComponents : public testing::Test {
protected:
	Context ctx = createContext(2);
	CommonSettings common{22, 0.02f, 1, 17, false, HG_LAYER_RIDGE_MAP};
	void TearDown() override { destroyContext(ctx); }
};

TEST_F(TerrainComponents, ScalarRoutingSurvivesParentReleaseAndChunkOrder) {
	auto noise = createScalarNoiseGenerator(ctx, common, {});
	TerrainComponentSettings surface{TerrainOp::Surface, {noise}};
	auto slopes = createTerrainComponent(ctx, common, surface);
	ASSERT_NE(slopes, nullptr);
	TerrainComponentSettings pack{TerrainOp::Pack, {slopes, slopes}, {2, 1}};
	common.cacheable = true;
	auto result = createTerrainComponent(ctx, common, pack);
	ASSERT_NE(result, nullptr);
	ASSERT_EQ(getOutputStride(result), 2);
	std::array<float, 17 * 17 * 2> expected{}, actual{};
	for (int x = 0; x < 17; ++x)
		for (int y = 0; y < 17; ++y) {
			const int i = 2 * (x * 17 + y);
			float value[2];
			getPointData(slopes, x - 16, y, value);
			EXPECT_EQ(value[0], getPoint(noise, x - 16, y));
			expected[i] =
				float((double(getPoint(noise, x - 16, y + 1)) - getPoint(noise, x - 16, y - 1)) / 2 / common.scale);
			expected[i + 1] =
				float((double(getPoint(noise, x - 15, y)) - getPoint(noise, x - 17, y)) / 2 / common.scale);
		}
	destroyGenerator(noise);
	destroyGenerator(slopes);
	requestChunk(result, 0, 0);
	getChunk(result, -1, 0, actual.data());
	EXPECT_EQ(expected, actual);
}

TEST_F(TerrainComponents, RejectsInvalidEdgesAndParameters) {
	TerrainComponentSettings settings{TerrainOp::Select};
	EXPECT_EQ(createTerrainComponent(ctx, common, settings), nullptr);
	settings.inputs[0] = createConstantGenerator(ctx, common, {0.4f});
	settings.ports[0] = 1;
	EXPECT_EQ(createTerrainComponent(ctx, common, settings), nullptr);
	settings.ports[0] = 0;
	settings.operation = TerrainOp::Clamp;
	settings.parameters[0] = 1;
	EXPECT_EQ(createTerrainComponent(ctx, common, settings), nullptr);
	settings.parameters[0] = NAN;
	EXPECT_EQ(createTerrainComponent(ctx, common, settings), nullptr);
	settings.operation = TerrainOp(-1);
	EXPECT_EQ(createTerrainComponent(ctx, common, settings), nullptr);
}

// The C++ table and the preset schema describe the same components.
TEST(TerrainComponentLayout, MatchesPresetSchema) {
	using namespace terrainComponent;
	const auto schema = nlohmann::ordered_json::parse(
#include "../library/core/TerrainPresetSchema.inc"
	);
	std::set<int> seen;
	for (const auto& [kind, spec] : schema.items()) {
		SCOPED_TRACE(kind);
		const int op = spec.at("op");
		if (op < 0) continue;
		ASSERT_LT(size_t(op), std::size(layouts));
		EXPECT_TRUE(seen.insert(op).second);
		const auto& layout = layouts[op];
		const auto inputs = spec.at("inputs").get<std::vector<std::string>>();
		const auto required = spec.at("required").get<std::vector<std::string>>();
		EXPECT_EQ(int(inputs.size()), layout.inputs);
		EXPECT_EQ(int(spec.at("outputs").size()), layout.outputs);
		ASSERT_EQ(int(required.size()), layout.required);
		ASSERT_LE(required.size(), inputs.size());
		EXPECT_TRUE(std::equal(required.begin(), required.end(), inputs.begin()));
		// Callers of the C API rely on slots following the schema order.
		int slot = 0;
		for (const auto& [name, value] : spec.at("params").items())
			if (!isCommonSetting(name)) EXPECT_EQ(parameterSlot(layout, name), slot++) << name;
		int named = 0;
		for (const auto& parameter : layout.parameters)
			named += parameter.name != nullptr;
		EXPECT_EQ(named, slot);
	}
	EXPECT_EQ(seen.size(), std::size(layouts));
}

// TerrainComponent.cpp reads and writes the erosion state by socket index, so a
// swapped pair of names in the schema would mix up two fields.
TEST(TerrainComponentLayout, ErosionStateFollowsSchemaNames) {
	using namespace terrainComponent;
	const auto schema = nlohmann::ordered_json::parse(
#include "../library/core/TerrainPresetSchema.inc"
	);
	using Names = std::vector<std::string>;
	const Names state(stateSocketNames.begin(), stateSocketNames.end());
	auto statePlus = [&](const Names& others) {
		Names names = state;
		names.insert(names.end(), others.begin(), others.end());
		return names;
	};
	for (const char* kind : {"erosion_start", "erosion_step", "erosion_stack"})
		EXPECT_EQ(schema.at(kind).at("outputs").get<Names>(), state) << kind;
	EXPECT_EQ(schema.at("erosion_step").at("inputs").get<Names>(), statePlus({"cosine", "sine", "side_x", "side_y"}));
	EXPECT_EQ(schema.at("erosion_stack").at("inputs").get<Names>(), statePlus({"x", "y"}));
}

TEST_F(TerrainComponents, DeltaIsInOutputUnits) {
	CommonSettings baseCommon = common;
	baseCommon.amplitude = 2;
	auto base = createScalarNoiseGenerator(ctx, baseCommon, {});
	common.amplitude = 3;
	auto g = createGrenierGenerator(ctx, common, {base});
	auto j = createErosionFilterGenerator(ctx, common, {base});
	// Ravines are added to the blurred source.
	auto blurred = createBlurGenerator(ctx, common, {base});
	for (auto [original, start] : {std::pair{g, blurred}, std::pair{j, base}}) {
		ASSERT_NE(original, nullptr);
		auto delta = createTerrainComponent(ctx, common, {TerrainOp::Select, {original}, {2}});
		ASSERT_NE(delta, nullptr);
		EXPECT_EQ(getOutputStride(delta), 1);
		EXPECT_NEAR(getPoint(original, 31, -13), getPoint(start, 31, -13) * 1.5 + getPoint(delta, 31, -13), 1e-6);
	}
}

// The octave of Coordinates scales the point before it is distorted, as each octave of
// the Musgrave generator does.
TEST_F(TerrainComponents, CoordinatesScaleByOctave) {
	auto at = [&](std::initializer_list<float> parameters) {
		TerrainComponentSettings settings{TerrainOp::Coordinates};
		std::copy(parameters.begin(), parameters.end(), settings.parameters);
		return createTerrainComponent(ctx, common, settings);
	};
	auto plain = at({});
	auto third = at({0, 3, 2.5f});
	ASSERT_NE(plain, nullptr);
	ASSERT_NE(third, nullptr);
	EXPECT_FLOAT_EQ(getPoint(third, -31, 13), getPoint(plain, -31, 13) * 2.5f * 2.5f * 2.5f);
	EXPECT_EQ(at({0, 3, 0.5f}), nullptr);
	EXPECT_EQ(at({0, 0.5f, 2}), nullptr);
}
} // namespace

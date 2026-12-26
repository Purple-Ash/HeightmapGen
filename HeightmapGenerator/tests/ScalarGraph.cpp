#include "HeightmapGenAPI.h"
#include <gtest/gtest.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace {
constexpr int resolution = 17;
using Data = std::vector<float>;

Data chunk(Generator generator, int x, int y) {
	const int stride = getOutputStride(generator);
	Data values(size_t(resolution) * resolution * stride);
	getChunk(generator, x, y, values.data());
	return values;
}

void sharedEdges(const Data& left, const Data& right, int stride) {
	for (int y = 0; y < resolution; ++y)
		for (int c = 0; c < stride; ++c)
			EXPECT_FLOAT_EQ(left[(size_t(resolution - 1) * resolution + y) * stride + c], right[y * stride + c]);
}
} // namespace

TEST(ScalarGraph, WarpAndGrenierAreSeededSeamlessAndOrderIndependent) {
	Context ctx = createContext(3);
	ASSERT_NE(ctx, nullptr);
	CommonSettings noiseCommon{42, 0.035f, 1.0f, resolution, false};
	ScalarNoiseSettings noise{};
	noise.octaves = 3;
	Generator base = createScalarNoiseGenerator(ctx, noiseCommon, noise);
	ASSERT_NE(base, nullptr);
	noise.signedOutput = true;
	noiseCommon.scale = 0.019f;
	noiseCommon.seed = 111;
	Generator wx = createScalarNoiseGenerator(ctx, noiseCommon, noise);
	noiseCommon.seed = 222;
	Generator wy = createScalarNoiseGenerator(ctx, noiseCommon, noise);
	ASSERT_NE(wx, nullptr);
	ASSERT_NE(wy, nullptr);
	EXPECT_NE(chunk(wx, 0, 0), chunk(wy, 0, 0));

	CommonSettings common{301, 0.025f, 1.0f, resolution, false};
	DomainWarpSettings warp{};
	warp.source = base;
	warp.warpX = wx;
	warp.warpY = wy;
	warp.strengthX = 8.0f;
	warp.strengthY = 8.0f;
	Generator warped = createDomainWarpGenerator(ctx, common, warp);
	ASSERT_NE(warped, nullptr);
	EXPECT_NE(chunk(base, 0, 0), chunk(warped, 0, 0));
	sharedEdges(chunk(warped, -1, 0), chunk(warped, 0, 0), 1);

	GradientSettings gx{warped, 0, 1}, gy{warped, 1, 1};
	Generator gradX = createGradientGenerator(ctx, common, gx);
	Generator gradY = createGradientGenerator(ctx, common, gy);
	ASSERT_NE(gradX, nullptr);
	ASSERT_NE(gradY, nullptr);
	sharedEdges(chunk(gradX, 0, 0), chunk(gradX, 1, 0), 1);

	GrenierSettings settings{};
	settings.source = warped;
	settings.slopeX = gradX;
	settings.slopeY = gradY;
	settings.frequency = 3.0f;
	settings.amplitude = 0.1f;
	common.requestedLayers = HG_LAYER_RIDGE_MAP;
	common.cacheable = true;
	Generator terrain = createGrenierGenerator(ctx, common, settings);
	ASSERT_NE(terrain, nullptr);
	ASSERT_EQ(getOutputStride(terrain), 2);
	requestChunk(terrain, 1, 0);
	requestChunk(terrain, -1, 0);
	const Data center = chunk(terrain, 0, 0);
	const Data right = chunk(terrain, 1, 0);
	sharedEdges(center, right, 2);
	for (float value : center)
		EXPECT_TRUE(std::isfinite(value));
	clearAllCache(terrain);
	EXPECT_EQ(center, chunk(terrain, 0, 0));
	EXPECT_EQ(right, chunk(terrain, 1, 0));
	warp.source = terrain;
	common.cacheable = false;
	Generator warpedLayers = createDomainWarpGenerator(ctx, common, warp);
	ASSERT_NE(warpedLayers, nullptr);
	EXPECT_EQ(getOutputStride(warpedLayers), 2);
	sharedEdges(chunk(warpedLayers, -1, 0), chunk(warpedLayers, 0, 0), 2);
	destroyGenerator(warpedLayers);

	destroyGenerator(terrain);
	destroyGenerator(gradY);
	destroyGenerator(gradX);
	destroyGenerator(warped);
	destroyGenerator(wy);
	destroyGenerator(wx);
	destroyGenerator(base);
	destroyContext(ctx);
}

TEST(ScalarGraph, ZeroWarpReproducesSourceAndInvalidInputsAreRejected) {
	Context ctx = createContext(0);
	ASSERT_NE(ctx, nullptr);
	CommonSettings common{17, 0.03f, 1.0f, resolution, false};
	Generator base = createScalarNoiseGenerator(ctx, common, {});
	ASSERT_NE(base, nullptr);
	DomainWarpSettings warp{};
	warp.source = base;
	warp.strengthX = 0;
	warp.strengthY = 0;
	Generator identity = createDomainWarpGenerator(ctx, common, warp);
	ASSERT_NE(identity, nullptr);
	EXPECT_EQ(chunk(identity, -2, 1), chunk(base, -2, 1));
	Generator coordinates = createCoordinateGenerator(ctx, common);
	ASSERT_NE(coordinates, nullptr);
	GradientSettings gradient{coordinates, 0, 1};
	Generator slope = createGradientGenerator(ctx, common, gradient);
	ASSERT_NE(slope, nullptr);
	EXPECT_NEAR(getPoint(slope, 4, -7), common.scale, 1e-6f);
	CombineSettings combine{base, coordinates, nullptr, 2, 0.25f};
	Generator mixed = createCombineGenerator(ctx, common, combine);
	ASSERT_NE(mixed, nullptr);
	EXPECT_NEAR(getPoint(mixed, 4, -7), 0.75f * getPoint(base, 4, -7) + 0.25f * getPoint(coordinates, 4, -7), 1e-6f);
	warp.strengthX = NAN;
	EXPECT_EQ(createDomainWarpGenerator(ctx, common, warp), nullptr);
	GrenierSettings invalid{};
	invalid.source = base;
	invalid.frequency = 0;
	EXPECT_EQ(createGrenierGenerator(ctx, common, invalid), nullptr);
	destroyGenerator(mixed);
	destroyGenerator(slope);
	destroyGenerator(coordinates);
	destroyGenerator(identity);
	destroyGenerator(base);
	destroyContext(ctx);
}

// Moving or copying heights must not change how a later filter normalizes them.
TEST(ScalarGraph, FiltersNormalizeHeightsThatPassThroughAnotherNode) {
	Context ctx = createContext(0);
	CommonSettings common{42, 0.025f, 10.0f, resolution, false};
	Generator base = createScalarNoiseGenerator(ctx, common, {});
	ASSERT_NE(base, nullptr);
	common.amplitude = 1.0f;
	Generator warped = createDomainWarpGenerator(ctx, common, {base});
	Generator selected = createTerrainComponent(ctx, common, {TerrainOp::Select, {warped}});
	Generator filters[3][4]{};
	const Generator sources[] = {base, warped, selected};
	for (int i = 0; i < 3; ++i) {
		ErosionFilterSettings erosion{};
		erosion.baseGeneratorImpl = sources[i];
		HydraulicErosionSettings hydraulic{};
		hydraulic.baseGeneratorImpl = sources[i];
		filters[i][0] = createErosionFilterGenerator(ctx, common, erosion);
		filters[i][1] = createGrenierGenerator(ctx, common, {sources[i]});
		filters[i][2] = createTerrainComponent(ctx, common, {TerrainOp::Surface, {sources[i]}});
		filters[i][3] = createHydraulicErosionGenerator(ctx, common, hydraulic);
	}
	for (int filter = 0; filter < 4; ++filter) {
		SCOPED_TRACE(filter);
		ASSERT_NE(filters[0][filter], nullptr);
		const Data direct = chunk(filters[0][filter], 0, 0);
		EXPECT_LT(*std::max_element(direct.begin(), direct.end()), 2.0f);
		EXPECT_EQ(direct, chunk(filters[1][filter], 0, 0));
		EXPECT_EQ(direct, chunk(filters[2][filter], 0, 0));
	}
	destroyContext(ctx);
}

// Chunks share source samples between points. Points read them one by one.
TEST(ScalarGraph, GrenierChunksMatchPointReads) {
	Context ctx = createContext(0);
	CommonSettings common{7, 0.025f, 2.0f, resolution, false, HG_LAYER_RIDGE_MAP};
	Generator base = createScalarNoiseGenerator(ctx, common, {});
	Generator grenier = createGrenierGenerator(ctx, common, {base});
	ASSERT_NE(grenier, nullptr);
	const Data values = chunk(grenier, -1, 2);
	for (int x = 0; x < resolution; ++x)
		for (int y = 0; y < resolution; ++y) {
			float point[2];
			getPointData(grenier, x - (resolution - 1), y + 2 * (resolution - 1), point);
			const size_t pixel = size_t(x * resolution + y) * 2;
			ASSERT_EQ(values[pixel], point[0]);
			ASSERT_EQ(values[pixel + 1], point[1]);
		}
	destroyContext(ctx);
}

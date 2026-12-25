#include "HeightmapGenAPI.h"
#include <gtest/gtest.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace {

constexpr int resolution = 17;
using Chunk = std::array<float, resolution * resolution>;

Chunk readChunk(Generator generator, int x, int y) {
	Chunk data{};
	getChunk(generator, x, y, data.data());
	return data;
}

void expectSharedEdges(const Chunk& left, const Chunk& right) {
	for (int y = 0; y < resolution; ++y)
		EXPECT_FLOAT_EQ(left[(resolution - 1) * resolution + y], right[y]);
}

void expectVerticalEdges(const Chunk& bottom, const Chunk& top) {
	for (int x = 0; x < resolution; ++x)
		EXPECT_FLOAT_EQ(bottom[x * resolution + resolution - 1], top[x * resolution]);
}

} // namespace

TEST(ErosionFilter, DeterministicAcrossRequestOrdersAndNegativeChunkBorders) {
	Context ctx = createContext(3);
	ASSERT_NE(ctx, nullptr);
	CommonSettings baseSettings{41, 0.025f, 1.0f, resolution, false};
	Generator base = createBrownianPerlinGenerator(ctx, baseSettings);
	ASSERT_NE(base, nullptr);

	CommonSettings outputSettings{12345, 0.025f, 7.0f, resolution, true};
	ErosionFilterSettings filter{};
	filter.baseGeneratorImpl = base;
	Generator generator = createErosionFilterGenerator(ctx, outputSettings, filter);
	ASSERT_NE(generator, nullptr);
    EXPECT_EQ(getOutputStride(generator), 1);
    EXPECT_EQ(getOutputLayerMask(generator), 0u);

	// Deliberately request the right and positive chunks before their neighbors.
	requestChunk(generator, 1, 0);
	requestChunk(generator, 0, 0);
	requestChunk(generator, -1, 0);
	requestChunk(generator, 0, 1);
	requestChunk(generator, 0, -1);
	const Chunk positive = readChunk(generator, 1, 0);
	const Chunk zero = readChunk(generator, 0, 0);
	const Chunk negative = readChunk(generator, -1, 0);
	const Chunk north = readChunk(generator, 0, 1);
	const Chunk south = readChunk(generator, 0, -1);
	expectSharedEdges(negative, zero);
	expectSharedEdges(zero, positive);
	expectVerticalEdges(south, zero);
	expectVerticalEdges(zero, north);
	EXPECT_FLOAT_EQ(zero[(resolution - 1) * resolution + resolution - 1],
		getPoint(generator, resolution - 1, resolution - 1));
	for (float value : zero) EXPECT_TRUE(std::isfinite(value));

	clearAllCache(generator);
	const Chunk againZero = readChunk(generator, 0, 0);
	const Chunk againNegative = readChunk(generator, -1, 0);
	const Chunk againPositive = readChunk(generator, 1, 0);
	const Chunk againSouth = readChunk(generator, 0, -1);
	const Chunk againNorth = readChunk(generator, 0, 1);
	EXPECT_EQ(zero, againZero);
	EXPECT_EQ(negative, againNegative);
	EXPECT_EQ(positive, againPositive);
	EXPECT_EQ(south, againSouth);
	EXPECT_EQ(north, againNorth);

	destroyGenerator(generator);
	destroyGenerator(base);
	destroyContext(ctx);
}

TEST(ErosionFilter, HeightAndRidgeOutputsRespondToSeedAndStrength) {
	Context ctx = createContext(0);
	ASSERT_NE(ctx, nullptr);
	CommonSettings baseSettings{7, 0.025f, 1.0f, resolution, false};
	Generator base = createBrownianPerlinGenerator(ctx, baseSettings);
	ASSERT_NE(base, nullptr);
	CommonSettings outputSettings{11, 0.025f, 4.0f, resolution, false};
	ErosionFilterSettings filter{};
	filter.baseGeneratorImpl = base;

	Generator height = createErosionFilterGenerator(ctx, outputSettings, filter);
	ASSERT_NE(height, nullptr);
	const Chunk first = readChunk(height, 3, -2);
	outputSettings.seed = 12;
	Generator otherSeed = createErosionFilterGenerator(ctx, outputSettings, filter);
	ASSERT_NE(otherSeed, nullptr);
	const Chunk second = readChunk(otherSeed, 3, -2);
	EXPECT_NE(first, second);

	filter.outputMode = 1;
	Generator ridge = createErosionFilterGenerator(ctx, outputSettings, filter);
	ASSERT_NE(ridge, nullptr);
	const Chunk ridgeMap = readChunk(ridge, 3, -2);
	bool hasNonzeroRidge = false;
	for (float value : ridgeMap) {
		EXPECT_TRUE(std::isfinite(value));
		EXPECT_GE(value, -1.00001f);
		EXPECT_LE(value, 1.00001f);
		hasNonzeroRidge |= std::abs(value) > 0.001f;
	}
	EXPECT_TRUE(hasNonzeroRidge);

	filter.outputMode = 0;
	filter.strength = 0;
	Generator noErosion = createErosionFilterGenerator(ctx, outputSettings, filter);
	ASSERT_NE(noErosion, nullptr);
	const Chunk unchanged = readChunk(noErosion, 3, -2);
	for (int x = 0; x < resolution; ++x) {
		for (int y = 0; y < resolution; ++y) {
			const int worldX = 3 * (resolution - 1) + x;
			const int worldY = -2 * (resolution - 1) + y;
			EXPECT_FLOAT_EQ(unchanged[x * resolution + y],
				getPoint(base, worldX, worldY) * outputSettings.amplitude);
		}
	}

	destroyGenerator(noErosion);
	destroyGenerator(ridge);
	destroyGenerator(otherSeed);
	destroyGenerator(height);
	destroyGenerator(base);
	destroyContext(ctx);
}

TEST(ErosionFilter, RejectsInvalidParameters) {
	Context ctx = createContext(0);
	ASSERT_NE(ctx, nullptr);
	CommonSettings settings{1, 0.02f, 1.0f, resolution, false};
	Generator base = createBrownianPerlinGenerator(ctx, settings);
	ASSERT_NE(base, nullptr);
	ErosionFilterSettings filter{};
	filter.baseGeneratorImpl = base;
	filter.erosionScale = 0;
	EXPECT_EQ(createErosionFilterGenerator(ctx, settings, filter), nullptr);
	filter.erosionScale = 0.15f;
	filter.outputMode = 2;
	EXPECT_EQ(createErosionFilterGenerator(ctx, settings, filter), nullptr);
	destroyGenerator(base);
	destroyContext(ctx);
}

TEST(ErosionFilter, InterleavedRidgeLayerAndBlenderPreserveBothChannels) {
    Context ctx = createContext(2);
    ASSERT_NE(ctx, nullptr);
    CommonSettings settings{37, 0.02f, 1.0f, resolution, true};
    Generator base = createBrownianPerlinGenerator(ctx, settings);
    ASSERT_NE(base, nullptr);
    ErosionFilterSettings filter{};
    filter.baseGeneratorImpl = base;
    settings.requestedLayers = HG_LAYER_RIDGE_MAP;
    Generator terrain = createErosionFilterGenerator(ctx, settings, filter);
    ASSERT_NE(terrain, nullptr);
    EXPECT_EQ(getOutputStride(terrain), 2);
    EXPECT_EQ(getOutputLayerMask(terrain), HG_LAYER_RIDGE_MAP);
    EXPECT_EQ(getOutputStride(base), 1);
    EXPECT_EQ(getOutputLayerMask(base), 0u);

    BlenderSettings blend{};
    blend.blendingRadius = 2;
    blend.edgeSamplingRadius = 2;
    blend.baseGeneratorImpl = terrain;
    Generator blender = createBlenderGenerator(ctx, settings, blend);
    ASSERT_NE(blender, nullptr);
    EXPECT_EQ(getOutputStride(blender), 2);
    EXPECT_EQ(getOutputLayerMask(blender), HG_LAYER_RIDGE_MAP);

    const size_t count = size_t(resolution) * resolution * 2;
    std::vector<float> left(count), right(count), direct(count);
    requestChunk(blender, 1, 0);
    requestChunk(blender, 0, 0);
    getChunk(blender, 1, 0, right.data());
    getChunk(blender, 0, 0, left.data());
    getChunk(terrain, 0, 0, direct.data());
    bool ridgeVaries = false;
    for (int x = 0; x < resolution; ++x) {
        for (int y = 0; y < resolution; ++y) {
            const size_t index = (size_t(x) * resolution + y) * 2;
            EXPECT_TRUE(std::isfinite(left[index]));
            EXPECT_TRUE(std::isfinite(left[index + 1]));
            ridgeVaries |= std::abs(left[index + 1]) > 0.001f;
        }
    }
    EXPECT_TRUE(ridgeVaries);
    for (int y = 0; y < resolution; ++y) {
        for (int channel = 0; channel < 2; ++channel) {
            EXPECT_FLOAT_EQ(left[(size_t(resolution - 1) * resolution + y) * 2 + channel],
                right[size_t(y) * 2 + channel]);
        }
    }
    clearAllCache(blender);
    std::vector<float> reorderedLeft(count), reorderedRight(count);
    requestChunk(blender, 0, 0);
    requestChunk(blender, 1, 0);
    getChunk(blender, 0, 0, reorderedLeft.data());
    getChunk(blender, 1, 0, reorderedRight.data());
    EXPECT_EQ(left, reorderedLeft);
    EXPECT_EQ(right, reorderedRight);
    float point[2]{};
    getPointData(terrain, 3, 5, point);
    EXPECT_FLOAT_EQ(point[0], direct[(3 * resolution + 5) * 2]);
    EXPECT_FLOAT_EQ(point[1], direct[(3 * resolution + 5) * 2 + 1]);
    EXPECT_FLOAT_EQ(point[0], getPoint(terrain, 3, 5));

    destroyGenerator(blender);
    destroyGenerator(terrain);
    destroyGenerator(base);
    destroyContext(ctx);
}

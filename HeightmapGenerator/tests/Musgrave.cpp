#include "HeightmapGenAPI.h"
#include "../library/core/ClassicNoise.h"
#include <gtest/gtest.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace {
constexpr int size = 17;

class MusgraveTest : public testing::Test {
protected:
	Context ctx = createContext(3);
	CommonSettings common{42, 0.012f, 1.0f, size, false};
	void TearDown() override { destroyContext(ctx); }
};

// Texturing & Modeling, 3rd ed.: RidgedMultifractal (pp. 504-505) with DistNoise
// (pp. 450-451) as its basis function.
double bookRidgedMultifractal(const ClassicNoise& basis, ClassicNoise::Point point, const MusgraveSettings& m) {
	auto distNoise = [&](ClassicNoise::Point p) {
		auto vecNoise = [&](double offset) { return basis.noise({p.x + offset, p.y + offset, p.z + offset}); };
		const double d = m.distortion;
		return basis.noise({p.x + d * vecNoise(0.5), p.y + d * vecNoise(3.83), p.z + d * vecNoise(8.27)});
	};
	std::vector<double> exponentArray;
	double frequency = 1.0;
	for (int i = 0; i <= m.octaves; ++i) {
		exponentArray.push_back(std::pow(frequency, -double(m.hurst)));
		frequency *= m.lacunarity;
	}
	double signal = m.offset - std::abs(distNoise(point));
	signal *= signal;
	double result = signal;
	for (int i = 1; i < m.octaves; ++i) {
		point = {point.x * m.lacunarity, point.y * m.lacunarity, point.z * m.lacunarity};
		const double weight = std::min(std::max(signal * m.gain, 0.0), 1.0);
		signal = m.offset - std::abs(distNoise(point));
		signal *= signal;
		signal *= weight;
		result += signal * exponentArray[i];
	}
	return result;
}

TEST_F(MusgraveTest, MatchesTheBook) {
	const ClassicNoise basis(common.seed);
	for (const MusgraveSettings& m : {MusgraveSettings{}, MusgraveSettings{7, 2.25f, 0.625f, 0.875f, 1.25f, 0.75f},
			 MusgraveSettings{4, 2.0f, 0.5f, 1.0f, 2.0f, -0.12f}, MusgraveSettings{6, 2.0f, 1.0f, 1.0f, 2.0f, 0.0f}}) {
		auto terrain = createMusgraveGenerator(ctx, common, m);
		ASSERT_NE(terrain, nullptr);
		for (int x = -400; x < 400; x += 37)
			for (int y = -400; y < 400; y += 41) {
				const double expected =
					bookRidgedMultifractal(basis, {x * double(common.scale), y * double(common.scale), 0}, m);
				ASSERT_NEAR(getPoint(terrain, x, y), expected, 1e-6) << x << ", " << y;
			}
	}
}

TEST_F(MusgraveTest, ReferenceHeightsAndOptionalRidge) {
	// Independent double-precision reference sums the eight corner kernels
	// directly and applies the recurrence to an array of octave signals.
	MusgraveSettings m{};
	m.distortion = 0;
	auto plain = createMusgraveGenerator(ctx, common, m);
	ASSERT_NE(plain, nullptr);
	EXPECT_EQ(getOutputStride(plain), 1);
	EXPECT_EQ(getPoint(plain, 0, 0), 1.96875f); // six powers of 1/2
	EXPECT_NEAR(getPoint(plain, -73, 156), 1.54825819, 1e-6);
	auto terrain = createMusgraveGenerator(ctx, common, {});
	ASSERT_NE(terrain, nullptr);
	EXPECT_NEAR(getPoint(terrain, 101, 23), 1.59792496, 1e-6);
	common.requestedLayers = HG_LAYER_RIDGE_MAP;
	auto layered = createMusgraveGenerator(ctx, common, {});
	ASSERT_NE(layered, nullptr);
	ASSERT_EQ(getOutputStride(layered), 2);
	float data[2];
	getPointData(layered, -73, 156, data);
	EXPECT_EQ(data[0], getPoint(terrain, -73, 156));
	EXPECT_NEAR(data[0], 1.49389495, 1e-6);
	EXPECT_NEAR(data[1], 0.88315146, 1e-6);
	common.scale = 0.03125f;
	common.amplitude = 2.0f;
	auto custom = createMusgraveGenerator(ctx, common, {7, 2.25f, 0.625f, 0.875f, 1.25f, 0.75f});
	ASSERT_NE(custom, nullptr);
	getPointData(custom, -73, 156, data);
	EXPECT_NEAR(data[0], 2.0 * 0.683262860, 1e-6);
	EXPECT_NEAR(data[1], -0.059016484, 1e-6);
}

TEST_F(MusgraveTest, BordersCacheAndRequestOrder) {
	common.cacheable = true;
	common.requestedLayers = HG_LAYER_RIDGE_MAP;
	auto terrain = createMusgraveGenerator(ctx, common, {});
	ASSERT_NE(terrain, nullptr);
	auto read = [&](int x, int y) {
		std::array<float, size * size * 2> data{};
		getChunk(terrain, x, y, data.data());
		return data;
	};
	requestChunk(terrain, -1, 0);
	requestChunk(terrain, 0, -1);
	const auto center = read(-1, -1), right = read(0, -1), above = read(-1, 0);
	for (int i = 0; i < size; ++i) {
		for (int c = 0; c < 2; ++c) {
			EXPECT_EQ(center[((size - 1) * size + i) * 2 + c], right[i * 2 + c]);
			EXPECT_EQ(center[(i * size + size - 1) * 2 + c], above[i * size * 2 + c]);
		}
	}
	clearAllCache(terrain);
	EXPECT_EQ(above, read(-1, 0));
	EXPECT_EQ(right, read(0, -1));
	EXPECT_EQ(center, read(-1, -1));
	common.seed += 1ULL << 40;
	auto other = createMusgraveGenerator(ctx, common, {});
	ASSERT_NE(other, nullptr);
	EXPECT_NE(getPoint(other, -6, -7), getPoint(terrain, -6, -7));
}

TEST_F(MusgraveTest, GraphWarpIsContinuousAndSettingsAreValidated) {
	common.scale = 0.0625f;
	MusgraveSettings m{};
	m.distortion = 0;
	auto plain = createMusgraveGenerator(ctx, common, m);
	ASSERT_NE(plain, nullptr);
	m.distortion = 0.5f;
	m.warpX = createConstantGenerator(ctx, common, {0.25f});
	ASSERT_NE(m.warpX, nullptr);
	auto shifted = createMusgraveGenerator(ctx, common, m);
	ASSERT_NE(shifted, nullptr);
	EXPECT_EQ(getPoint(shifted, -5, 8), getPoint(plain, -3, 8));
	m.warpY = createConstantGenerator(ctx, common, {-0.5f});
	ASSERT_NE(m.warpY, nullptr);
	auto both = createMusgraveGenerator(ctx, common, m);
	ASSERT_NE(both, nullptr);
	EXPECT_EQ(getPoint(both, -5, 8), getPoint(plain, -3, 4));
	m.octaves = 17;
	EXPECT_EQ(createMusgraveGenerator(ctx, common, m), nullptr);
	m = {};
	m.distortion = NAN;
	EXPECT_EQ(createMusgraveGenerator(ctx, common, m), nullptr);
	m = {};
	m.hurst = -1;
	EXPECT_EQ(createMusgraveGenerator(ctx, common, m), nullptr);
}
} // namespace

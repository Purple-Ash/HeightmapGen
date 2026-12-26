#include "HeightmapGenAPI.h"
#include "../library/core/RavineKernel.h"
#include <gtest/gtest.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

// The authors' demo of Grenier et al. 2024, written out again from
// augmented_terrain_pass1.frag, augmented_terrain_blur.frag and augmented_terrain_grad.frag
// (github.com/TerrainEnhancement/TerrainEnhancement.github.io, commit e0c7597). It works on a
// whole map at once. Only the kernel positions and the simplex noise come from this library.
namespace {
constexpr double pi = 3.14159265358979;

struct Demo {
	double frequency = 6, amplitude = 0.04, crest = 0.3, secondAmplitude = 0.3, secondFrequency = 3, rounding = 0.1;
	int blurPasses = 60;
	double density = 0.4, crestFrequency = 0.96;
	uint64_t seed = 301;
	double scale = 0.025;
	int margin = 130; // reaches past every blur pass
	int size = 17;
	std::vector<double> original, blurred;

	int side() const { return size + 2 * margin; }
	size_t index(int x, int y) const { return size_t(x + margin) * side() + size_t(y + margin); }

	void load(Generator source) {
		original.resize(size_t(side()) * side());
		for (int x = -margin; x < size + margin; ++x)
			for (int y = -margin; y < size + margin; ++y)
				original[index(x, y)] = getPoint(source, x, y);
		blurred = original;
		const int offsets[] = {side(), 1};
		for (int pass = 0; pass < blurPasses; ++pass)
			for (int offset : offsets) {
				const auto from = blurred;
				for (int x = 2; x < side() - 2; ++x)
					for (int y = 2; y < side() - 2; ++y) {
						const double* p = &from[size_t(x) * side() + y];
						blurred[size_t(x) * side() + y] = 0.090404 * (p[-2 * offset] + p[2 * offset])
														  + 0.241812 * (p[-offset] + p[offset]) + 0.335568 * p[0];
					}
			}
	}

	// real, imaginary, then the x and y derivative of each
	std::array<double, 6> gaborNoise(double x, double y, double angle, double waves, uint64_t kernels) const {
		const double sigma = 1 / (2 * frequency), dirX = std::cos(angle), dirY = std::sin(angle);
		std::array<double, 6> sum{};
		const int cellX = int(std::floor(x * frequency)), cellY = int(std::floor(y * frequency));
		for (int i = cellX - 6; i <= cellX + 6; ++i)
			for (int j = cellY - 6; j <= cellY + 6; ++j) {
				const uint64_t hash = worldNoise::cellHash(i, j, kernels);
				const int count = ravines::kernelCount(worldNoise::unit(worldNoise::mix(hash)), density);
				for (int k = 0; k < count; ++k) {
					const auto position = ravines::kernelPosition(i, j, hash, k);
					const double dx = x - position.x / frequency, dy = y - position.y / frequency;
					const double gauss = std::exp(-(dx * dx + dy * dy) / (2 * sigma * sigma));
					const double phase = 2 * pi * waves * (dx * dirX + dy * dirY);
					const double c = std::cos(phase), s = std::sin(phase);
					sum[0] += gauss * c;
					sum[1] += gauss * s;
					sum[2] += gauss * (-dx / (sigma * sigma) * c - 2 * pi * waves * dirX * s);
					sum[3] += gauss * (-dy / (sigma * sigma) * c - 2 * pi * waves * dirY * s);
					sum[4] += gauss * (-dx / (sigma * sigma) * s + 2 * pi * waves * dirX * c);
					sum[5] += gauss * (-dy / (sigma * sigma) * s + 2 * pi * waves * dirY * c);
				}
			}
		return sum;
	}

	double transfer(double real, double imaginary) const {
		const double phi = std::atan2(imaginary, real) / pi, alpha = 1 + 2 * std::sqrt(rounding);
		const double angular = std::sqrt(alpha * phi * phi + rounding) - std::sqrt(rounding);
		const double radial = 2 / pi * std::atan(24 * std::hypot(real, imaginary));
		return radial * angular + (1 - radial) / 2;
	}

	double height(int x, int y, double map) const {
		const double px = x * scale, py = y * scale;
		double gradX = (blurred[index(x + 1, y)] - blurred[index(x - 1, y)]) / (2 * scale);
		double gradY = (blurred[index(x, y + 1)] - blurred[index(x, y - 1)]) / (2 * scale);
		const double strength = amplitude * map;
		const auto first = gaborNoise(px, py, std::atan2(gradY, gradX) + pi / 2, frequency, worldNoise::mix(seed));
		const double ravine = strength * transfer(first[0], first[1]);

		double fbm = 0, weight = 1, crestFrequencyNow = crestFrequency * frequency;
		for (int i = 0; i < 4; ++i) {
			fbm += weight
				   * ravines::simplexNoise({px * crestFrequencyNow, py * crestFrequencyNow},
					   worldNoise::mix(seed ^ ravines::crestSeedSalt));
			crestFrequencyNow *= 2;
			weight *= 0.5;
		}
		const double t = std::clamp((std::abs(std::atan2(first[1], first[0])) - 0.25 * pi) / (0.75 * pi), 0.0, 1.0);
		const double crestDetail = strength * crest * fbm * t * t * (3 - 2 * t);

		const double h = 0.001;
		const double byReal = (transfer(first[0] + h, first[1]) - transfer(first[0] - h, first[1])) / (2 * h);
		const double byImaginary = (transfer(first[0], first[1] + h) - transfer(first[0], first[1] - h)) / (2 * h);
		gradX += strength * (byReal * first[2] + byImaginary * first[4]);
		gradY += strength * (byReal * first[3] + byImaginary * first[5]);
		const auto second = gaborNoise(px, py, std::atan2(gradY, gradX) + pi / 2, frequency * secondFrequency,
			worldNoise::mix(seed ^ ravines::secondLevelSeedSalt));
		return blurred[index(x, y)] * map + original[index(x, y)] * (1 - map) + ravine + crestDetail
			   + secondAmplitude * ravine * transfer(second[0], second[1]);
	}
};

class GrenierTest : public testing::Test {
protected:
	Context ctx = createContext(3);
	CommonSettings common{301, 0.025f, 1.0f, 17, false};
	Generator base = nullptr;
	void SetUp() override {
		CommonSettings noise{42, 0.05f, 1.0f, 17, false};
		ScalarNoiseSettings octaves{};
		octaves.octaves = 5;
		base = createScalarNoiseGenerator(ctx, noise, octaves);
		ASSERT_NE(base, nullptr);
	}
	void TearDown() override { destroyContext(ctx); }

	void compare(Demo& demo, const GrenierSettings& settings, float map) {
		demo.scale = double(common.scale);
		demo.load(base);
		auto terrain = createGrenierGenerator(ctx, common, settings);
		ASSERT_NE(terrain, nullptr);
		std::vector<float> chunk(17 * 17);
		getChunk(terrain, 0, 0, chunk.data());
		for (int x = 0; x < 17; ++x)
			for (int y = 0; y < 17; ++y)
				ASSERT_NEAR(chunk[size_t(x) * 17 + y], demo.height(x, y, map), 2e-6) << x << ", " << y;
	}
};

TEST_F(GrenierTest, DefaultsMatchTheAuthorsDemo) {
	Demo demo;
	compare(demo, {base}, 1.0f);
}

TEST_F(GrenierTest, AmplitudeMapAndOtherSettingsMatchTheAuthorsDemo) {
	Demo demo;
	demo.blurPasses = 5;
	demo.frequency = 3.5;
	demo.amplitude = 0.1f;
	demo.crest = 0.8f;
	demo.secondAmplitude = 0.7f;
	demo.secondFrequency = 2;
	demo.rounding = 0.05f;
	demo.density = 1.5;
	demo.crestFrequency = 1.25;
	GrenierSettings settings{base};
	settings.blurPasses = 5;
	settings.frequency = 3.5f;
	settings.amplitude = 0.1f;
	settings.crestAmplitude = 0.8f;
	settings.secondAmplitudeRatio = 0.7f;
	settings.secondFrequencyRatio = 2;
	settings.rounding = 0.05f;
	settings.kernelDensity = 1.5f;
	settings.crestFrequencyRatio = 1.25f;
	settings.amplitudeMask = createConstantGenerator(ctx, common, {0.375f});
	compare(demo, settings, 0.375f);
}

// The demo spreads 20 * frequency kernels over its map: 0.4 per cell at frequency 50.
TEST(RavineKernels, CountsAndPositionsAreEvenlyRandom) {
	constexpr int side = 400;
	int kernels = 0, empty = 0;
	double x = 0, y = 0;
	for (int i = 0; i < side; ++i)
		for (int j = 0; j < side; ++j) {
			const uint64_t hash = worldNoise::cellHash(i, j, 7);
			const int count = ravines::kernelCount(worldNoise::unit(worldNoise::mix(hash)), 0.4);
			empty += count == 0;
			kernels += count;
			for (int k = 0; k < count; ++k) {
				const auto position = ravines::kernelPosition(i, j, hash, k);
				ASSERT_TRUE(position.x >= i && position.x < i + 1 && position.y >= j && position.y < j + 1);
				x += position.x - i;
				y += position.y - j;
			}
		}
	constexpr double cells = side * side;
	EXPECT_NEAR(kernels / cells, 0.4, 0.01);
	EXPECT_NEAR(empty / cells, std::exp(-0.4), 0.01);
	EXPECT_NEAR(x / kernels, 0.5, 0.01);
	EXPECT_NEAR(y / kernels, 0.5, 0.01);
}

TEST_F(GrenierTest, BlurIsSeamlessAndKeepsConstantHeights) {
	common.resolution = 129;
	auto blur = createBlurGenerator(ctx, common, {base});
	ASSERT_NE(blur, nullptr);
	std::vector<float> left(129 * 129), right(129 * 129);
	getChunk(blur, -1, 0, left.data());
	getChunk(blur, 0, 0, right.data());
	for (int y = 0; y < 129; ++y) {
		ASSERT_EQ(left[size_t(128) * 129 + y], right[y]);
		ASSERT_EQ(right[y], getPoint(blur, 0, y));
	}
	const auto before = right;
	clearAllCache(blur);
	getChunk(blur, 0, 0, right.data());
	EXPECT_EQ(before, right);

	auto flat = createBlurGenerator(ctx, common, {createConstantGenerator(ctx, common, {0.3f})});
	ASSERT_NE(flat, nullptr);
	EXPECT_EQ(getPoint(flat, 5, -7), 0.3f);
	auto same = createBlurGenerator(ctx, common, {base, 0});
	ASSERT_NE(same, nullptr);
	EXPECT_EQ(getPoint(same, 5, -7), getPoint(base, 5, -7));
	// The edge of the 32-bit world repeats its last height.
	EXPECT_TRUE(std::isfinite(getPoint(blur, INT32_MAX, INT32_MIN)));
}

TEST_F(GrenierTest, RejectsInvalidSettings) {
	EXPECT_EQ(createBlurGenerator(ctx, common, {nullptr}), nullptr);
	EXPECT_EQ(createBlurGenerator(ctx, common, {base, -1}), nullptr);
	EXPECT_EQ(createBlurGenerator(ctx, common, {base, 1001}), nullptr);
	auto rejects = [&](auto change) {
		GrenierSettings settings{base};
		change(settings);
		return createGrenierGenerator(ctx, common, settings) == nullptr;
	};
	EXPECT_TRUE(rejects([](auto& s) { s.blurPasses = -1; }));
	EXPECT_TRUE(rejects([](auto& s) { s.kernelDensity = 0; }));
	EXPECT_TRUE(rejects([](auto& s) { s.kernelDensity = 17; }));
	EXPECT_TRUE(rejects([](auto& s) { s.kernelDensity = NAN; }));
	EXPECT_TRUE(rejects([](auto& s) { s.crestFrequencyRatio = 0; }));
	EXPECT_FALSE(rejects([](auto& s) { s.blurPasses = 0; }));
}
} // namespace

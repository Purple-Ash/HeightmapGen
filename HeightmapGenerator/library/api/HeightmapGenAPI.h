#pragma once
#include <cstdint>

#ifdef _WIN32
#ifdef HeightmapGen_EXPORTS
#define HG_API __declspec(dllexport)
#else
#define HG_API __declspec(dllimport)
#endif
#else
#define HG_API
#endif

typedef struct ContextImpl* Context;
typedef struct GeneratorImpl* Generator;

// Interleaved pixel layout: height, then enabled layers in bit order.
// The first optional layer is the ridge map in [-1, 1].
constexpr uint32_t HG_LAYER_RIDGE_MAP = 1u;

struct CommonSettings {
	uint64_t seed;
	float scale;
	float amplitude;
	int32_t resolution;
	bool cacheable;
	uint32_t requestedLayers = 0;
};

struct HydraulicErosionSettings {
	int32_t seed = 0;
	int32_t numIterations = 1;
	int32_t erosionRadius = 3;
	int32_t maxDropletLifetime = 30;
	int32_t padding = 30;
	float inertia = 0.05f;
	float sedimentCapacityFactor = 4.0f;
	float minSedimentCapacity = 0.01f;
	float erodeSpeed = 0.3f;
	float depositSpeed = 0.3f;
	float evaporateSpeed = 0.01f;
	float gravity = 4.0f;
	float initialSpeed = 1.0f;
	float initialWaterVolume = 1.0f;
	Generator baseGeneratorImpl = nullptr;
};

// Rune Skovbo Johansen's Advanced Terrain Erosion Filter. Spatial scales are
// measured in the coordinate system produced by CommonSettings::scale.
// The source height is divided by its CommonSettings::amplitude before filtering,
// then multiplied by the output generator's CommonSettings::amplitude. A domain
// warp or Blender counts with the amplitude of its own source. Math generators
// count with the amplitude they declare, not with that of their inputs.
struct ErosionFilterSettings {
	Generator baseGeneratorImpl = nullptr;
	float erosionScale = 0.15f;
	float strength = 0.22f;
	float gullyWeight = 0.5f;
	float detail = 1.5f;
	float ridgeRounding = 0.1f;
	float creaseRounding = 0.0f;
	float inputRounding = 0.1f;
	float octaveRounding = 2.0f;
	float inputOnset = 1.25f;
	float gullyOnset = 1.25f;
	float ridgeInputOnset = 2.8f;
	float ridgeGullyOnset = 1.5f;
	float assumedSlope = 0.7f;
	float assumedSlopeMix = 1.0f;
	float cellScale = 0.7f;
	float normalization = 0.5f;
	int32_t octaves = 5;
	float gain = 0.5f;
	float lacunarity = 2.0f;
	float valleyAltitude = 0.2f;
	float peakAltitude = 0.8f;
	float heightOffset = 0.0f;
	float heightOffsetFade = 0.0f;
	// 0: height, 1: ridge map in [-1, 1].
	int32_t outputMode = 0;
};

// Scalar fields used to build terrain graphs. Each connection carries one
// height-sized float field; coordinates are implicit world sample positions.
struct CoordinateAxisSettings {
	int32_t axis = 0; // 0: world x, 1: world y
};

struct ScalarNoiseSettings {
	int32_t octaves = 4;
	float lacunarity = 2.0f;
	float persistence = 0.5f;
	bool signedOutput = false;
};

// Musgrave's ridged multifractal. Distortion is in noise coordinates.
// Both inputs absent: built-in DistNoise, which distorts every octave. Otherwise
// the supplied 2D displacement field moves the point once, before the octaves,
// with zero displacement on any missing axis.
struct MusgraveSettings {
	int32_t octaves = 6;
	float lacunarity = 2.0f;
	float hurst = 1.0f;
	float offset = 1.0f;
	float gain = 2.0f;
	float distortion = 1.0f;
	Generator warpX = nullptr;
	Generator warpY = nullptr;
};

struct DomainWarpSettings {
	Generator source = nullptr;
	Generator warpX = nullptr;
	Generator warpY = nullptr;
	float strengthX = 8.0f; // displacement in world samples
	float strengthY = 8.0f;
};

struct GradientSettings {
	Generator source = nullptr;
	int32_t axis = 0; // 0: d/dx, 1: d/dy
	int32_t step = 1; // central difference radius in world samples
};

// Blurs a source with passes of the five-tap filter (0.090404, 0.241812, 0.335568,
// 0.241812, 0.090404) on both axes, from the terrain enhancement demo of Grenier et
// al. The standard deviation is about 1.1 * sqrt(passes) world samples. The first read
// of an area computes a tile of heights, so single points are slow until then.
struct BlurSettings {
	Generator source = nullptr;
	int32_t passes = 60; // 0 to 1000
};

struct CombineSettings {
	Generator first = nullptr;
	Generator second = nullptr;
	Generator mask = nullptr;
	int32_t operation = 0; // 0: add, 1: multiply, 2: mix
	float factor = 0.5f; // mix factor when mask is absent
};

// A field that has the same value everywhere. Output = value * CommonSettings::amplitude.
struct ConstantSettings {
	float value = 0.0f;
};

// Output = (first - second) * CommonSettings::amplitude.
struct SubtractSettings {
	Generator first = nullptr;
	Generator second = nullptr;
};

// Output = (first * second) * CommonSettings::amplitude.
struct MultiplySettings {
	Generator first = nullptr;
	Generator second = nullptr;
};

// World-space, slope-guided two-level Gabor ravines after Grenier et al.
// Ravines follow the slopes of the blurred source and are added to it.
// amplitudeMask is an optional field in [0, 1]. It scales the ravines, and blends the
// blurred heights back into the source where there are none. slopeX/Y optionally
// replace the slopes. Connect both or neither. They are raw
// height differences per world sample, as createGradientGenerator returns them.
// TerrainOp::Surface slopes are already divided by amplitude and scale, which
// this generator does itself, so they would distort the second level.
// The defaults are those of the authors' demo for its first terrain. The demo measures
// frequencies per map, this library per scaled world unit, so frequency has its own.
struct GrenierSettings {
	Generator source = nullptr;
	Generator slopeX = nullptr;
	Generator slopeY = nullptr;
	Generator amplitudeMask = nullptr;
	float frequency = 6.0f; // ravines per scaled world unit
	float amplitude = 0.04f;
	float secondFrequencyRatio = 3.0f;
	float secondAmplitudeRatio = 0.3f;
	float rounding = 0.1f;
	float crestAmplitude = 0.3f; // relative to amplitude
	int32_t crestOctaves = 4;
	bool secondLevel = true;
	bool radialAttenuation = true;
	int32_t blurPasses = 60; // of createBlurGenerator, 0 to use the source as it is
	float kernelDensity = 0.4f; // Gabor kernels per square of side 1 / frequency
	float crestFrequencyRatio = 0.96f; // crest noise frequency relative to frequency
};

struct BPGeneratorSettings {
	const char* modelPath = nullptr;
};

struct ModelErosionSettings {
	Generator baseGeneratorImpl = nullptr;
	const char* modelPath = nullptr;
};

struct BlenderSettings
{
    int32_t blendingRadius = 10; // over how many points inward from the edge is the terrain blended
    int32_t edgeSamplingRadius = 4; // how many points inward from the edge are used to calculate new edge height
	Generator baseGeneratorImpl = nullptr;
};

// Terrain component sockets are scalar. Input, output and parameter order
// follow core/TerrainPresetSchema.inc. The first output is the primary field.
enum class TerrainOp : int32_t {
	Select, Pack, Absolute, Clamp, Power, Sum, Product, Difference, Smoothstep,
	Coordinates, VectorNoise, Displace, Perlin3, RidgeProfile, RidgeOctave,
	Surface, Direction, Gabor, Profile, EnhancedSlope, Crest, Detail, Compose,
	Fade, ErosionStart, Phacelle, ErosionStep, ErosionStack, ErosionEnd, Normalize
};
constexpr int32_t HG_MAX_COMPONENT_INPUTS = 16;
constexpr int32_t HG_MAX_COMPONENT_PARAMETERS = 24;

struct TerrainComponentSettings {
	TerrainOp operation{};
	Generator inputs[HG_MAX_COMPONENT_INPUTS]{};
	int32_t ports[HG_MAX_COMPONENT_INPUTS]{}; // output socket of each input
	float parameters[HG_MAX_COMPONENT_PARAMETERS]{};
};

struct GeneratorRequirements {
	int32_t resolution = 0;
};

// TerrainPresetGrid::blendRadius when several Blenders disagree.
constexpr int32_t HG_MIXED_BLEND_RADII = -1;

struct TerrainPresetGrid {
	int32_t resolution, chunksX, chunksY, startX, startY, ridge;
	// Settings of the Blender blocks behind the output height. blendRadius is 0
	// without a Blender and HG_MIXED_BLEND_RADII when several Blenders disagree.
	// The preset still loads then, but has no single radius to report; ignore
	// samplingRadius.
	int32_t blendRadius, samplingRadius;
};

extern "C" {
    // All strings are UTF-8. Use one fresh context per preset. Destroy the
    // output, then the context (which owns the intermediate nodes).
    HG_API bool readTerrainPresetGrid(const char* json, TerrainPresetGrid* grid, char* error, int32_t capacity);
    HG_API Generator createTerrainPreset(Context ctx, const char* json, const char* modelDirectory,
        int32_t resolution, bool ridge, bool cacheable, char* error, int32_t capacity);
    HG_API bool readTerrainPresetChunk(Generator output, int32_t x, int32_t y,
        float* buffer, int32_t length, char* error, int32_t capacity);

	HG_API const char* smokeTest(const char* data);

	HG_API Context createContext(int32_t workerCount);
	HG_API void destroyContext(Context ctx);

	HG_API Generator createTerrainComponent(Context ctx, CommonSettings commonSettings, TerrainComponentSettings component);
	HG_API Generator createCoordinateGenerator(Context ctx, CommonSettings commonSettings);
	HG_API Generator createWhiteNoiseGenerator(Context ctx, CommonSettings commonSettings);
	HG_API Generator createVoronoiGenerator(Context ctx, CommonSettings commonSettings);
	HG_API Generator createHydraulicErosionGenerator(Context ctx, CommonSettings commonSettings, HydraulicErosionSettings erosionSettings);
	HG_API Generator createErosionFilterGenerator(Context ctx, CommonSettings commonSettings, ErosionFilterSettings erosionSettings);
	HG_API Generator createCoordinateAxisGenerator(Context ctx, CommonSettings commonSettings, CoordinateAxisSettings axisSettings);
	HG_API Generator createScalarNoiseGenerator(Context ctx, CommonSettings commonSettings, ScalarNoiseSettings noiseSettings);
	HG_API Generator createMusgraveGenerator(Context ctx, CommonSettings commonSettings, MusgraveSettings musgraveSettings);
	HG_API Generator createDomainWarpGenerator(Context ctx, CommonSettings commonSettings, DomainWarpSettings warpSettings);
	HG_API Generator createGradientGenerator(Context ctx, CommonSettings commonSettings, GradientSettings gradientSettings);
	HG_API Generator createBlurGenerator(Context ctx, CommonSettings commonSettings, BlurSettings blurSettings);
	HG_API Generator createCombineGenerator(Context ctx, CommonSettings commonSettings, CombineSettings combineSettings);
	HG_API Generator createConstantGenerator(Context ctx, CommonSettings commonSettings, ConstantSettings constantSettings);
	HG_API Generator createSubtractGenerator(Context ctx, CommonSettings commonSettings, SubtractSettings subtractSettings);
	HG_API Generator createMultiplyGenerator(Context ctx, CommonSettings commonSettings, MultiplySettings multiplySettings);
	HG_API Generator createGrenierGenerator(Context ctx, CommonSettings commonSettings, GrenierSettings grenierSettings);
	HG_API Generator createBlenderGenerator(Context ctx, CommonSettings commonSettings, BlenderSettings blenderSettings);
	// Perlin and Brownian Perlin always use the original permutation. They ignore
	// CommonSettings::seed, so that existing terrain keeps its shape.
	HG_API Generator createPerlinGenerator(Context ctx, CommonSettings commonSettings);
	HG_API Generator createBrownianPerlinGenerator(Context ctx, CommonSettings commonSettings);
	HG_API Generator createBPGenerator(Context ctx, CommonSettings commonSettings, BPGeneratorSettings bpSettings);
	HG_API Generator createModelErosionGenerator(Context ctx, CommonSettings commonSettings, ModelErosionSettings modelErosionSettings);
	// Consumers keep their sources alive, so an uncached source may be destroyed
	// first. Destroy a cached source only after its consumers: destroying it cancels
	// its chunk generation, and consumers then read zero from unfinished chunks.
	HG_API void destroyGenerator(Generator generator);

	// Allocate resolution * resolution * getOutputStride(generator) floats.
	HG_API void getChunk(Generator generator, int32_t x, int32_t y, float* buffer);
	HG_API float getPoint(Generator generator, int32_t x, int32_t y);
	// Writes getOutputStride(generator) floats; getPoint remains height-only.
	HG_API void getPointData(Generator generator, int32_t x, int32_t y, float* buffer);
	HG_API int32_t getOutputStride(Generator generator);
	HG_API uint32_t getOutputLayerMask(Generator generator);
	HG_API void requestChunk(Generator generator, int32_t x, int32_t y);
	HG_API void requestPoint(Generator generator, int32_t x, int32_t y);
	HG_API bool probeChunk(Generator generator, int32_t x, int32_t y, float* buffer);
	HG_API bool probePoint(Generator generator, int32_t x, int32_t y, float* point);

	HG_API void getCommonSettings(Generator generator, CommonSettings* outSettings);
	HG_API bool queryModelRequirements(Context ctx, const char* modelPath, GeneratorRequirements* outRequirements);

	HG_API void cleanChunkFromCache(Generator generator, int32_t x, int32_t y);
	HG_API void clearAllCache(Generator generator);
}

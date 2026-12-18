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
// then multiplied by the output generator's CommonSettings::amplitude.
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

struct GeneratorRequirements {
	int32_t resolution = 0;
};

extern "C" {
	HG_API const char* smokeTest(const char* data);

	HG_API Context createContext(int32_t workerCount);
	HG_API void destroyContext(Context ctx);

	HG_API Generator createCoordinateGenerator(Context ctx, CommonSettings commonSettings);
	HG_API Generator createWhiteNoiseGenerator(Context ctx, CommonSettings commonSettings);
	HG_API Generator createVoronoiGenerator(Context ctx, CommonSettings commonSettings);
	HG_API Generator createHydraulicErosionGenerator(Context ctx, CommonSettings commonSettings, HydraulicErosionSettings erosionSettings);
	HG_API Generator createErosionFilterGenerator(Context ctx, CommonSettings commonSettings, ErosionFilterSettings erosionSettings);
	HG_API Generator createBlenderGenerator(Context ctx, CommonSettings commonSettings, BlenderSettings blenderSettings);
	HG_API Generator createPerlinGenerator(Context ctx, CommonSettings commonSettings);
	HG_API Generator createBrownianPerlinGenerator(Context ctx, CommonSettings commonSettings);
	HG_API Generator createBPGenerator(Context ctx, CommonSettings commonSettings, BPGeneratorSettings bpSettings);
	HG_API Generator createModelErosionGenerator(Context ctx, CommonSettings commonSettings, ModelErosionSettings modelErosionSettings);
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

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

struct CommonSettings {
	uint64_t seed;
	float scale;
	float amplitude;
	int32_t resolution;
	bool cacheable;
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
	HG_API Generator createBlenderGenerator(Context ctx, CommonSettings commonSettings, BlenderSettings blenderSettings);
	HG_API Generator createPerlinGenerator(Context ctx, CommonSettings commonSettings);
	HG_API Generator createBrownianPerlinGenerator(Context ctx, CommonSettings commonSettings);
	HG_API Generator createBPGenerator(Context ctx, CommonSettings commonSettings, BPGeneratorSettings bpSettings);
	HG_API Generator createModelErosionGenerator(Context ctx, CommonSettings commonSettings, ModelErosionSettings modelErosionSettings);
	HG_API void destroyGenerator(Generator generator);

	HG_API void getChunk(Generator generator, int32_t x, int32_t y, float* buffer);
	HG_API float getPoint(Generator generator, int32_t x, int32_t y);
	HG_API void requestChunk(Generator generator, int32_t x, int32_t y);
	HG_API void requestPoint(Generator generator, int32_t x, int32_t y);
	HG_API bool probeChunk(Generator generator, int32_t x, int32_t y, float* buffer);
	HG_API bool probePoint(Generator generator, int32_t x, int32_t y, float* point);

	HG_API void getCommonSettings(Generator generator, CommonSettings* outSettings);
	HG_API bool queryModelRequirements(Context ctx, const char* modelPath, GeneratorRequirements* outRequirements);

	HG_API void cleanChunkFromCache(Generator generator, int32_t x, int32_t y);
	HG_API void clearAllCache(Generator generator);
}

#include "HeightmapGenAPI.h"
#include "HeightmapGenContext.h"
#include "Generators.h"
#include <algorithm>
#include <filesystem>

HG_API const char* smokeTest(const char* data) {
	return data;
}

HG_API Context createContext(int32_t workerCount) {
	if (workerCount < 0) {
		workerCount = std::max(1u, std::thread::hardware_concurrency()); 
	}
	return new ContextImpl(workerCount);
}

HG_API void destroyContext(Context ctx) {
	if (ctx) delete ctx;
}

HG_API Generator createCoordinateGenerator(Context ctx, CommonSettings commonSettings) {
	if (!ctx) return nullptr;
	return ctx->registerGenerator(std::make_shared<CoordinateGeneratorImpl>(ctx, commonSettings));
}

HG_API Generator createWhiteNoiseGenerator(Context ctx, CommonSettings commonSettings) {
	if (!ctx) return nullptr;
	return ctx->registerGenerator(std::make_shared<WhiteNoiseGeneratorImpl>(ctx, commonSettings));
}

HG_API Generator createVoronoiGenerator(Context ctx, CommonSettings commonSettings) {
	if (!ctx) return nullptr;
	return ctx->registerGenerator(std::make_shared<VoronoiGeneratorImpl>(ctx, commonSettings));
}

HG_API Generator createPerlinGenerator(Context ctx, CommonSettings commonSettings) {
	if (!ctx) return nullptr;
	return ctx->registerGenerator(std::make_shared<PerlinGeneratorImpl>(ctx, commonSettings));
}

HG_API Generator createBrownianPerlinGenerator(Context ctx, CommonSettings commonSettings) {
	if (!ctx) return nullptr;
	return ctx->registerGenerator(std::make_shared<BrownianPerlinGeneratorImpl>(ctx, commonSettings));
}

HG_API Generator createHydraulicErosionGenerator(Context ctx, CommonSettings commonSettings, HydraulicErosionSettings erosionSettings) {
	if (!ctx || !erosionSettings.baseGeneratorImpl) return nullptr;
	if (!ctx->getGenerator(erosionSettings.baseGeneratorImpl)) return nullptr;
	try {
		Generator gen = ctx->registerGenerator(std::make_shared<HydraulicErosionGeneratorImpl>(ctx, commonSettings, erosionSettings));
		return gen;
	}
	catch (const std::exception&) {
		return nullptr;
	}
}

HG_API Generator createErosionFilterGenerator(Context ctx, CommonSettings commonSettings, ErosionFilterSettings erosionSettings) {
	if (!ctx || !erosionSettings.baseGeneratorImpl) return nullptr;
	if (!ctx->getGenerator(erosionSettings.baseGeneratorImpl)) return nullptr;
	try {
		return ctx->registerGenerator(std::make_shared<ErosionFilterGeneratorImpl>(ctx, commonSettings, erosionSettings));
	}
	catch (const std::exception&) {
		return nullptr;
	}
}

HG_API Generator createScalarNoiseGenerator(Context ctx, CommonSettings commonSettings, ScalarNoiseSettings noiseSettings) {
	if (!ctx) return nullptr;
	try { return ctx->registerGenerator(std::make_shared<ScalarNoiseGeneratorImpl>(ctx, commonSettings, noiseSettings)); }
	catch (const std::exception&) { return nullptr; }
}

HG_API Generator createMusgraveGenerator(Context ctx, CommonSettings commonSettings, MusgraveSettings musgraveSettings) {
	if (!ctx) return nullptr;
	try { return ctx->registerGenerator(std::make_shared<MusgraveGeneratorImpl>(ctx, commonSettings, musgraveSettings)); }
	catch (const std::exception&) { return nullptr; }
}

HG_API Generator createCoordinateAxisGenerator(Context ctx, CommonSettings commonSettings, CoordinateAxisSettings axisSettings) {
	if (!ctx) return nullptr;
	try { return ctx->registerGenerator(std::make_shared<CoordinateAxisGeneratorImpl>(ctx, commonSettings, axisSettings)); }
	catch (const std::exception&) { return nullptr; }
}

HG_API Generator createDomainWarpGenerator(Context ctx, CommonSettings commonSettings, DomainWarpSettings warpSettings) {
	if (!ctx) return nullptr;
	try { return ctx->registerGenerator(std::make_shared<DomainWarpGeneratorImpl>(ctx, commonSettings, warpSettings)); }
	catch (const std::exception&) { return nullptr; }
}

HG_API Generator createGradientGenerator(Context ctx, CommonSettings commonSettings, GradientSettings gradientSettings) {
	if (!ctx) return nullptr;
	try { return ctx->registerGenerator(std::make_shared<GradientGeneratorImpl>(ctx, commonSettings, gradientSettings)); }
	catch (const std::exception&) { return nullptr; }
}

HG_API Generator createCombineGenerator(Context ctx, CommonSettings commonSettings, CombineSettings combineSettings) {
	if (!ctx) return nullptr;
	try { return ctx->registerGenerator(std::make_shared<CombineGeneratorImpl>(ctx, commonSettings, combineSettings)); }
	catch (const std::exception&) { return nullptr; }
}

HG_API Generator createConstantGenerator(Context ctx, CommonSettings commonSettings, ConstantSettings constantSettings) {
	if (!ctx) return nullptr;
	try { return ctx->registerGenerator(std::make_shared<ConstantGeneratorImpl>(ctx, commonSettings, constantSettings)); }
	catch (const std::exception&) { return nullptr; }
}

HG_API Generator createSubtractGenerator(Context ctx, CommonSettings commonSettings, SubtractSettings subtractSettings) {
	if (!ctx) return nullptr;
	try { return ctx->registerGenerator(std::make_shared<SubtractGeneratorImpl>(ctx, commonSettings, subtractSettings)); }
	catch (const std::exception&) { return nullptr; }
}

HG_API Generator createMultiplyGenerator(Context ctx, CommonSettings commonSettings, MultiplySettings multiplySettings) {
	if (!ctx) return nullptr;
	try { return ctx->registerGenerator(std::make_shared<MultiplyGeneratorImpl>(ctx, commonSettings, multiplySettings)); }
	catch (const std::exception&) { return nullptr; }
}

HG_API Generator createGrenierGenerator(Context ctx, CommonSettings commonSettings, GrenierSettings grenierSettings) {
	if (!ctx) return nullptr;
	try { return ctx->registerGenerator(std::make_shared<GrenierGeneratorImpl>(ctx, commonSettings, grenierSettings)); }
	catch (const std::exception&) { return nullptr; }
}

HG_API Generator createBPGenerator(Context ctx, CommonSettings commonSettings, BPGeneratorSettings bpSettings) {
    const char* modelPath = bpSettings.modelPath;
    if (!ctx || !modelPath || !*modelPath) return nullptr;
    try {
        return ctx->registerGenerator(std::make_shared<BPGeneratorImpl>(ctx, commonSettings, bpSettings));
    } catch (const std::exception&) {
        return nullptr;
    }
}

HG_API Generator createModelErosionGenerator(Context ctx, CommonSettings commonSettings, ModelErosionSettings modelErosionSettings) {
	Generator baseGenerator = modelErosionSettings.baseGeneratorImpl;
	const char* modelPath = modelErosionSettings.modelPath;
	if (!ctx || !baseGenerator || !modelPath || !*modelPath) return nullptr;
	if (!ctx->getGenerator(baseGenerator)) return nullptr;
	try {
		return ctx->registerGenerator(std::make_shared<ModelErosionGeneratorImpl>(ctx, commonSettings, modelErosionSettings));
    } catch (const std::exception&) {
        return nullptr;
    }
}

HG_API Generator createBlenderGenerator(Context ctx, CommonSettings commonSettings, BlenderSettings blenderSettings) {
	if (!ctx || !blenderSettings.baseGeneratorImpl) return nullptr;
	if (!ctx->getGenerator(blenderSettings.baseGeneratorImpl)) return nullptr;
	try {
		return ctx->registerGenerator(std::make_shared<SimpleBlenderImpl>(ctx, commonSettings, blenderSettings));
	}
	catch (const std::exception&) {
		return nullptr;
	}
}

HG_API void destroyGenerator(Generator generator) {
	if (generator) {
		generator->getContext()->removeGenerator(generator);
	}
}

HG_API void getChunk(Generator generator, int32_t x, int32_t y, float* buffer) {
	if (generator) generator->getChunk({ x, y }, buffer);
}

HG_API float getPoint(Generator generator, int32_t x, int32_t y) {
	return generator ? generator->getPoint({ x, y }) : 0.0f;
}

HG_API void getPointData(Generator generator, int32_t x, int32_t y, float* buffer) {
	if (generator) generator->getPointData({ x, y }, buffer);
}

HG_API int32_t getOutputStride(Generator generator) {
	return generator ? generator->getOutputStride() : 0;
}

HG_API uint32_t getOutputLayerMask(Generator generator) {
	return generator ? generator->outputLayerMask() : 0;
}

HG_API void requestChunk(Generator generator, int32_t x, int32_t y) {
	if (generator) generator->requestChunk({ x, y });
}

HG_API void requestPoint(Generator generator, int32_t x, int32_t y) {
	if (generator) generator->requestPoint({ x, y });
}

HG_API bool probeChunk(Generator generator, int32_t x, int32_t y, float* buffer) {
	return generator ? generator->probeChunk({ x, y }, buffer) : false;
}

HG_API bool probePoint(Generator generator, int32_t x, int32_t y, float* point) {
	return generator ? generator->probePoint({ x, y }, point) : false;
}

HG_API void getCommonSettings(Generator generator, CommonSettings* outSettings) {
	if (generator && outSettings) *outSettings = generator->getSettings();
}

HG_API bool queryModelRequirements(Context ctx, const char* modelPath, GeneratorRequirements* outRequirements) {
	if (ctx && modelPath && outRequirements) {
		return OnnxGeneratorImpl::queryModelRequirements(modelPath, outRequirements);
	}
	return false;
}

HG_API void cleanChunkFromCache(Generator generator, int32_t x, int32_t y) {
	if (generator) generator->cleanChunkFromCache({ x, y });
}

HG_API void clearAllCache(Generator generator) {
	if (generator) generator->clearAllCache();
}
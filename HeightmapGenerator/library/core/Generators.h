#pragma once
#include "HeightmapGenAPI.h"
#include "ClassicNoise.h"
#include "HeightmapGenContext.h"
#include "onnxruntime_cxx_api.h"
#include <array>
#include <deque>
#include <vector>
#include <unordered_map>
#include <memory>
#include <mutex>
#include <atomic>

// A pixel holds the height and at most one channel per bit of the layer mask.
constexpr int maxOutputStride = 1 + 32;

// Sockets of the erosion and ravine filters. Other generators have only the
// height and possibly the ridge map. Chunks never store the ones after that.
enum class FilterSocket : int32_t {
	Height,
	Ridge,
	Delta, // height added by the erosion or the ravines, in output units
	Phase, // ravine phase in [-pi, pi], Grenier only
};
constexpr int32_t firstExtraSocket = int32_t(FilterSocket::Delta);

struct GeneratorImpl : std::enable_shared_from_this<GeneratorImpl> {
private:
	struct ChunkData {
		std::vector<float> data{};
		bool ready = false;
		bool started = false;
		bool failed = false; // generation threw, so data is all NaN
	};
	std::mutex dataMutex;
	std::condition_variable jobsFinished;
	std::unordered_map<Vec2Int, std::shared_ptr<ChunkData>> cache;
	int32_t jobsInProgress = 0;
	std::atomic<bool> drain{false};

	// A failure may be temporary, such as running out of memory. Reading or
	// requesting a whole chunk tries a failed one again. Point reads do not,
	// because a filter would repeat the failure for every sample.
	std::shared_ptr<ChunkData> requestChunkImpl(Vec2Int pos, bool forceSingleThreaded, bool retryFailed);
	void runChunkJob(Vec2Int pos, std::shared_ptr<ChunkData> chunk, bool alreadyStarted);
	std::shared_ptr<ChunkData> getChunkData(Vec2Int pos, bool forceSingleThreaded, bool retryFailed);
	float pointFromChunk(Vec2Int pos, const std::vector<float>& data) const;

protected:
	ContextImpl* context;
	CommonSettings settings;

	virtual float getHeight(Vec2Int pos) = 0;
	virtual void samplePointData(Vec2Int pos, float* buffer);
	virtual void generateChunkData(Vec2Int chunkPos, float* buffer);

public:
	GeneratorImpl(ContextImpl* ctx, const CommonSettings& settings);
	virtual ~GeneratorImpl();

	void getChunk(Vec2Int pos, float* buffer, bool forceSingleThreaded = false);
	float getPoint(Vec2Int pos, bool forceSingleThreaded = false);
	void getPointData(Vec2Int pos, float* buffer, bool forceSingleThreaded = false);
	int32_t getOutputStride() const;
	virtual uint32_t outputLayerMask() const;
	// Scale of the returned heights. Filters divide their source by it, to work on
	// heights of about 0 to 1. Generators that only move or copy the heights of
	// their source report the source's scale.
	virtual float heightAmplitude() const;
	// Component graphs read outputs by FilterSocket. pixel receives
	// getOutputStride() values. extra receives the sockets from firstExtraSocket
	// up to socketCount(), or is null when nobody reads them.
	virtual int32_t socketCount() const;
	virtual void sampleSockets(Vec2Int pos, float* pixel, double* extra);
	virtual void requestChunk(Vec2Int pos, bool forceSingleThreaded = false);
	void requestPoint(Vec2Int pos, bool forceSingleThreaded = false);
	bool probeChunk(Vec2Int pos, float* buffer);
	bool probePoint(Vec2Int pos, float* point);
	virtual void cleanChunkFromCache(Vec2Int pos);
	virtual void clearAllCache();

	ContextImpl* getContext() const;
	const CommonSettings& getSettings() const;

	Vec2Int pointToChunk(Vec2Int point) const;

	void waitForAll();
	void fastDrain();
};

class CoordinateGeneratorImpl : public GeneratorImpl {
	float getHeight(Vec2Int pos) override;

public:
	CoordinateGeneratorImpl(ContextImpl* ctx, const CommonSettings& settings) : GeneratorImpl(ctx, settings) {}
};

class WhiteNoiseGeneratorImpl : public GeneratorImpl {
	float getHeight(Vec2Int pos) override;

public:
	WhiteNoiseGeneratorImpl(ContextImpl* ctx, const CommonSettings& settings) : GeneratorImpl(ctx, settings) {}
};

class PerlinGeneratorImpl : public GeneratorImpl {
	friend class BrownianPerlinGeneratorImpl;
	std::array<int, 512> permutation;
	float getHeight(Vec2Int pos) override;

public:
	// The settings seed only has an effect when seeded is true. The default keeps
	// the original fixed noise, whatever the seed.
	PerlinGeneratorImpl(ContextImpl* ctx, const CommonSettings& settings, bool seeded = false);
};

class BrownianPerlinGeneratorImpl : public GeneratorImpl {
	std::vector<std::unique_ptr<PerlinGeneratorImpl>> octaves;
	float amplitude;

	const float lacunarity = 2.0f;
	const float persistence = 0.5f;
	const unsigned int octaveCount = 4;

	float getHeight(Vec2Int pos) override;

public:
	BrownianPerlinGeneratorImpl(ContextImpl* ctx, const CommonSettings& settings, bool seeded = false);
};

class VoronoiGeneratorImpl : public GeneratorImpl {
	float getHeight(Vec2Int pos) override;

	public:
		VoronoiGeneratorImpl(ContextImpl* ctx, const CommonSettings& settings);
};

class HydraulicErosionGeneratorImpl : public GeneratorImpl {
	HydraulicErosionSettings hydraulicErosionSettings;
	std::shared_ptr<GeneratorImpl> baseGenerator;

	float getHeight(Vec2Int pos) override;
	void generateChunkData(Vec2Int chunkPos, float* buffer) override;

public:
	HydraulicErosionGeneratorImpl(ContextImpl* ctx, const CommonSettings& settings, const HydraulicErosionSettings& erosionSettings);
};

class ErosionFilterGeneratorImpl : public GeneratorImpl {
	ErosionFilterSettings erosionSettings;
	std::shared_ptr<GeneratorImpl> baseGenerator;

	float getHeight(Vec2Int pos) override;
	void samplePointData(Vec2Int pos, float* buffer) override;
	void generateChunkData(Vec2Int chunkPos, float* buffer) override;
	uint32_t outputLayerMask() const override;

public:
	int32_t socketCount() const override;
	void sampleSockets(Vec2Int pos, float* buffer, double* extra) override;
	ErosionFilterGeneratorImpl(ContextImpl* ctx, const CommonSettings& settings,
		const ErosionFilterSettings& erosionSettings);
};

class ScalarNoiseGeneratorImpl : public GeneratorImpl {
	ScalarNoiseSettings noiseSettings;
	float getHeight(Vec2Int pos) override;
public:
	ScalarNoiseGeneratorImpl(ContextImpl* ctx, const CommonSettings& common,
		const ScalarNoiseSettings& noise);
};

class CoordinateAxisGeneratorImpl : public GeneratorImpl {
	CoordinateAxisSettings axisSettings;
	float getHeight(Vec2Int pos) override;
public:
	CoordinateAxisGeneratorImpl(ContextImpl* ctx, const CommonSettings& common,
		const CoordinateAxisSettings& axis);
};

class MusgraveGeneratorImpl : public GeneratorImpl {
	using Point = ClassicNoise::Point;
	MusgraveSettings musgraveSettings;
	ClassicNoise basis;
	std::shared_ptr<GeneratorImpl> warpX, warpY;
	std::array<double, 16> spectrum{};
	float getHeight(Vec2Int pos) override;
	void samplePointData(Vec2Int pos, float* buffer) override;
	uint32_t outputLayerMask() const override;
public:
	MusgraveGeneratorImpl(ContextImpl* ctx, const CommonSettings& common,
		const MusgraveSettings& musgrave);
};

class DomainWarpGeneratorImpl : public GeneratorImpl {
	DomainWarpSettings warpSettings;
	std::shared_ptr<GeneratorImpl> source;
	std::shared_ptr<GeneratorImpl> warpX;
	std::shared_ptr<GeneratorImpl> warpY;
	float getHeight(Vec2Int pos) override;
	void samplePointData(Vec2Int pos, float* buffer) override;
	uint32_t outputLayerMask() const override;
public:
	DomainWarpGeneratorImpl(ContextImpl* ctx, const CommonSettings& common,
		const DomainWarpSettings& warp);
	float heightAmplitude() const override { return source->heightAmplitude(); }
};

class GradientGeneratorImpl : public GeneratorImpl {
	GradientSettings gradientSettings;
	std::shared_ptr<GeneratorImpl> source;
	float getHeight(Vec2Int pos) override;
public:
	GradientGeneratorImpl(ContextImpl* ctx, const CommonSettings& common,
		const GradientSettings& gradient);
};

// Keeps recently used tiles, because one height depends on thousands of source heights.
class BlurGeneratorImpl : public GeneratorImpl {
	static constexpr int32_t tileSide = 128;
	struct Tile {
		std::once_flag filled;
		std::vector<float> heights;
	};
	std::shared_ptr<GeneratorImpl> source;
	std::vector<double> weights; // center first
	size_t maxTiles;
	std::mutex tileMutex;
	std::unordered_map<Vec2Int, std::shared_ptr<Tile>> tiles;
	std::deque<Vec2Int> tileOrder;

	std::shared_ptr<Tile> findTile(Vec2Int index);
	std::vector<float> computeTile(Vec2Int index) const;
	float getHeight(Vec2Int pos) override;
public:
	BlurGeneratorImpl(ContextImpl* ctx, const CommonSettings& common, const BlurSettings& blur);
	float heightAmplitude() const override { return source->heightAmplitude(); }
	void clearAllCache() override;
};

class CombineGeneratorImpl : public GeneratorImpl {
	CombineSettings combineSettings;
	std::shared_ptr<GeneratorImpl> first;
	std::shared_ptr<GeneratorImpl> second;
	std::shared_ptr<GeneratorImpl> mask;
	float getHeight(Vec2Int pos) override;
public:
	CombineGeneratorImpl(ContextImpl* ctx, const CommonSettings& common,
		const CombineSettings& combine);
};

// Constant, Subtract and Multiply blocks. The Difference and Product components
// are not duplicates: components pass doubles to each other, while these blocks
// round every result to float. Saved presets use both.
class ArithmeticGeneratorImpl : public GeneratorImpl {
	enum class Operation { Constant, Subtract, Multiply };
	Operation operation;
	float value;
	std::shared_ptr<GeneratorImpl> first;
	std::shared_ptr<GeneratorImpl> second;
	float getHeight(Vec2Int pos) override;
	ArithmeticGeneratorImpl(ContextImpl* ctx, const CommonSettings& common,
		Operation operation, float value, Generator first, Generator second);
public:
	ArithmeticGeneratorImpl(ContextImpl* ctx, const CommonSettings& common, const ConstantSettings& s)
		: ArithmeticGeneratorImpl(ctx, common, Operation::Constant, s.value, nullptr, nullptr) {}
	ArithmeticGeneratorImpl(ContextImpl* ctx, const CommonSettings& common, const SubtractSettings& s)
		: ArithmeticGeneratorImpl(ctx, common, Operation::Subtract, 0, s.first, s.second) {}
	ArithmeticGeneratorImpl(ContextImpl* ctx, const CommonSettings& common, const MultiplySettings& s)
		: ArithmeticGeneratorImpl(ctx, common, Operation::Multiply, 0, s.first, s.second) {}
};

class GrenierGeneratorImpl : public GeneratorImpl {
	GrenierSettings grenierSettings;
	std::shared_ptr<GeneratorImpl> source;
	std::shared_ptr<GeneratorImpl> smoothed; // the source itself without blur passes
	std::shared_ptr<GeneratorImpl> slopeX;
	std::shared_ptr<GeneratorImpl> slopeY;
	std::shared_ptr<GeneratorImpl> amplitudeMask;
	void carve(Vec2Int pos, float smoothedHeight, terrainMath::Vec2d slope, float* pixel, double* extra);
	float getHeight(Vec2Int pos) override;
	void samplePointData(Vec2Int pos, float* buffer) override;
	void generateChunkData(Vec2Int chunkPos, float* buffer) override;
	uint32_t outputLayerMask() const override;
public:
	int32_t socketCount() const override;
	void sampleSockets(Vec2Int pos, float* buffer, double* extra) override;
	GrenierGeneratorImpl(ContextImpl* ctx, const CommonSettings& common,
		const GrenierSettings& grenier);
	void clearAllCache() override;
};

class OnnxGeneratorImpl : public GeneratorImpl {
    std::mutex inferenceMutex;
    Ort::Session session;
    Ort::MemoryInfo memoryInfo;
    Ort::IoBinding ioBinding;
    Ort::AllocatorWithDefaultOptions allocator;
    Ort::RunOptions runOptions;

    Ort::AllocatedStringPtr inputLayerName;
protected:
    std::vector<int64_t> inputTensorShape;
    std::size_t inputTensorElements;

    std::vector<float> inputBuffer;
    Ort::Value inputValue;

    Ort::AllocatedStringPtr outputLayerName;
    std::vector<int64_t> outputTensorShape;
    std::size_t outputTensorElements;

    virtual void fillInput(Vec2Int chunkPos) = 0;
    void generateChunkData(Vec2Int chunkPos, float* buffer) override;
    float getHeight(Vec2Int pos) override;

public:
    OnnxGeneratorImpl(ContextImpl* ctx, const CommonSettings& commonSettings, const char* modelPath);

	static bool queryModelRequirements(const char* modelPath, GeneratorRequirements* outRequirements);
};

/// @brief Neural-network powered terrain generator, adapted from "A step towards procedural terrain generation with GANs" 2017 Beckham, Pal
///
/// Paper: https://arxiv.org/abs/1707.03383
/// Github: https://github.com/christopher-beckham/gan-heightmaps
///
class BPGeneratorImpl : public OnnxGeneratorImpl {
    void fillInput(Vec2Int chunkPos) override;

public:
    BPGeneratorImpl(ContextImpl* ctx, const CommonSettings& commonSettings, const BPGeneratorSettings& bpSettings);
};

class ModelErosionGeneratorImpl : public OnnxGeneratorImpl {
    std::shared_ptr<GeneratorImpl> baseGenerator;
    void fillInput(Vec2Int chunkPos) override;

public:
    ModelErosionGeneratorImpl(ContextImpl* ctx, const CommonSettings& commonSettings, const ModelErosionSettings& modelErosionSettings);

};

class SimpleBlenderImpl : public GeneratorImpl {
private:
	struct BlenderChunkData {
		uint8_t flags = 0;
		std::vector<float> mask{};
		std::vector<float> chunk{};
	};
	BlenderSettings blenderSettings;
	std::shared_ptr<GeneratorImpl> baseGenerator;
	std::mutex blenderMutex;
    std::unordered_map<Vec2Int, std::shared_ptr<BlenderChunkData>> maskCache;

    std::shared_ptr<BlenderChunkData> getBlenderChunkData(Vec2Int pos);
	void calculateCorrectionAlongEdge(std::shared_ptr<BlenderChunkData> target, std::shared_ptr<BlenderChunkData> neighbour, Edge edge);
	void correctSharedCorner(std::shared_ptr<BlenderChunkData> northEast, std::shared_ptr<BlenderChunkData> southEast, std::shared_ptr<BlenderChunkData> southWest, std::shared_ptr<BlenderChunkData> northWest);
    void correctSharedBoundary(std::shared_ptr<BlenderChunkData> first, std::shared_ptr<BlenderChunkData> second, Edge edge);
    void applyCorrectionsToChunk(std::shared_ptr<SimpleBlenderImpl::BlenderChunkData> chunkAndMask, float* buffer);

protected:
	float getHeight(Vec2Int pos) override;
	void samplePointData(Vec2Int pos, float* buffer) override;
	void generateChunkData(Vec2Int chunkPos, float* buffer) override;
	uint32_t outputLayerMask() const override;

public:
	SimpleBlenderImpl(ContextImpl* ctx, const CommonSettings& settings, const BlenderSettings& blenderSettings);
	float heightAmplitude() const override { return baseGenerator->heightAmplitude(); }
	void requestChunk(Vec2Int pos, bool forceSingleThreaded = false) override;

	void cleanChunkFromCache(Vec2Int pos) override;
	void clearAllCache() override;
};

#include "Generators.h"
#include "Helpers.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <span>

GeneratorImpl::GeneratorImpl(ContextImpl* ctx, const CommonSettings& settings) : context(ctx), settings(settings) {}

GeneratorImpl::~GeneratorImpl() = default;

uint32_t GeneratorImpl::outputLayerMask() const { return 0; }
int32_t GeneratorImpl::getOutputStride() const { return 1 + std::popcount(outputLayerMask()); }
float GeneratorImpl::heightAmplitude() const { return settings.amplitude; }
int32_t GeneratorImpl::socketCount() const { return getOutputStride(); }

void GeneratorImpl::sampleSockets(Vec2Int pos, float* pixel, double*) {
	getPointData(pos, pixel, true);
}

void GeneratorImpl::samplePointData(Vec2Int pos, float* buffer) {
	buffer[0] = getHeight(pos);
}

void GeneratorImpl::generateChunkData(Vec2Int chunkPos, float* buffer) {
	int32_t stride = std::max(settings.resolution - 1, 1);
	const int32_t outputStride = getOutputStride();
	Vec2Int origin = chunkPos * stride;
	for (int32_t x = 0; x < settings.resolution; x++) {
		for (int32_t y = 0; y < settings.resolution; y++) {
			samplePointData(origin + Vec2Int{x, y},
				buffer + (size_t(x) * settings.resolution + y) * outputStride);
		}
	}
}

void GeneratorImpl::waitForAll() {
	std::unique_lock lock(dataMutex);
	jobsFinished.wait(lock, [this] {
		return jobsInProgress == 0;
	});
}

std::shared_ptr<GeneratorImpl::ChunkData> GeneratorImpl::getChunkData(
	Vec2Int pos, bool forceSingleThreaded, bool retryFailed) {
	auto chunk = requestChunkImpl(pos, forceSingleThreaded, retryFailed);

	std::unique_lock lock(dataMutex);
	jobsFinished.wait(lock, [&chunk] {
		return chunk->ready;
	});

	return chunk;
}

void GeneratorImpl::getChunk(Vec2Int pos, float* buffer, bool forceSingleThreaded) {
	if (!buffer) { 
		return;
	}
	if (settings.cacheable) {
		auto data = getChunkData(pos, forceSingleThreaded, true);
		std::copy(data->data.begin(), data->data.end(), buffer);
		return;
	}
	generateChunkData(pos, buffer);
}

float GeneratorImpl::getPoint(Vec2Int pos, bool forceSingleThreaded) {
	if (settings.cacheable) {
		auto data = getChunkData(pointToChunk(pos), forceSingleThreaded, false);
		return pointFromChunk(pos, data->data);
	}
	return getHeight(pos);
}

void GeneratorImpl::getPointData(Vec2Int pos, float* buffer, bool forceSingleThreaded) {
	if (!buffer) return;
	if (settings.cacheable) {
		auto data = getChunkData(pointToChunk(pos), forceSingleThreaded, false);
		const auto stride = std::max(settings.resolution - 1, 1);
		const auto local = pos - pointToChunk(pos) * stride;
		const size_t index = (size_t(local.x) * settings.resolution + local.y) * getOutputStride();
		std::copy_n(data->data.data() + index, getOutputStride(), buffer);
		return;
	}
	samplePointData(pos, buffer);
}

void GeneratorImpl::runChunkJob(Vec2Int pos, std::shared_ptr<ChunkData> chunk, bool alreadyStarted) {
	if (!alreadyStarted) {
		std::lock_guard lock(dataMutex);
		if (chunk->started) {
			return;
		}
		chunk->started = true;
	}

	bool failed = false;
	std::vector<float> generated(size_t(settings.resolution) * settings.resolution * getOutputStride());
	if (!drain.load(std::memory_order_relaxed)) {
		// Failures must still publish completion and wake consumers. The checked
		// preset API rejects non-finite data before mesh upload.
		try {
			generateChunkData(pos, generated.data());
		} catch (...) {
			std::fill(generated.begin(), generated.end(), std::numeric_limits<float>::quiet_NaN());
			failed = true;
		}
	}
	{
		std::lock_guard lock(dataMutex);
		chunk->data = std::move(generated);
		chunk->ready = true;
		chunk->failed = failed;
		jobsInProgress--;
	}
	jobsFinished.notify_all();
}

std::shared_ptr<GeneratorImpl::ChunkData> GeneratorImpl::requestChunkImpl(
	Vec2Int pos, bool forceSingleThreaded, bool retryFailed) {
	if (!settings.cacheable) return nullptr;

	std::shared_ptr<ChunkData> chunk;
	bool tookOverPendingJob = false;
	{
		std::lock_guard lock(dataMutex);
		auto it = cache.find(pos);
		if (retryFailed && it != cache.end() && it->second->failed) {
			cache.erase(it);
			it = cache.end();
		}
		if (it != cache.end() && (it->second->ready || !forceSingleThreaded || it->second->started)) {
			return it->second;
		}
		if (it != cache.end() && !it->second->started) {
			// Take over the queued job so it can run in this thread without leaving waiters on the old chunk.
			chunk = it->second;
			chunk->started = true;
			tookOverPendingJob = true;
		} else {
			chunk = std::make_shared<ChunkData>();
			cache[pos] = chunk;
			jobsInProgress++;
		}
	}

	if (tookOverPendingJob) {
		runChunkJob(pos, chunk, true);
	}
	else if (context->numThreads() > 0 && !forceSingleThreaded) {
		auto self = shared_from_this();
		context->enqueue([self, pos, chunk] {
			self->runChunkJob(pos, chunk, false);
		});
	}
	else {
		runChunkJob(pos, chunk, false);
	}
	return chunk;
}

void GeneratorImpl::requestChunk(Vec2Int pos, bool forceSingleThreaded) {
	requestChunkImpl(pos, forceSingleThreaded, true);
}

void GeneratorImpl::requestPoint(Vec2Int pos, bool forceSingleThreaded) {
	if (!settings.cacheable) return;
	requestChunk(pointToChunk(pos), forceSingleThreaded);
}

bool GeneratorImpl::probeChunk(Vec2Int pos, float* buffer) {
	if (!settings.cacheable) return false;

	std::shared_ptr<ChunkData> data;
	{
		std::lock_guard lock(dataMutex);
		auto it = cache.find(pos);
		if (it == cache.end() || !it->second->ready) {
			return false;
		}
		data = it->second;
	}
	if (buffer) {
		std::copy(data->data.begin(), data->data.end(), buffer);
	}
	return true;
}

bool GeneratorImpl::probePoint(Vec2Int pos, float* point) {
	if (!settings.cacheable) return false;

	std::shared_ptr<ChunkData> data;
	{
		std::lock_guard lock(dataMutex);
		auto it = cache.find(pointToChunk(pos));
		if (it == cache.end() || !it->second->ready) {
			return false;
		}
		data = it->second;
	}
	if (point) {
		*point = pointFromChunk(pos, data->data);
	}
	return true;
}

void GeneratorImpl::cleanChunkFromCache(Vec2Int pos) {
	std::lock_guard lock(dataMutex);
	cache.erase(pos);
}

void GeneratorImpl::clearAllCache() {
	std::lock_guard lock(dataMutex);
	cache.clear();
}

ContextImpl* GeneratorImpl::getContext() const {
	return context;
}

const CommonSettings& GeneratorImpl::getSettings() const {
	return settings;
}

Vec2Int GeneratorImpl::pointToChunk(Vec2Int point) const {
	int32_t stride = std::max(settings.resolution - 1, 1);
	return Vec2Int(
		((point.x >= 0) ? point.x : (point.x - stride + 1)) / stride,
		((point.y >= 0) ? point.y : (point.y - stride + 1)) / stride
	);
}

float GeneratorImpl::pointFromChunk(Vec2Int pos, const std::vector<float>& data) const {
	const auto stride = std::max(settings.resolution - 1, 1);
	const auto local = pos - pointToChunk(pos) * stride;
	return data[(size_t(local.x) * settings.resolution + local.y) * getOutputStride()];
}

void GeneratorImpl::fastDrain() {
	drain.store(true, std::memory_order_relaxed);
}

float WhiteNoiseGeneratorImpl::getHeight(Vec2Int pos) {
	return whiteNoise(pos.x, pos.y, static_cast<int32_t>(settings.seed)) * settings.amplitude;
}

float CoordinateGeneratorImpl::getHeight(Vec2Int pos) {
	return (pos.x * settings.scale + pos.y * settings.scale) * settings.amplitude;
}

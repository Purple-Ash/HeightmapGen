#include "Generators.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <stdexcept>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {
const Ort::Env& runtimeEnvironment() {
	static const Ort::Env env(ORT_LOGGING_LEVEL_WARNING, "HeightmapGen");
	return env;
}

std::vector<int64_t> checkedShape(const Ort::Session& session, bool output) {
    if (session.GetInputCount() != 1 || session.GetOutputCount() != 1)
        throw std::invalid_argument("Expected one model input and one output");
    auto type = output ? session.GetOutputTypeInfo(0) : session.GetInputTypeInfo(0);
    const auto tensor = type.GetTensorTypeAndShapeInfo();
    auto shape = tensor.GetShape();
    if (tensor.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT || shape.empty()
        || std::any_of(shape.begin(), shape.end(), [](auto n) { return n <= 0; })
        || tensor.GetElementCount() > 100000000)
        throw std::invalid_argument("Expected a fixed-size float tensor");
    if (output && (shape.size() != 4 || shape[0] != 1 || shape[1] != 1 || shape[2] != shape[3]))
        throw std::invalid_argument("Expected a square [1,1,R,R] model output");
    return shape;
}

// Optional HG_ONNX_THREADS limit for benchmarks. Zero keeps the ONNX Runtime default.
int requestedThreads() {
#ifdef _WIN32
	// getenv() would miss a value set by the host process after startup, for example by Unity.
	char value[16]{};
	const DWORD length = GetEnvironmentVariableA("HG_ONNX_THREADS", value, sizeof(value));
	if (length == 0 || length >= sizeof(value)) return 0;
#else
	const char* value = std::getenv("HG_ONNX_THREADS");
	if (!value) return 0;
#endif
	return std::max(0, std::atoi(value));
}

Ort::SessionOptions makeSessionOptions() {
	Ort::SessionOptions options;
	options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_DISABLE_ALL);
	if (const int threads = requestedThreads(); threads > 0) options.SetIntraOpNumThreads(threads);
	return options;
}
}

OnnxGeneratorImpl::OnnxGeneratorImpl(ContextImpl* ctx, const CommonSettings& commonSettings, const char* modelPath)
	: GeneratorImpl(ctx, commonSettings),
	  session(runtimeEnvironment(), std::filesystem::u8path(modelPath).c_str(), makeSessionOptions()),
	  memoryInfo(Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault)),
	  ioBinding(session),
	  inputLayerName(session.GetInputNameAllocated(0, allocator)),
	  inputTensorShape(checkedShape(session, false)),
	  inputTensorElements(session.GetInputTypeInfo(0).GetTensorTypeAndShapeInfo().GetElementCount()),
	  inputBuffer(inputTensorElements),
	  inputValue(Ort::Value::CreateTensor<float>(
		  memoryInfo,
		  inputBuffer.data(),
		  inputBuffer.size(),
		  inputTensorShape.data(),
		  inputTensorShape.size())
	  ),
	  outputLayerName(session.GetOutputNameAllocated(0, allocator)),
	  outputTensorShape(checkedShape(session, true)),
	  outputTensorElements(session.GetOutputTypeInfo(0).GetTensorTypeAndShapeInfo().GetElementCount()) {
	if (outputTensorShape[2] != outputTensorShape[3] || outputTensorShape[2] != commonSettings.resolution) {
		throw std::invalid_argument("Model output resolution does not match the requested resolution");
	}

	ioBinding.BindInput(inputLayerName.get(), inputValue);
}

bool OnnxGeneratorImpl::queryModelRequirements(const char* modelPath, GeneratorRequirements* outRequirements) {
	try {
		Ort::Session session(runtimeEnvironment(), std::filesystem::u8path(modelPath).c_str(), makeSessionOptions());
		checkedShape(session, false);
        const auto outputShape = checkedShape(session, true);
		outRequirements->resolution = static_cast<int32_t>(outputShape[2]);
		return true;
	}
	catch (...) {
		return false;
	}
}

void OnnxGeneratorImpl::generateChunkData(Vec2Int chunkPos, float* buffer) {
	std::lock_guard lock(inferenceMutex);
	fillInput(chunkPos);

	auto outputValue = Ort::Value::CreateTensor<float>(
		memoryInfo,
		buffer,
		outputTensorElements,
		outputTensorShape.data(),
		outputTensorShape.size()
	);

	ioBinding.ClearBoundOutputs();
	ioBinding.BindOutput(outputLayerName.get(), outputValue);

	session.Run(runOptions, ioBinding);

	for (size_t i = 0; i < outputTensorElements; i++) {
		buffer[i] *= settings.amplitude;
	}
}

float OnnxGeneratorImpl::getHeight(Vec2Int pos) {
	const int32_t stride = std::max(settings.resolution - 1, 1);
	const Vec2Int chunkPos = pointToChunk(pos);
	// getChunk will create a new cache entry. Later getPoint calls will be able to reuse the cached data and getHeight will not be called again.
	std::vector<float> chunkData(settings.resolution * settings.resolution);
	getChunk(chunkPos, chunkData.data());
	const Vec2Int localPos = pos - chunkPos * stride;
	if (localPos.x < 0 || localPos.x >= settings.resolution || localPos.y < 0 || localPos.y >= settings.resolution) {
		return 0.0f;
	}
	return chunkData[localPos.x * settings.resolution + localPos.y];
}

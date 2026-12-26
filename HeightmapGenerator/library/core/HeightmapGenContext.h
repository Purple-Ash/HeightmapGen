#pragma once
#include "HeightmapGenAPI.h"
#include "Helpers.h"

#include <condition_variable>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>

struct ContextImpl {
	ContextImpl(uint32_t workerCount = 0);
	~ContextImpl();

	Generator registerGenerator(std::shared_ptr<GeneratorImpl> generator);
	std::shared_ptr<GeneratorImpl> getGenerator(Generator generator);
	void removeGenerator(Generator generator);
	void enqueue(std::function<void()> task);

	uint32_t numThreads() const {
		return workers.size();
	}

private:
	std::mutex generatorsMutex;
	std::unordered_map<Generator, std::shared_ptr<GeneratorImpl>> generators;
	std::mutex queueMutex;
	std::condition_variable queueChanged;
	std::deque<std::function<void()>> tasks;
	bool closing = false;
	std::vector<std::thread> workers;
};

// Constructors validate their settings and inputs. Invalid ones become a null
// handle, because no exception may cross the C API.
template <class Impl, class... Settings>
Generator createGenerator(Context ctx, const CommonSettings& common, const Settings&... settings) {
	if (!ctx) return nullptr;
	try {
		return ctx->registerGenerator(std::make_shared<Impl>(ctx, common, settings...));
	} catch (const std::exception&) {
		return nullptr;
	}
}

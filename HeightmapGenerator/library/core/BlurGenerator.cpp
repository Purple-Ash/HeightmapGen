// The blur that the terrain enhancement demo of Grenier et al. applies before it
// measures slopes. Repeated passes of its filter are merged into one kernel per axis.
#include "GraphInputs.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <stdexcept>
#include <thread>

namespace {

// Weights of a number of filter passes, from the center outward.
std::vector<double> blurWeights(int passes) {
	constexpr double filter[] = {0.090404, 0.241812, 0.335568, 0.241812, 0.090404};
	std::vector<double> full{1.0};
	for (int pass = 0; pass < passes; ++pass) {
		std::vector<double> next(full.size() + 4);
		for (size_t i = 0; i < full.size(); ++i)
			for (size_t k = 0; k < 5; ++k)
				next[i + k] += full[i] * filter[k];
		full.swap(next);
	}
	std::vector<double> weights(full.begin() + full.size() / 2, full.end());
	// The outer weights are far below float precision.
	double tail = 0.0;
	while (weights.size() > 1 && tail + 2.0 * weights.back() < 1e-8) {
		tail += 2.0 * weights.back();
		weights.pop_back();
	}
	double sum = weights[0];
	for (size_t i = 1; i < weights.size(); ++i)
		sum += 2.0 * weights[i];
	for (double& weight : weights)
		weight /= sum;
	return weights;
}

int32_t tileIndex(int32_t coordinate, int32_t side) {
	return coordinate >= 0 ? coordinate / side : -1 - (-1 - coordinate) / side;
}

} // namespace

BlurGeneratorImpl::BlurGeneratorImpl(ContextImpl* ctx, const CommonSettings& common, const BlurSettings& blur)
	: GeneratorImpl(ctx, common), source(resolveInput(ctx, blur.source, true)) {
	if (common.resolution < 2 || blur.passes < 0 || blur.passes > 1000)
		throw std::invalid_argument("Invalid blur settings");
	weights = blurWeights(blur.passes);
	// Enough for every thread to read one row of tiles across its chunk, twice over.
	const size_t threads = std::max<size_t>(ctx->numThreads(), std::thread::hardware_concurrency()) + 1;
	maxTiles = std::max<size_t>(256, 2 * threads * (size_t(common.resolution) / tileSide + 2));
}

float BlurGeneratorImpl::getHeight(Vec2Int pos) {
	const Vec2Int index{tileIndex(pos.x, tileSide), tileIndex(pos.y, tileSide)};
	const auto tile = findTile(index);
	// Tiles may be shared between threads. One of them fills it, and tries again after an exception.
	std::call_once(tile->filled, [&] { tile->heights = computeTile(index); });
	const int64_t x = pos.x - int64_t(index.x) * tileSide, y = pos.y - int64_t(index.y) * tileSide;
	return tile->heights[size_t(x) * tileSide + size_t(y)];
}

std::shared_ptr<BlurGeneratorImpl::Tile> BlurGeneratorImpl::findTile(Vec2Int index) {
	std::lock_guard lock(tileMutex);
	auto& tile = tiles[index];
	if (tile) return tile;
	tile = std::make_shared<Tile>();
	const auto result = tile;
	tileOrder.push_back(index);
	if (tileOrder.size() > maxTiles) {
		tiles.erase(tileOrder.front());
		tileOrder.pop_front();
	}
	return result;
}

std::vector<float> BlurGeneratorImpl::computeTile(Vec2Int index) const {
	const int32_t reach = int32_t(weights.size()) - 1, side = tileSide + 2 * reach;
	const int64_t originX = int64_t(index.x) * tileSide - reach, originY = int64_t(index.y) * tileSide - reach;
	std::vector<float> heights(size_t(side) * side);
	for (int32_t x = 0; x < side; ++x)
		for (int32_t y = 0; y < side; ++y)
			heights[size_t(x) * side + y] =
				source->getPoint({clampedCoordinate(originX + x), clampedCoordinate(originY + y)}, true);

	// Adds weighted rows of one tile width, so that both loops run along memory.
	auto accumulate = [](auto* row, const auto* from, double weight) {
		for (int32_t y = 0; y < tileSide; ++y)
			row[y] += weight * from[y];
	};
	std::vector<double> alongY(size_t(side) * tileSide);
	for (int32_t x = 0; x < side; ++x)
		for (int32_t offset = -reach; offset <= reach; ++offset)
			accumulate(
				&alongY[size_t(x) * tileSide], &heights[size_t(x) * side + reach + offset], weights[std::abs(offset)]);
	std::vector<double> blurred(size_t(tileSide) * tileSide);
	for (int32_t x = 0; x < tileSide; ++x)
		for (int32_t offset = -reach; offset <= reach; ++offset)
			accumulate(&blurred[size_t(x) * tileSide], &alongY[size_t(x + reach + offset) * tileSide],
				weights[std::abs(offset)]);
	std::vector<float> tile(blurred.size());
	std::transform(blurred.begin(), blurred.end(), tile.begin(), [](double height) { return float(height); });
	return tile;
}

void BlurGeneratorImpl::clearAllCache() {
	GeneratorImpl::clearAllCache();
	std::lock_guard lock(tileMutex);
	tiles.clear();
	tileOrder.clear();
}

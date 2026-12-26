// Central differences of source heights, for the filters that follow slopes.
#pragma once
#include "GraphInputs.h"
#include "TerrainMath.h"
#include <vector>

// Heights one sample away on each axis.
struct Neighbors {
	float right, left, up, down;
};
inline Neighbors sampleNeighbors(GeneratorImpl& source, Vec2Int pos) {
	return {source.getPoint(offsetPoint(pos, 1, 0), true), source.getPoint(offsetPoint(pos, -1, 0), true),
		source.getPoint(offsetPoint(pos, 0, 1), true), source.getPoint(offsetPoint(pos, 0, -1), true)};
}

// Heights of a chunk and a one-sample border. Adjacent points share neighbors,
// so this reads the source about once per point instead of five times.
class PaddedHeights {
	size_t side;
	std::vector<float> heights;
	size_t index(int32_t x, int32_t y) const { return size_t(x + 1) * side + size_t(y + 1); }

public:
	PaddedHeights(GeneratorImpl& source, Vec2Int origin, int32_t resolution)
		: side(size_t(resolution) + 2), heights(side * side) {
		for (int32_t x = -1; x <= resolution; ++x)
			for (int32_t y = -1; y <= resolution; ++y)
				heights[index(x, y)] = source.getPoint(offsetPoint(origin, x, y), true);
	}
	float at(int32_t x, int32_t y) const { return heights[index(x, y)]; }
	Neighbors neighbors(int32_t x, int32_t y) const { return {at(x + 1, y), at(x - 1, y), at(x, y + 1), at(x, y - 1)}; }
};

// Slopes of amplitude-normalized heights per scaled world unit. The erosion
// filter subtracts in single precision, the ravines in double. Terrain depends
// on each rounding, so keep both.
inline terrainMath::Vec2d erosionSlope(const Neighbors& n, double amplitude, double scale) {
	const double inverse = 1.0 / (2.0 * amplitude * scale);
	return {(n.right - n.left) * inverse, (n.up - n.down) * inverse};
}
inline terrainMath::Vec2d ravineSlope(const Neighbors& n, double amplitude, double scale) {
	return {
		(double(n.right) - n.left) / (2.0 * amplitude) / scale, (double(n.up) - n.down) / (2.0 * amplitude) / scale};
}

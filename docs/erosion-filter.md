# Procedural erosion filter

`createErosionFilterGenerator` applies Rune Skovbo Johansen's Advanced Terrain
Erosion Filter to any point-sampleable height source on the CPU. Request the
[ridge layer](terrain-layers.md) to receive the matching ridge map, where -1
marks creases and +1 marks ridges.

The filter draws slope-aligned gullies with Phacelle noise. Each octave changes
the gully direction for the next octave, while slope masks, rounding, altitude
fade, and normalization control how strongly the detail appears. The defaults
of `ErosionFilterSettings` follow the reference implementation.

A chunk resolution of at least **65** is a useful starting point.
The filter scale is measured in the scaled terrain coordinate system, so
increasing it makes wider gullies. The source height is normalized by its
generator amplitude before filtering; the final height is multiplied by the
output amplitude. A domain warp counts with the amplitude of its own source. The ridge map is dimensionless and ignores output amplitude.

Native callers can wrap any existing point-sampleable generator:

~~~cpp
CommonSettings baseSettings{seed, 0.02f, 1.0f, 129, false};
Generator base = createBrownianPerlinGenerator(ctx, baseSettings);
CommonSettings outputSettings{seed, 0.02f, 5.0f, 129, true};
ErosionFilterSettings filter{};
filter.baseGeneratorImpl = base;
Generator terrain = createErosionFilterGenerator(ctx, outputSettings, filter);
// Destroy both when finished, then destroy the context.
~~~

The filter keeps its source alive, so an uncached source can be destroyed first.
Keep a cached source until the filter is no longer used: destroying it cancels
its chunk generation, and chunks it had not finished yet would read as zero.

The filter samples the source with a one-point halo for finite-difference
slopes. Its noise is keyed by world cell coordinates and output seed. It stores
no state from neighboring chunks, so request order does not affect output.
The same world-grid border points have identical values in adjacent chunks.
Caching the source is optional. An uncached source avoids storing temporary
source chunks.

This is a visual erosion filter, not a physical water or sediment simulation.
Its cell hash and Brownian Perlin source differ from the shader reference, so
it does not produce pixel-identical images. On this development machine, a
release x64 build produced a 129x129 filtered chunk in about 61 ms with five
octaves, compared with about 2 ms for the unfiltered Brownian Perlin source
(serial, uncached, ten chunks). Cost scales approximately with sample count
and octave count. Lower **Octaves** first when generation time matters most.

See [third-party notices](../THIRD_PARTY_NOTICES.md) for attribution and
license information.

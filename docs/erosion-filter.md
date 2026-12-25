# Procedural erosion filter

The **JohansenErosionFilter** generator applies Rune Skovbo Johansen's Advanced Terrain
Erosion Filter to a Brownian Perlin heightmap on the CPU. Choose it in the Unity
TerrainGen generator selector. The filter also returns a ridge map as an
[extra pixel layer](terrain-layers.md), where -1 marks creases and +1 marks ridges.

For the combined method, select **ErosionWithFilter** in the runtime settings
or **Erosion With Filter** in the Inspector. It needs no preset or model file.
Unity generates Brownian Perlin noise, filters the height field, runs hydraulic
erosion and optionally blends the chunk edges. Adjust **Hydraulic Erosion Settings**
and **Johansen Erosion Filter**, then choose **Apply & Regenerate**.

With the same seed and grid, set **Erosion Iterations** to 0 to see just the
filter or **Filter Strength** to 0 to isolate hydraulic erosion. Keep **Use Blender**
consistent across comparisons. The combined method outputs height only because
hydraulic erosion changes the ridges after filtering.

The filter draws slope-aligned gullies with Phacelle noise. Each octave changes
the gully direction for the next octave, while slope masks, rounding, altitude
fade, and normalization control how strongly the detail appears. All filter
controls are exposed in TerrainGen. The defaults follow the reference
implementation; the source terrain is this project's Brownian Perlin generator.

The **Terrain Common Settings / Scale** value also controls the erosion sampling
coordinates. The Unity component divides this value by 100 before passing it
to the native API, so the component's default of **2** gives a native scale of
**0.02**. A chunk resolution of at least **65** is a useful starting point.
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
Caching the source is optional; the Unity integration uses an uncached source
to avoid storing temporary source chunks.

This is a visual erosion filter, not a physical water or sediment simulation.
Its cell hash and Brownian Perlin source differ from the shader reference, so
it does not produce pixel-identical images. On this development machine, a
release x64 build produced a 129x129 filtered chunk in about 61 ms with five
octaves, compared with about 2 ms for the unfiltered Brownian Perlin source
(serial, uncached, ten chunks). Cost scales approximately with sample count
and octave count. Lower **Octaves** first when generation time matters most.

See [third-party notices](../THIRD_PARTY_NOTICES.md) for attribution and
license information.

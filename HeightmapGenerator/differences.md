# Differences from the original algorithms

Where the ravine, ridge and erosion generators depart from the work they are based
on. Differences are kept because changing them would change terrain that was already
generated and saved.

| Generator | Compared with | Result |
|---|---|---|
| [Grenier](#grenier-ravines) | Paper and the authors' WebGL demo | The first ravine level matches the demo. Smoothing, the second level and crest detail differ |
| [Musgrave](#musgrave-ridged-multifractal) | Book, 3rd edition, pp. 504-505 | The ridged multifractal matches. The point is distorted once, not at every octave |
| [Johansen](#johansen-erosion-filter) | The shader and its mouse-paint variation | The filter matches. Its inputs and some defaults differ |

"Matches" means that the original formulas and this library gave the same result for
the same input and the same random numbers, apart from rounding. The random numbers
themselves always differ, so the same settings never give the same terrain as the
original.

## Grenier ravines

Original: Grenier et al., *Real-time Terrain Enhancement with Controlled Procedural
Patterns*, Computer Graphics Forum 43(1), 2024,
[doi:10.1111/cgf.14992](https://doi.org/10.1111/cgf.14992), and the authors'
[WebGL demo](https://github.com/TerrainEnhancement/TerrainEnhancement.github.io)
(`augmented_terrain`, commit `e0c7597`).

Code: [GrenierGenerator.cpp](library/core/GrenierGenerator.cpp),
[RavineKernel.h](library/core/RavineKernel.h).

### Where the paper and the demo disagree

This library follows the demo in the first three rows, and neither in the last one.

| What | Paper | Demo | Here |
|---|---|---|---|
| Fade at forks | Toward the average of the ravine profile (equation 8) | Toward 0.5 | Toward 0.5 |
| Second level strength | 0.2 of the first (section 4.3) | 0.3 | `secondAmplitudeRatio` defaults to 0.3 |
| Crest strength | Not scaled by the ravine amplitude (equation 10) | Scaled by it | Scaled by it |
| Crest fade | Phase from 0.25π to 0.75π (equation 10) | 0.25π to π | 0.25π to 0.35π |

**Fade at forks.** Where the wave has no clear phase, the height fades to a constant.
The average of the profile depends on `rounding`:

| `rounding` | 0 | 0.01 | 0.1 (default) | 0.5 | 1 |
|---|---|---|---|---|---|
| Average | 0.500 | 0.464 | 0.424 | 0.392 | 0.380 |

With the default rounding, using 0.5 raises the ravine profile by 0.0038 on average
and by at most 0.075, before it is multiplied by the ravine amplitude.

### Different from both

| What | Paper and demo | Here | Effect |
|---|---|---|---|
| Orientation | Follows the slope of a smoothed copy of the terrain. The demo blurs 60 or 5 times, depending on the terrain | Follows the slope of the source as it is | Ravines also turn with small bumps in the source. Smooth the source, or connect `slopeX` and `slopeY`, to avoid it |
| Amplitude map | From drainage and the distance to rivers. On by default in the demo | Optional `amplitudeMask` input, otherwise 1 everywhere | Ravines also appear in valleys and near rivers unless a mask is connected |

### Different from the demo

| What | Demo | Here | Effect |
|---|---|---|---|
| Base height | Where the amplitude map is strong, the smoothed terrain replaces the original | Always the source | Small bumps in the source stay visible under the ravines |
| Second level size | Reuses the kernel width of the first level | Kernel width shrinks with the ravine spacing | Second-level ravines are about a third as long |
| Number of kernels | 20 × frequency over the whole map, about 0.4 per cell at frequency 50 | Exactly one per cell | Fewer patches without a clear ravine: 0.2 % of the area instead of 14 % |
| Crest noise | Simplex noise, fixed frequency 48, octaves summed as they are | Gradient noise at 4 times the ravine frequency, divided by the sum of the octave weights | Finer detail follows the ravine size, and is weaker at the same setting |
| Crest detail | On, factor 0.3 | Off, `crestAmplitude` defaults to 0 | Smooth crests by default |
| Ravine amplitude | 0.04 | 0.12 | Stronger default. Frequencies cannot be compared directly: the demo's is per map, ours per scaled world unit |
| Flat ground | Direction undefined | Ravines run along the x axis | |

A patch counts as having no clear ravine where the fade at forks is more than half.

The width of a kernel (σ = 0.5 / frequency) for the first level, its weight of 1, the
constant c = 24 (equation 7), the rounding, the frequency ratio of 3, the 4 crest
octaves and the profile gradient measured over ±0.001 all match the demo.

### Gabor cutoff

The demo adds up every kernel on the map. This library sums only the 5 × 5 cells around
the sample. A Gaussian never reaches zero, so a kernel just outside this window can
still weigh up to exp(−8), about 0.0003. The field can therefore jump very slightly at
a cell border.

Compared with a 9 × 9 window over a million samples, the ravine profile changed by
0.000007 on average and by at most 0.0016, before the ravine amplitude. That is too
small to see. A wider window or a kernel that reaches zero would remove it, but cost
time or change the terrain.

### Changed for this library

- Everything is computed on the CPU per world position, so chunks match at their borders
  and can be generated in any order.
- Source heights are divided by the source amplitude first.
- The ridge map output (`−cos(phase)`) is an addition.

## Musgrave ridged multifractal

Original: Ebert et al., *Texturing & Modeling: A Procedural Approach*, 3rd edition.
`RidgedMultifractal` is on pp. 504-505, `DistNoise` and `VecNoise` on pp. 450-451. Only
pp. 504-505 were compared line by line for this file.

Code: [MusgraveGenerator.cpp](library/core/MusgraveGenerator.cpp),
[ClassicNoise.h](library/core/ClassicNoise.h).

The octave loop gives exactly the same numbers as the book. The defaults for `hurst`
(1), `offset` (1) and `gain` (2) are the ones the book suggests. The loop here ends once
the weight is 0, which only saves time: every later octave would add 0.

| What | Book | Here | Effect |
|---|---|---|---|
| Distortion | `DistNoise` is a basis function, so a fractal built on it distorts the point again at every octave | The point is distorted once, before the octave loop | Different terrain, without the extra fine wisps. Distorting per octave would need about four times as many noise evaluations |
| Random numbers | The C library's generator | A fixed 64-bit hash of the seed | Different pattern, but the same on every platform |

The book also distorts a point once before a fractal loop, in the `terran` planet shader
(pp. 470-471). That shader is a different function and is not part of this library.

The `warpX` and `warpY` inputs, which replace the built-in distortion, and the ridge map
output are additions.

Musgrave's older
[1998 code](https://engineering.purdue.edu/~ebertd/texture/musgrave/Cloud/fractal.c) is
not the version used here. It suggests a Hurst exponent of 0.9, uses 2D noise and stops
once the weight falls to 0.001.

## Johansen erosion filter

Original: Rune Skovbo Johansen, *Advanced Terrain Erosion Filter* on Shadertoy, in two
versions with the same erosion code but different settings and base terrain:

- [Animated parameters](https://www.shadertoy.com/view/wXcfWn), the version the defaults
  here come from. Compared through a
  [copy](https://gist.github.com/ricecake/a894703c7fb36e980373628f9aa77f6f), because
  Shadertoy blocks automated access.
- [Mouse paint](https://www.shadertoy.com/view/sf23W1), compared with its full source.

The [C# port](https://github.com/lpmitchell/AdvancedTerrainErosion) by Luke Mitchell was
compared as well.

Code: [ErosionFilterGenerator.cpp](library/core/ErosionFilterGenerator.cpp),
[ErosionKernel.h](library/core/ErosionKernel.h).

The Phacelle noise and the whole erosion function match. The shader's own code was
compiled and run next to this library on 900,000 random points, a third of them with
random settings. The largest difference in height or ridge map was below 10⁻¹².

These defaults differ. All others are the same in both versions and here:

| Setting | Animated | Mouse paint | Here |
|---|---|---|---|
| Height offset (`heightOffset`) | −0.65, lowers the whole terrain | 0 | 0 |
| Onset on the source slope (`inputOnset`) | 1.25 | 0.7, needs steeper slopes for full erosion | 1.25 |
| Altitude fade (`valleyAltitude`, `peakAltitude`) | Same as here for its terrain | 0.3 to 0.6 | 0.2 to 0.8 |

The rest of the differences are around the filter, not in it:

| What | Shader | Here | Effect |
|---|---|---|---|
| Source terrain | Its own fractal noise, or hills painted with the mouse | Any generator | The filter also works on other terrain |
| Slopes | Exact derivatives of that terrain | Measured between neighboring samples | Slopes depend on the sample spacing, and very fine bumps are smoothed |
| Source height | The animated version's noise spans at most 0.125 | Divided by its amplitude, so it spans about 1 | The same `strength` is up to 8 times weaker compared with the height of the terrain |
| Random numbers | A fractional-part hash of the cell, without a seed | A 64-bit integer hash of the cell and the seed | Different pattern, similar character |
| Precision | 32-bit | 64-bit | Fewer rounding errors far from the origin |

The shader also returns the slope of the eroded terrain and draws trees and water. The C#
port adds 3D sampling for spherical terrain. None of these are included.

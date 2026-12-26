# Differences from the original algorithms

Where the ravine, ridge and erosion generators depart from the work they are based on.

| Generator | Compared with | Result |
|---|---|---|
| [Grenier](#grenier-ravines) | The authors' WebGL demo and the paper | Matches the demo. The paper itself differs from the demo in four places |
| [Musgrave](#musgrave-ridged-multifractal) | Book, 3rd edition, pp. 504-505 | Matches |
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
[RavineKernel.h](library/core/RavineKernel.h),
[BlurGenerator.cpp](library/core/BlurGenerator.cpp).

The demo's shader was compiled and run next to this library with the random numbers of
this library, on both terrains of the demo and on fractal noise. Heights differed by less
than 0.0003 % of the terrain height on average. Single points can differ more, up to 1 %
on the noise: where the ground is almost flat, rounding decides which way a ravine runs.
[Grenier.cpp](tests/Grenier.cpp) repeats the comparison with a second implementation of
the demo.

### Where the paper and the demo disagree

This library follows the demo.

| What | Paper | Demo and here |
|---|---|---|
| Fade at forks | Toward the average of the ravine profile (equation 8), 0.424 with the default rounding | Toward 0.5 |
| Second level strength | 0.2 of the first (section 4.3) | 0.3, `secondAmplitudeRatio` |
| Crest strength | Not scaled by the ravine amplitude (equation 10) | Scaled by it |
| Crest fade | Phase from 0.25π to 0.75π (equation 10) | 0.25π to π |

### Adapted to an unbounded world

The demo works on one map with a fixed size. This library has no map, so everything the
demo measures per map is a setting:

| What | Demo | Here |
|---|---|---|
| Ravine frequency | Per map: 50 on the first terrain, 35 on the second | `frequency`, per scaled world unit. The default of 6 has no counterpart |
| Blur before measuring slopes | 60 passes on the first terrain, 5 on the second, one pixel apart | `blurPasses`, 60, one world sample apart |
| Number of kernels | 20 × frequency, spread over the map at random | `kernelDensity`, 0.4 per ravine cell on average, which is the first terrain. The second has 0.57 |
| Crest noise frequency | 48 per map on both terrains | `crestFrequencyRatio`, 0.96 times the ravine frequency, which is the first terrain. The second has 1.37 |
| Amplitude map | An image for each terrain. The paper derives it from drainage or takes it from the user | The optional `amplitudeMask` input. Without it the map is 1: ravines appear everywhere and the blurred terrain replaces the source |

Drainage depends on the whole terrain, so this library cannot derive the amplitude map
while it generates separate chunks.

### Remaining differences

- Kernels more than 3 cells away are skipped. They weigh less than 2 × 10⁻⁸.
- The demo's simplex noise adds the wrong corners where two of them are exactly equally
  far. This library picks one of them.
- The demo leaves the direction on flat ground undefined. Here ravines run along the
  y axis.
- Source heights are divided by the source amplitude first.
- Everything is computed on the CPU per world position, so chunks match at their borders
  and can be generated in any order.
- The ridge map output (`−cos(phase)`) and the `slopeX` and `slopeY` inputs, which
  replace the slopes of the blurred terrain, are additions.

## Musgrave ridged multifractal

Original: Ebert et al., *Texturing & Modeling: A Procedural Approach*, 3rd edition.
`RidgedMultifractal` is on pp. 504-505, `DistNoise` and `VecNoise` on pp. 450-451. Only
pp. 504-505 were compared line by line for this file.

Code: [MusgraveGenerator.cpp](library/core/MusgraveGenerator.cpp),
[ClassicNoise.h](library/core/ClassicNoise.h).

`DistNoise` is the basis function of the fractal, so every octave distorts its own point.
With `distortion` 0 the basis is plain noise. The heights are the same as the book's
([Musgrave.cpp](tests/Musgrave.cpp)), and so are the defaults for `hurst` (1), `offset`
(1) and `gain` (2). The loop here ends once the weight is 0, which only saves time: every
later octave would add 0.

The random numbers come from a fixed 64-bit hash of the seed instead of the C library's
generator, so the pattern is the same on every platform.

The `warpX` and `warpY` inputs and the ridge map output are additions. The inputs replace
the built-in distortion and move the point once, before the octaves. The book does that in
the `terran` planet shader (pp. 470-471), a different function that is not part of this
library.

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

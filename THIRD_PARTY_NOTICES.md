# Third-party notices

## Advanced Terrain Erosion Filter and Phacelle Noise

Copyright (c) 2025 Rune Skovbo Johansen.

The erosion filter and Phacelle noise algorithms in
`HeightmapGenerator/library/core/ErosionFilterGenerator.cpp` and
`HeightmapGenerator/library/core/ErosionKernel.h`, including the
extracted cell hash in HeightmapGenerator/library/core/WorldNoise.h, are adapted
from the [original shader](https://www.shadertoy.com/view/wXcfWn) and
[Luke Mitchell's C# port](https://github.com/lpmitchell/AdvancedTerrainErosion)
(copyright (c) 2026 Luke Mitchell). The adapted source files are subject to the
[Mozilla Public License, version 2.0](https://mozilla.org/MPL/2.0/).

Changes include CPU implementation for arbitrary point-sampleable height
sources, finite-difference slopes, a world-coordinate integer cell hash,
chunk halo sampling, and integration with HeightmapGen's generator API.

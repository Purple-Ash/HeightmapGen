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

## JSON for Modern C++ 3.12.0

The terrain preset loader uses [nlohmann/json](https://github.com/nlohmann/json/tree/v3.12.0).

MIT License

Copyright (c) 2013-2025 Niels Lohmann

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

# Terrain pixel layers

Native chunks use interleaved float pixels. Channel 0 is always height:

~~~text
[height0, ridge0, height1, ridge1, ...]
~~~

The optional ridge map is channel 1 when present. Its values are in [-1, 1],
with negative values marking creases and positive values marking ridges.

Set CommonSettings.requestedLayers to HG_LAYER_RIDGE_MAP to request it.
The erosion filter emits it alongside height in its normal output mode.
Generators without a ridge map return height only, even when it is requested.
Blender keeps the exact layer mask and stride of its source and blends every
channel at edges and corners. The old ErosionRidgeMap mode still outputs the
ridge value as channel 0 for compatibility.

After creating a generator, call getOutputStride(generator) and
getOutputLayerMask(generator). Allocate resolution * resolution * stride
floats for getChunk or probeChunk. Pixel (x, y), channel c is at
(x * resolution + y) * stride + c. The stride counts floats per pixel, not
bytes. getPoint and probePoint remain height-only; getPointData writes all
channels for one point into a caller-owned stride-sized buffer.

In Unity, **Output Ridge Map Layer** controls whether to request the extra
channel. **Visualize Ridge Map Layer** controls whether the Erosion Landscape
material uses that channel. If the generator supplies height only, the
visualization uses ridge = 0. The visualization is available for every
generator as the seventh menu choice in the sample scene. It combines height,
slope, procedural grass/soil/rock/snow colors, and optional ridge crests and
drainage-colored creases, inspired by [Rune Skovbo Johansen's terrain
presentation](https://blog.runevision.com/2026/03/fast-and-gorgeous-erosion-filter.html).
It is a Unity material, so its appearance is an adaptation rather than a
pixel-identical rendering of the Shadertoy.

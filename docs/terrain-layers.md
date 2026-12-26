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
channel at edges and corners. Set the filter's outputMode to 1 to output the
ridge value as channel 0 instead of height.

After creating a generator, call getOutputStride(generator) and
getOutputLayerMask(generator). Allocate resolution * resolution * stride
floats for getChunk or probeChunk. Pixel (x, y), channel c is at
(x * resolution + y) * stride + c. The stride counts floats per pixel, not
bytes. getPoint and probePoint remain height-only; getPointData writes all
channels for one point into a caller-owned stride-sized buffer.

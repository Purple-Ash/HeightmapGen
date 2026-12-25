# Terrain graph editor and native scalar fields

Run the Python editor from the repository root:

```powershell
py -m pip install Pillow
py tools/terrain_graph_editor.py
```

Python's Tkinter is also required (included with the standard Windows Python
installer). The editor looks for a freshly built
`HeightmapGenerator/build/Release/HeightmapGen.dll` first, then the Unity plugin
DLL. Rebuild the native library after changing the graph generators.

The editor opens with an example graph: seeded fBm terrain, two independent
low-frequency signed noise fields, a two-dimensional domain warp, and a
Grenier-style ravine node. Drag from an output dot to an input dot to connect
nodes. Right-click an input dot to disconnect it. Select a node to edit its
parameters. Connect the final generator to the permanent **Output** block;
this is the source used by PNG export. Save and open graphs as JSON. The editor
adds an Output block when it opens an older graph that directly selected a
generator as its output.

Click **?** in the top-right corner of any block for a short explanation and
its main equations. A prime (′) marks an updated value, Σ means a sum, and
^ raises a number to a power. The [block reference](terrain-blocks.md)
gives the full calculations. Click **?** again, click elsewhere, or press
**Esc** to close the help. The inspector keeps your selection and edits.

Click the Output block to show export settings inside its inspector. The
inspector stays on that block until you click a different block; panning empty
canvas or moving the pointer does not close it.
The settings area has its own vertical scrollbar so it cannot cover the square
3D terrain view below it. The 3D view rotates slowly around the
vertical axis. It samples the Output block directly at the current chunk
resolution, chunk counts, and start coordinates; changing these fields
automatically rebuilds the mesh. The default 127-sample chunks in a 2 × 2
grid give 253 × 253 mesh vertices because shared border samples appear once.
On Windows, the embedded OpenGL viewer draws every mesh vertex and targets
30 frames per second. A software fallback uses a 97 × 97 display mesh.
The 3D preview allows up to one million vertices; this limit does not affect
PNG export. The preview represents the same deterministic terrain as export.

**Vertical scale** above the 3D view multiplies raw height differences. At
the default 1×, a height difference of 0.1 occupies 5% of the longest side
of the mesh, which spans two scene units. The viewer centers the terrain
vertically without stretching its heights to [0, 1]. For very tall terrain
the camera zooms out uniformly to keep the whole mesh visible.

Drag the slider from 0.1× to 10×, type a value from 0.001 to 10000, or click
**Reset** for 1×. The scale stays fixed across graphs until you close the
editor. Adjusting it reuses the loaded terrain and leaves exported data
and node thumbnails unchanged.

Use the mouse wheel to zoom around the pointer. Left-drag empty canvas to pan;
middle mouse drag and Space-drag also work. Scrollbars also move the view. Blocks
can be placed outside the initial viewport, including at negative graph
coordinates. Right-click empty canvas to choose a block type and place it at
the pointer.

Each terrain block displays a small preview sampled from two by two chunks at the
current start chunk coordinates. Click **Refresh previews** after changing the
start coordinates. One channel appears in grayscale. Two channels appear as
red and green with blue set to zero. Three or more appear as RGB using only
the first three channels. Each channel is scaled independently for display;
this scaling does not change generator values or exported data. A disconnected
block shows a connection hint in place of its preview.

## Input and Scalar Math

Select **Input** and set **Value** to try a new seed. Click **Apply**.
Clear Value to use **Default** again. Save stores both the default and any
explicit value. Chunk processing graphs also need **Refresh previews**.
Presets 01–21 expose a single integer named **Seed**. Where generators
need different seeds, Scalar Math adds offsets to reproduce the original
patterns at the default.

[22-multiInputNoise.json](../HeightmapVisualizer/Assets/StreamingAssets/Presets/22-multiInputNoise.json)
mixes two Brownian noise fields. **BaseSeed** and **DetailSeed** control them
independently. Set **Blend** to 0 for the base alone or 1 for the detail alone.

Use **Add block → Scalars → Input** for an older graph. Add named integer or
float rows in its inspector. Names start with a letter or underscore and can
also include digits. Drag a purple square to a generator's **seed** socket.
Use **All numeric sockets** to expose other parameters, including teal float
sockets for scale and amplitude. A right-click disconnects a socket and restores
the local parameter. You can reuse the same number on many nodes. A number is
evaluated once per graph. Round sockets carry sampled fields, including the
output of **Constant value**.

For example, wire **Seed** to one noise block and to **Scalar Math → a**.
Choose **add** and enter 61 for **b**. Wire **result** to a second noise
block. A seed of 42 now gives 42 and 103. You can chain these operations.

* **Absolute** takes only **a** and preserves its type. For example, −17 becomes
  17 and −0.25 becomes 0.25. Applying Absolute removes the **b** connection.
  The smallest signed 64-bit integer produces an overflow error.
* Both types support add, subtract, multiply and divide. Integer division
  truncates toward zero. Zero divisors are rejected.
* Integers also support remainder, AND, OR, XOR and left and right shifts
  by 0–63 bits. Right shift preserves the sign. Add, subtract, multiply and
  left shift wrap at 64 bits. Inputs are signed 64-bit integers. Hydraulic
  erosion and ordinary integer parameters require signed 32-bit results.
* Each node's optional `scalars` map connects a parameter name to a pair
  of source ID and output name, for example `"scalars": {"seed": ["input", "Seed"]}`.
  The original `params` remain available when a wire is removed.

Rebuild the native DLL after updating and restart Unity. The Unity Inspector,
runtime controls and Research Capture discover the named inputs from each
preset. See [the capture guide](research-capture.md).

## Modular graphs and output sockets

The [reconstruction guide and comparisons](reconstructions/README.md) include
the original blocks, editable graphs and error maps for all three techniques.
Use **Fit graph** for an overview and zoom in to read the socket labels. The
**Add** menu groups the new components with the original blocks by purpose.
Choose a specific socket in **Preview** to isolate it in grayscale. **Signed**
centers zero at mid-gray. Neither control changes the wires or exported values.

Each round socket carries one scalar per sample. **Height** on each of the three
generators gives the complete terrain. **Ridge** is a separate visualization
field. **Delta** on Grenier and Johansen gives the signed change in output
units, including any height offset. Grenier also exposes **phase** in radians.
Musgrave generates a surface directly and has no separate base to subtract.

Connect any scalar to **Output → height** and optionally another to **ridge**.
The rotating mesh uses height. With the ridge connection and export option
enabled, the native buffer contains interleaved pairs `[height, ridge]`.
Otherwise the stride is one. A ridge can still be used internally as a mask
or as height when the exported ridge layer is disabled.

Version 1 saves use `inputs` to identify source blocks. An optional parallel
`ports` map selects their output sockets by name. For example, the following
Output block displays only erosion and takes the ridge from a different node.

```json
{
  "id": "output", "type": "output", "x": 900, "y": 120,
  "inputs": {"source": "erosion", "ridge": "mountains"},
  "ports": {"source": "delta", "ridge": "ridge"}
}
```

An unspecified socket uses the first output. Older Output connections without
an explicit socket still pass through the generator's optional layers.
Domain Warp can also preserve extra layers. World coordinates are implicit and
the noise generators sample them directly. Optional World X and World Y blocks
expose either coordinate as a scalar field for graph wiring. The domain warp evaluates its source
at `(x + strengthX * warpX(x,y), y + strengthY * warpY(x,y))` using bilinear
interpolation of the source's integer-grid samples. Warp inputs are optional;
signed noise with different seeds is the usual choice. A slope X or Y node
computes a central difference of any scalar source. The Grenier node measures
the slopes of its blurred height input, unless both slope inputs are connected.

**Johansen erosion** implements Rune Skovbo Johansen's (Runevision)
[erosion filter](erosion-filter.md). You can swap it with **Grenier ravines**
in the graph. The combine node adds, multiplies, or mixes two fields; its optional
mask is a float field in `[0, 1]`. Graphs are directed and cycle-free.
The editor also exposes the existing Perlin, Brownian, Voronoi, and white-noise
sources. Legacy Perlin and Brownian use a seeded permutation when a seed wire is connected.
Seed zero or an unwired legacy block preserves the original permutation.

The native `createTerrainComponent` factory uses the input, output and
parameter order in [terrain_components.py](../tools/terrain_components.py).
Seed, scale and amplitude use `CommonSettings`. A component graph evaluates
shared nodes once per sample in dependency order. Intermediate values use
double precision to preserve derivatives and octave feedback. Terrain buffers
remain float32. Each chunk has its own scratch space and can reuse three
columns of a scalar base when computing central differences at chunk edges.

## Musgrave ridges

Open [warped_musgrave.json](../tools/examples/warped_musgrave.json), or add
**Musgrave ridges** and connect it directly to **Output**. Leave both warp
inputs empty for the built-in distortion. Set **distortion** to zero for
the unwarped ridged multifractal. Both modes move continuous coordinates, so
the warp needs no heightmap interpolation.

The implementation combines two procedures published separately by F. Kenton
Musgrave in *Texturing & Modeling: A Procedural Approach*, 3rd ed. See
[DistNoise and VecNoise, pp. 450–451](https://mutantstargoat.com/~nuclear/tmp/texturing_and_modelling_procedural_approach.pdf#page=482)
and [RidgedMultifractal, pp. 504–505](https://mutantstargoat.com/~nuclear/tmp/texturing_and_modelling_procedural_approach.pdf#page=536).

1. Multiply the world sample coordinates by **scale** and start on the z = 0
   plane. Connecting **warp x** or **warp y** moves this point once by
   **distortion** times the connected scalar fields. Missing components are
   zero. The displacement is in noise coordinates, so a field value of 1
   moves the sample by `distortion / scale` world samples.
2. The first octave starts with weight 1. Without connected warps, each octave
   samples its noise at `point + distortion * vector(point)`. The three
   components of `vector` sample the same noise at offsets of 0.5, 3.83 and
   8.27 along all axes. The next octave starts from the unmoved point.
   Each octave computes `signal = weight * (offset - abs(noise))²`. It adds
   `signal * frequency^(-hurst)` to the height. The next weight is
   `clamp(gain * signal, 0, 1)`. The first frequency is 1 and **lacunarity**
   multiplies both frequency and coordinates for the next octave.
3. **Amplitude** multiplies the raw sum, which can exceed 1. The optional
   visualization layer maps the first octave's signal from [0, 1] to
   [-1, 1] after clamping. This extra channel is specific to this editor.

The defaults use Musgrave's H = 1, offset = 1 and gain = 2, with six octaves,
lacunarity 2 and distortion 1. Lower **hurst** brings out more fine detail.
Lower **gain** suppresses fine detail away from ridges. The native factory
is `createMusgraveGenerator` with `MusgraveSettings` and accepts 1–16 octaves.

The basis follows [Ken Perlin's classic noise3](https://mrl.cs.nyu.edu/~perlin/doc/oscar.html)
with cubic interpolation and a 256-cell permutation table. Each generator
builds its tables deterministically from the 64-bit seed. This changes the
specific landscape relative to a historical random table. All octaves reuse
the same table. With integer lacunarity and built-in distortion the field
repeats every 256 noise units along each axis.

## Export

Set chunk resolution and counts in the editor and click **Export PNG**. A grid
of `chunks_x` by `chunks_y` chunks with resolution `R` produces an image of
`(chunks_x * (R - 1) + 1)` by `(chunks_y * (R - 1) + 1)` pixels. Shared border
samples are stored once. Set **Workers** to generate independent chunks in
parallel (default 4); completion order does not change the terrain. The height
image is a normalized 16-bit grayscale PNG. A companion JSON file records
the original minimum and maximum height so
the values can be reconstructed. If the selected generator exposes a ridge
layer, **Export ridge map** writes a second 16-bit PNG with `[-1, 1]` mapped
to `[0, 65535]`. A node that has only height output does not need to carry a
ridge layer.

The same export works without the editor:

```powershell
py tools/terrain_graph.py tools/examples/warped_grenier.json terrain.png --resolution 129 --chunks-x 3 --chunks-y 2
```

Use `--dll PATH` to select another built DLL. Run `py tools/terrain_graph.py
--help` for all options. On Linux, invoke the scripts with `python3` and pass
the path to `libHeightmapGen.so` with `--dll`.

All new scalar nodes evaluate from world position, seed, and immutable inputs.
Their output is independent of chunk request order. The existing erosion filter
also follows this rule. The Grenier node computes the same ravines as the WebGL
demo of [Grenier et al., 2024](https://doi.org/10.1111/cgf.14992), with random
numbers that belong to world cells instead of one image. Heights are blurred
before the slopes are measured. The optional mask takes the place of the demo's
amplitude map. [differences.md](../HeightmapGenerator/differences.md) lists what
remains different.
Domain warping uses bilinear integer-grid source sampling; finer source detail
may require a smaller coordinate step in a future API.

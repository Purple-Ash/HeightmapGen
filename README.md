# HeightmapGen
Analysis of algorithms for generating realistic terrain height maps in real time

## JSON presets and study captures

In the Python editor choose **Save to Unity**. In the Unity visualizer select
**GraphPreset** and apply a preset. For a fixed-camera comparison use
**Tools → Terrain → Research Capture** in Edit Mode.
See [Research capture](docs/research-capture.md) for its settings.
To benchmark generators use **Tools → Terrain → Time Capture**, described in
[Time capture](docs/time-capture.md).
See the [workflow, build and test instructions](docs/terrain-presets.md).

## Unity BP visualizer

In the `TerrainGen` component, select `BPGenerator` as the generator type.
Place your ONNX model in `HeightmapVisualizer/Assets/StreamingAssets` and set 
**BP ModelPath** to its filename. Set **Resolution** to match the model's output resolution.

The Unity `Assets/Plugins` folder needs a current `HeightmapGen.dll`, along with its ONNX Runtime DLL dependencies.

## Procedural erosion filter

Choose **ErosionWithFilter** in Unity to run the Johansen filter followed by
hydraulic erosion without a JSON preset. **JohansenErosionFilter** applies just
the procedural filter.
The native DLL also exposes **createErosionFilterGenerator** for point-sampleable
sources. See [settings and performance notes](docs/erosion-filter.md).
The Unity **Erosion Landscape** visualization works with every generator;
see [pixel layers and stride](docs/terrain-layers.md). Terrain graphs are saved as
JSON [presets](docs/terrain-preset-format.md).

## Terrain graph editor

The [Python terrain graph editor](docs/terrain-graph.md) connects scalar noise,
domain warp, slope, erosion filter, Grenier-style ravines, and combine nodes.
It exports a stitched 16-bit PNG for any requested chunk grid. Run
`py tools/terrain_graph_editor.py` after building the native DLL and installing
Pillow.

## Dev-container

Running in dev-container: `.devcontainer/` includes a Dockerfile that will automatically set up a Debian environment with C++ toolchain already installed. Requires dev containers capable IDE (or manual tinkering with Docker)

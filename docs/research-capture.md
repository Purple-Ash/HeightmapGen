# Research capture

Open **SampleScene** in the Unity Editor, stop Play Mode and choose **Tools → Terrain → Research Capture**. The first run selects the five study graphs, BPGenerator, Model Erosion and the seven visualization prefabs in the scene. The default **Generate 196 PNGs** button renders four shared views at 1920 × 1080. The number changes with your selections.

## Configure and run

1. Select the JSON files and visualizations to compare. The lists come from `Assets/StreamingAssets/Presets` and the scene's visualization controller. Keep visualization components on prefab assets so profiles can reference them across sessions.
2. Under **Shared cameras → Camera mode**, choose **Classic** for a configurable count and azimuth range or **Right Angles** for exactly four views at 0°, 90°, 180° and 270° around Unity's Y axis, in that order. Both modes use the same seeded elevations above horizontal, distance (100 world units by default), target height and field of view. Set equal elevation limits to lock the pitch. **Randomize** changes only the seed. Switching back to Classic restores its count and azimuth range. Older profiles open in Classic.
3. Choose the reference graph under **Match graph**. It sets the X/Z footprint even when excluded from rendering. **Check dimensions and X / Z spacing** shows sample counts, spacing and the vertical multiplier for each source. Field of view, distance and lighting apply to all images. Disable **Use available ridges** for a height-only comparison.
4. Choose one selected generator and visualization and click **Preview cameras**. Preview generates the full terrain and shows up to 16 poses at reduced image resolution. Inspect the oblique views for exposed boundaries. Raw edge differences above 0.000001 trigger a warning. A shared border keeps the first height in row-major chunk order.
5. **Save profile…** stores a Unity asset. Select it in the toolbar to load a working copy. **Reload** discards edits to that copy. **Open run…** restores settings from a previous `private/profile.json`. Both use the current graph files, model weights and prefab assets. Keep those versions with the study to reproduce it.
6. Click **Generate**. The Editor builds one terrain at a time in a separate preview scene. A blended hydraulic request may compute nine neighboring chunks before the first image. Cancellation waits for the current native read. Interrupted output stays under `incomplete`. **Show last run** reveals the completed folder.

## Graph inputs

For the single-chunk presets, select **Research-Profile-SingleChunk** or
**Research-Profile-SingleChunk-BP** in `Assets/Prefabs`. The Inspector shows
a **Seed (int)** field for each generator in that profile. After changing a
profile asset, click **Reload** in Research Capture if it is already open.

For **22-multiInputNoise.json**, **BaseSeed** controls the broad hills and
**DetailSeed** controls the finer features. **Blend** sets the share of the
detail layer, from 0 to 1. Its default of 0.3 mixes in 30% detail.

Under each selected generator, edit **Seed (int)** or any other declared inputs.
Press Enter or leave the field to commit the edit. **Reset** follows the saved
graph value again. An input without a saved value uses its declared default.
These controls change the terrain independently of **Camera seed**.

Profiles remember overrides by file, input name and type. Preview and Generate
use the same overrides. The private archive includes the graph with the effective
inputs for each generator. The original preset files stay unchanged.

## Set height per generator

In **Generators**, check a preset to show **Scale (height units)** and its graph inputs below the filename. Uncheck it to hide those controls. Scale corresponds to **Height Units** in the interactive GraphPreset viewer. Each generator follows **Default height units** (45 initially) until edited. **Reset** on a row makes it follow the default again. Changing the default leaves custom values alone.

The profile keeps overrides by filename even when you deselect or reorder sources. **Save profile…** and **Open run…** preserve the values. Older runs use their saved shared value. A renamed file starts with the default. These settings affect previews and exports without editing the graph, model, interactive scene or camera poses.

## Scale and AI inputs

Graphs 01–05 and the two BPGenerator presets use 4 × 4 chunks of 512 samples, starting at (−1, −1). Both Model Erosion presets use 16 × 16 chunks of 128 output samples, starting at (−4, −4). The native model receives an additional 15-sample input margin. These origins add equal borders around the original study area and keep the same terrain center. The small example graphs 06 and 11–14 keep their original grids.

Both grids supply 2,048 samples per axis before stitching. Adjacent chunks share a border, leaving 2,045 unique vertices per side for the graphs and BPGenerator and 2,033 for Model Erosion. The default reference spans 2,044 intervals × 0.1 = 204.4 world units. Research Capture automatically sets the spacing to the reference span divided by each source's interval count on each axis. For Model Erosion this is 204.4 / 2,032 units per step. PNG dimensions are independent of these grids.

The mesh remains centered at X = Z = 0. Each raw height is multiplied by its generator's height units × 0.1. For example, 45 gives a multiplier of 4.5 and 90 gives 9. Changing height also changes slopes. Preview tall terrain to check framing. No per-image height normalization or camera fitting occurs.

| File | Method |
|---|---|
| `07-BPGenerator.json` | Independent tiles from `best_step6126.onnx`, seed 0. Tile boundaries may be visible. |
| `08-Model-Erosion.json` | `erosion_model.onnx` with the viewer's unit-amplitude Brownian input, seed 0, scale 0.0005. The central region has low relief. |
| `09-BPGenerator-blended.json` | Optional BP variant with Blender radius 10 and edge sampling radius 4. |
| `10-Model-Erosion-noise.json` | Optional learned erosion with the noise parameters of graph 01, seed 42, scale 0.003. The native sampling grid still differs from graph 01. |

The default comparison preserves each recipe. Graphs 01 and 02 use different hydraulic padding (160 and 150) as well as different blending, so their differences cannot be attributed solely to blending. Treat the four views of any source as repeated observations of that terrain.

## Output and replay

Relative folders resolve from the Unity project root. Every run creates a new UTC-stamped folder under `StudyCaptures` by default. **Descriptive filenames** is on by default. The pattern is `<generator>-<visualization>-<camera number>.png`, for example `erosion-Erosion_Landscape-01.png` or `BPGenerator-Grayscale-02.png`. Camera numbers start at 01 for each combination. The generator name omits its numeric menu prefix and JSON suffix. Spaces become underscores. The batch checks for duplicate names before generating terrain.

For a blind study, switch off **Descriptive filenames** and share only `images`. Loading an earlier run restores its saved camera distance and naming preference. Check these settings before rendering with the expanded grids.

- `private/generation_times.csv` contains one row per completed generator. The `generation_seconds` column sums elapsed time inside the serial chunk reads for that source. This includes native computation, inference, any neighboring terrain required for blending, and returning and checking the sample buffers. It excludes validation of the profile, graph and model loading, task scheduling, progress updates, stitching, mesh construction, visualization, rendering and file I/O. Each row is flushed before the first visualization. Previews do not write files.
- The timing CSV also records the requested chunk counts, resolution per chunk, stitched sample dimensions and graph and height hashes. The same duration is stored in `private/metadata.json` as `sources[].generationSeconds`. Camera and visualization counts do not multiply generation time. The duration is one observation on the capture machine. Repeat runs on the same hardware for performance comparisons.
- `private/mapping.csv` links PNGs to the generator, visualization, one-based pose index, angles, camera seed, spacing and hashes. The `height_units` column records the effective viewer setting and `height_scale` records its world-space multiplier. Both values also appear per source in `private/metadata.json`.
- `private/cameras.json` contains the exact positions and rotations. All sources use this one list. The saved seed reproduces the poses on the same Unity runtime.
- `private/profile.json` and `private/metadata.json` record settings, effective bounds, sample grids, ridge availability, maximum raw seams, hashes and renderer details. Model weights stay in StreamingAssets.
- Each graph snapshot has a stitched `.f32` with X varying fastest. The corresponding `.chunks.f32` keeps duplicate borders in chunk rows with X changing first, then Z. Each native chunk stores Z varying fastest, with height then optional ridge per sample. All values are little-endian float32.

For automated checks, start a separate Unity process with graphics enabled and `-batchmode -quit -projectPath "<project>" -executeMethod ResearchCaptureChecks.Run`. Use `TerrainResearchCapture.RenderPilot` for one 640 × 360 view per combination or `TerrainResearchCapture.RenderDefault` for the default full batch. **Tools → Terrain → Render study batch** remains the separate strict, fixed-material workflow.

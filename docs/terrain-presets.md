# From the Python editor to Unity

## Quick start

1. Run `py tools/terrain_graph_editor.py` from the repository root. Open `HeightmapVisualizer/Assets/StreamingAssets/Presets/14-hydraulic-blended.terrain.json`. Click **Refresh previews** for the hydraulic, Blender and Output thumbnails and the final 3D surface.
2. Select the hydraulic erosion block. Try setting iterations to 0 and refreshing, then 2 and refreshing. Select **Chunk Blender** to edit the smoothing radius and edge sampling depth. Use **Save to Unity** to save a new file under `StreamingAssets/Presets`. Use a new name to preserve the example.
3. In the Unity project's SampleScene choose **GraphPreset** in the runtime settings. Use the arrows to select a JSON file or type an absolute path. **Apply & Regenerate** or **R** reloads the file. The Inspector and runtime panel show the selected graph’s input fields. Edit **Seed (int)** and regenerate to change the terrain, or use **Reset** to restore the saved value. The Inspector also accepts a preset filename. A desktop build reads its own copy of StreamingAssets.
4. To render a controlled set, edit `Assets/StreamingAssets/TerrainStudy.json` in the Unity project. In Edit Mode use **Tools → Terrain → Render study batch**. This command uses its own preview scene. It leaves the open scene and the interactive camera alone.

**Save** and **Save to Unity** both write complete editable graphs. PNG export produces a normalized grayscale image with a metadata sidecar. Unity expects the graph. Use different filenames for graphs and PNGs.

## New blocks

The **Chunk processing** menu adds four options. Adding one upgrades the file to version 2. Version 1 graphs still load directly. When a chunk stage feeds Output, use **Refresh previews** after changing the graph or sampling window. Chunk stages and downstream math show the first chunk at the configured origin. They sample at the actual Output resolution before reducing the image for display. The 3D mesh uses the full preview window. Ordinary scalar blocks keep their automatic thumbnails.

| Block | Input | Placement |
|---|---|---|
| Hydraulic erosion | A scalar height with positive source amplitude | Math, Chunk Blender or Output |
| AI erosion | A scalar height graph with the range expected by the model | Math, Chunk Blender or Output |
| BP generator | Seed and model filename | Math, Chunk Blender or Output |
| Chunk Blender | One generator, including a chunk stage | Math or Output |

For example, connect two scalar branches to **Combine**, then pass the result through **Hydraulic erosion → Chunk Blender → Output**. Combine mixes fields. Blender smooths seams with a 3 × 3 neighborhood and carries the source layers. A ridge from a different branch can be paired with height using **Pack layers** before Blender. Hydraulic and learned erosion emit only height. Chunk stages cannot feed a point-sampled warp or an independent Output ridge input. The legacy Blender toggle is ignored for presets.

### Math after erosion or blending

Open [06-erosion-difference.terrain.json](../HeightmapVisualizer/Assets/StreamingAssets/Presets/06-erosion-difference.terrain.json) for a signed difference map. It connects the original height to **Subtract → first** and the eroded, blended height to **second**. Positive values show terrain that was removed and negative values show terrain that was added. The signed thumbnail centers zero at gray. To isolate erosion alone, connect the hydraulic output directly to **second**.

**Subtract, Multiply, Combine, Add, Product, Difference, Absolute, Clamp, Power and Smoothstep** accept chunk inputs and can be chained. Use **Combine** to mix two heights with a constant factor or a connected mask. Math uses height only, including when a Blender also carries ridge data. Each branch can contain one Blender. Blending after the math is useful when a branch still has seams.

Chunk math reads corresponding samples from the same chunk on each branch. This preserves both copies of a shared edge until blending. Warps, gradients and other operations that query arbitrary positions still need point-sampled inputs. Place them before chunk processing.

Keep the trained `.onnx` files in `HeightmapVisualizer/Assets/StreamingAssets` and select a filename in the block. The defaults are `best_step6126.onnx` and `erosion_model.onnx`. Set Output resolution to the model's square output size. The native loader validates fixed float tensors and checks centered margins for model erosion. The 3 × 3 test identity model is only for checking data flow. Trained weights are not bundled.

The Unity viewer uses the graph's saved resolution, chunk counts, start coordinates and ridge export flag. The sampling window is centered in world space. In interactive **GraphPreset** mode, one graph unit is 0.1 Unity world units on all axes. A 1024-sample chunk at **Sample Spacing** 1 spans 102.3 world units. Raw height 1 at **Height Units** 45 is 4.5 world units high. Resolution and generator sampling stay unchanged.

Edit **Height Units** and press Enter or leave the field to rescale existing meshes and subsequent chunks in the same run. Slope colors, shader amplitude, colliders and statistics follow the new scale. The viewer keeps the raw chunk buffers while the terrain is displayed. The built-in methods and the fixed-camera study profile retain their own scales. Scheduling and interactive coloring remain viewer settings.

## Controlled captures

The supplied profile renders seeded noise, Johansen and Grenier from the same base. These three unblended examples test the pipeline. The hydraulic and difference examples use blending, so they are outside this set. For a blended comparison, save copies with the same terminal Blender settings on every method. Freeze settings on calibration samples and choose new locations for participant images.

All listed presets must have equal grid dimensions, resolution and Blender settings. `contextChunks` adds an equal border on all sides of every window to keep outer mesh edges out of view. A value of 2 extends the supplied 2 × 2 windows to 6 × 6 at the same sample spacing. Set it to 0 for the exact saved window. Tune the one shared camera profile for the chosen footprint. Inspect the complete batch for clipping and exposed outer edges. There is no automatic zoom or per-image height normalization.

Capture uses the PC URP pipeline and a fixed TerrainAtmosphere material with world-height and slope colors. The mesh shares vertices and normals across borders. Optional ridge coloring is excluded. The renderer rejects height seams over 0.000001 raw units, duplicate height fields, inconsistent grids or blending policies, and empty frames. It caps the combined mesh at 4,194,304 samples. The Editor performs capture synchronously, with cancellation between images.

Each run creates a unique folder under `HeightmapVisualizer/StudyCaptures`.

- `images` holds anonymous PNGs after successful completion. Randomize their display order in the survey.
- `private` holds a mapping CSV, original graphs, profile, renderer metadata and stitched raw heights. Each `.f32` is little-endian float32, X varying fastest, with each shared border stored once. The CSV index is zero-based in the profile list. Keep the mapping, model versions and weights separate from the survey.

To run the same [URP render request](https://docs.unity3d.com/6000.0/Documentation/Manual/urp/User-Render-Requests.html) in batch mode, pass `-batchmode -quit -projectPath <Unity project> -executeMethod TerrainStudyCapture.Render` to Unity with graphics enabled. Expect differences across renderers or driver versions. Validate the images on the capture machine before distributing them.

## Build and regression checks

The DLL is a local build artifact. Build the Windows x64 Release library with CMake and the Visual Studio toolchain. CMake downloads the pinned nlohmann/json release alongside the existing dependencies. Close Unity and the Python editor before replacing a loaded DLL. From the repository root in PowerShell run

```powershell
cmake -S HeightmapGenerator -B HeightmapGenerator/build -A x64
cmake --build HeightmapGenerator/build --config Release --target HeightmapGen Tests
Copy-Item HeightmapGenerator/build/Release/HeightmapGen.dll HeightmapVisualizer/Assets/Plugins/
Copy-Item HeightmapGenerator/build/Release/onnxruntime*.dll HeightmapVisualizer/Assets/Plugins/
py tools/generate_preset_schema.py --check
py tools/verify_terrain_presets.py
py tools/verify_reconstructions.py --strict --dll HeightmapVisualizer/Assets/Plugins/HeightmapGen.dll
dotnet run --project tests/UnityGeneration/Regression.csproj
dotnet run --project tests/UnityGeneration/NativeSmoke.csproj -- (Resolve-Path HeightmapVisualizer/Assets/Plugins/HeightmapGen.dll).Path
```

Run `Release/Tests.exe` with `HeightmapGenerator/build` as the working directory so it finds `identity.onnx`. Use a clean build directory when changing CMake generators. Python prefers `build/Release/HeightmapGen.dll` if present. Keep the plugin and build copies synchronized. For a new operation, update the Python spec and native factory, then regenerate the checked-in table with `py tools/generate_preset_schema.py`. The bridge uses the same component socket and parameter ordering as the editor. The original Python builder remains available for version 1 parity tests.

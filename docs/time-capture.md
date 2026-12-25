# Time capture

**Tools → Terrain → Time Capture** measures how long each generator takes on one CPU thread. It renders nothing and never edits presets or Research Capture profiles.

## Before measuring

1. Build the Release DLL, close Unity and copy the DLL to `Assets/Plugins`. The tool refuses Debug builds and older DLLs that cannot limit the networks to one thread.
2. Plug in the computer, close other programs and leave it alone during the run.

## Settings

- Tick the presets to measure. Each has its own **Grids** and **Repetitions**. `1, 2, 4` measures 1×1, 2×2 and 4×4 grids. **Apply to all selected** copies one setting to every ticked preset.
- Grid sizes belong to the time profile. The `export` grid in the JSON is ignored. One grid cell covers about 512 × 512 samples, so Model Erosion uses 4 × 4 of its 128-sample chunks per cell.
- An N×N grid starts at chunk −⌊(N−1)/2⌋, scaled for smaller chunks. This matches the existing 1×1 and 4×4 study presets, and each larger grid contains the smaller ones.
- **Warm-up chunks** are generated once per preset and not recorded. Runs are shuffled with **Order seed**.
- **Save profile…** stores the ticked presets. `Assets/Prefabs/Time-Profile-FarAway.asset` covers the same generators as Research-Profile-FarAway.

Cancelling waits for the current chunk, which can take minutes for blended erosion. Completed runs are kept.

## Output

Each session creates a folder under `HeightmapVisualizer/TimeCaptures`.

- `times.csv` has one row per run. `generation_seconds` covers only the native chunk reads. `setup_seconds` covers creating the generator and loading a model. Every row includes the CPU name, so files from several computers can be combined.
- `chunk_times.csv` has one row per chunk, with the same `run` number.
- `environment.json` records the CPU, memory, system, power source and DLL hash. `profile.json` records the settings.

`chunks_sha256` equals the SHA-256 of the `.chunks.f32` file that Research Capture saves for the same chunks and inputs. BPGenerator can differ in the last digits because Research Capture lets the network use several threads.

Every run starts with an empty cache. A blended N×N grid also generates the ring around it, (N+2)² chunks in total, so its time per chunk falls as the grid grows. Chunks of one terrain are not independent terrains.

## Threads

The tool creates the native context without workers and sets `HG_ONNX_THREADS=1` for the session, then restores the previous value. Outside this tool the variable is normally unset and ONNX Runtime uses its default. Set it before starting any program that loads the DLL to limit the networks there.

## Batch mode

With the project closed in the editor, run Unity with `-batchmode -quit -projectPath "<project>" -executeMethod TerrainTimeCapture.RunBatch -timeProfile Assets/Prefabs/Time-Profile-FarAway.asset`.

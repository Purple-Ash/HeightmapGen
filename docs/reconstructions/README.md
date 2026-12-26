# Rebuilding the three terrain generators

Open a JSON file in the [terrain graph editor](../terrain-graph.md). Use **Fit graph**
and zoom in on a stage to inspect its sockets. Save a copy before experimenting.

| Technique | Single block | Editable stages | Absolute differences |
| --- | --- | --- | --- |
| Musgrave | [original.json](../../tools/examples/reconstructions/Musgrave/original.json) | [modular.json](../../tools/examples/reconstructions/Musgrave/modular.json) | [comparison.json](../../tools/examples/reconstructions/Musgrave/comparison.json) |
| Grenier | [original.json](../../tools/examples/reconstructions/Grenier/original.json) | [modular.json](../../tools/examples/reconstructions/Grenier/modular.json) | [comparison.json](../../tools/examples/reconstructions/Grenier/comparison.json) |
| Johansen | [original.json](../../tools/examples/reconstructions/Johansen/original.json) | [modular.json](../../tools/examples/reconstructions/Johansen/modular.json) | [comparison.json](../../tools/examples/reconstructions/Johansen/comparison.json) |

Johansen also has a [compact stack graph](../../tools/examples/reconstructions/Johansen/stack.json).
It places all five iterations in one block while keeping setup and finish editable.

In each comparison, **Difference → Absolute** computes the height and ridge errors.
The Output mesh shows the height error; inspect `ridge_error` for the other. With matching
settings both are zero. The two branches have independent parameters, so changing
the original block's seed shows where they diverge.

## Results

Each expanded graph and the Johansen stack reproduced height and ridge of the single
block **bit for bit**, so the modular images are identical to the ones below and every
error is zero. See [metrics.json](metrics.json) for the measurements.

Johansen still gives the same terrain as the Windows x64 Release DLL from before the
refactor (`a3237af`). Musgrave and Grenier do not: they were changed to match
[the original implementations](../../HeightmapGenerator/differences.md).

| Technique | Original ms | Expanded ms | Stack ms | Height | Ridge |
| --- | ---: | ---: | ---: | --- | --- |
| Musgrave | 12.266 | 19.283 | — | ![Musgrave height](Musgrave-height-original.png) | ![Musgrave ridge](Musgrave-ridge-original.png) |
| Grenier | 37.779 | 39.950 | — | ![Grenier height](Grenier-height-original.png) | ![Grenier ridge](Grenier-ridge-original.png) |
| Johansen | 39.549 | 44.359 | 42.597 | ![Johansen height](Johansen-height-original.png) | ![Johansen ridge](Johansen-ridge-original.png) |

Times are local medians of eight sequential 127 × 127 two-layer chunk reads after one
warm-up, without graph construction or display. They vary with machine load. Images
cover four chunks from (0, 0), stitched to 253 × 253 samples. Ridge uses [−1, 1].

## How the graphs are built

The [block reference](../terrain-blocks.md) has the exact calculations.

- **Musgrave:** Six rows, one per octave: Scaled coordinates → Vector noise → Displace
  coordinates → Classic Perlin 3D → Ridge profile. They feed a chain of Ridge octaves.
  The first profile supplies the ridge.
- **Grenier:** Blur → Height and slope → Perpendicular → Oriented Gabor → Phasor profile.
  Enhance slope turns the slope for a second pass with `second` enabled. Ravine detail
  combines both levels with Crest noise.
- **Johansen:** Height and slope → Altitude fade → Erosion setup, then five pairs of Phacelle
  noise and Erosion octave (or one Erosion stack) and Erosion finish. Carry all eleven
  state sockets by name.

Grenier and Johansen share the same Seeded noise base (seed 42, scale 0.012, five octaves)
and filter scale 0.025. Enable `johansen_precision` only for Johansen. All three end in
Height composition. To try another erosion pattern, replace the branch that computes delta.

## Reproduce the checks

With a matching Release DLL and Pillow installed, run from the repository root:

```powershell
py tools/reconstruct_terrain.py   # Rewrites the ten example graphs
py tools/verify_terrain.py        # Read-only check
```

Add `--report docs/reconstructions` to refresh the images and metrics, including the timings.
Add `--skip-hashes` on another compiler or platform, where the last digits may differ. The
reconstructions are then still compared with the running originals within 10⁻⁶.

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

All three single blocks matched the Windows x64 Release DLL from before the refactor
(`a3237af`). Each expanded graph and the Johansen stack reproduced height and ridge
**bit for bit**, so the modular images are identical to the ones below and every error
is zero. See [metrics.json](metrics.json) for the hashes and measurements of that run.

| Technique | Original ms | Expanded ms | Stack ms | Height | Ridge |
| --- | ---: | ---: | ---: | --- | --- |
| Musgrave | 6.365 | 9.520 | — | ![Musgrave height](Musgrave-height-original.png) | ![Musgrave ridge](Musgrave-ridge-original.png) |
| Grenier | 67.085 | 59.774 | — | ![Grenier height](Grenier-height-original.png) | ![Grenier ridge](Grenier-ridge-original.png) |
| Johansen | 46.495 | 50.797 | 48.120 | ![Johansen height](Johansen-height-original.png) | ![Johansen ridge](Johansen-ridge-original.png) |

Times are local medians of eight sequential 127 × 127 two-layer chunk reads after one
warm-up, without graph construction or display. They vary with machine load. Images
cover four chunks from (0, 0), stitched to 253 × 253 samples. Ridge uses [−1, 1].

## How the graphs are built

The [block reference](../terrain-blocks.md) has the exact calculations.

- **Musgrave:** Scaled coordinates → Vector noise → Displace coordinates once, then six
  pairs of Classic Perlin 3D and Ridge profile feeding a chain of Ridge octaves. The
  first profile supplies the ridge.
- **Grenier:** Height and slope → Perpendicular → Oriented Gabor → Phasor profile. Enhance
  slope turns the slope for a second pass with `second` enabled. Ravine detail combines
  both levels with Crest noise.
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

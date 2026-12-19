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

In each comparison, **Difference → Absolute** computes the error separately
for height and ridge. The Output mesh shows height error. Inspect `ridge_error`
for the second field. With matching settings both are black and the mesh is flat.
Try changing only the original block's seed to see where they diverge.
The two branches have independent parameters. Changing a setting on one branch
does not update its counterpart.

## Saved comparison results

All three original blocks matched the pre-refactor Windows x64 Release DLL
capture from `a3237af`. Each expanded graph reproduced the original height
and ridge **bit for bit**. The maximum and mean absolute errors were zero for
each field. The compact Johansen stack also matched. See [metrics.json](metrics.json)
for the hashes and measurements.

| Technique | Original ms | Expanded ms | Stack ms |
| --- | ---: | ---: | ---: |
| Musgrave | 6.365 | 9.520 | — |
| Grenier | 67.085 | 59.774 | — |
| Johansen | 46.495 | 50.797 | 48.120 |

These are local medians of eight sequential 127 × 127 two-layer chunk reads
after one warm-up, excluding graph construction and display. The extra steps
cost the most for Musgrave. Grenier benefited from reusing neighboring samples
for slope evaluation. Timings vary with machine load and graph settings.

Each image covers four 127 × 127 chunks starting at (0, 0), stitched to
253 × 253 distinct samples. The verifier compares raw floats before converting
them to images. Each pair of heights shares the original height range. Ridge
uses [−1, 1]. In the error images black means zero and white means at least
10⁻⁶. The editor's regular ridge PNG export maps zero to mid-gray.

| Field | Original | Modular | Absolute error |
| --- | --- | --- | --- |
| Musgrave height | ![Musgrave height original](Musgrave-height-original.png) | ![Musgrave height modular](Musgrave-height-modular.png) | ![Musgrave height error](Musgrave-height-error.png) |
| Musgrave ridge | ![Musgrave ridge original](Musgrave-ridge-original.png) | ![Musgrave ridge modular](Musgrave-ridge-modular.png) | ![Musgrave ridge error](Musgrave-ridge-error.png) |
| Grenier height | ![Grenier height original](Grenier-height-original.png) | ![Grenier height modular](Grenier-height-modular.png) | ![Grenier height error](Grenier-height-error.png) |
| Grenier ridge | ![Grenier ridge original](Grenier-ridge-original.png) | ![Grenier ridge modular](Grenier-ridge-modular.png) | ![Grenier ridge error](Grenier-ridge-error.png) |
| Johansen height | ![Johansen height original](Johansen-height-original.png) | ![Johansen height modular](Johansen-height-modular.png) | ![Johansen height error](Johansen-height-error.png) |
| Johansen ridge | ![Johansen ridge original](Johansen-ridge-original.png) | ![Johansen ridge modular](Johansen-ridge-modular.png) | ![Johansen ridge error](Johansen-ridge-error.png) |

## Shared inputs and composition

Grenier and Johansen use **Seeded noise** with seed 42, scale 0.012, five
octaves, lacunarity 2 and persistence 0.5. **Height and slope** divides the
source height by its amplitude. It computes central differences from the
neighboring world samples, dividing by twice the source amplitude and the
filter scale. Match **Scaled coordinates** to this scale (0.025). Enable
`johansen_precision` only for Johansen to reproduce its float subtraction
before scaling. This distinction matters for the feedback at later octaves.

**Height composition** produces `amplitude × (base + delta)`, passes through
the ridge and exposes `amplitude × delta` separately. Either base or delta
can be omitted. For a different erosion pattern, keep the same input surface
and replace the branch that computes delta. For independent coloring, wire
a different mask into the ridge input.

### Musgrave ridges

1. Start **Scaled coordinates** at scale 0.012 and z = 0. Feed x, y and z
   into **Vector noise** (seed 42). Its three samples shift all axes by
   0.5, 3.83 and 8.27 respectively. **Displace coordinates** adds this vector
   times distortion 1 to the point once, before the octaves.
2. Feed that point to six **Classic Perlin 3D** blocks. Use seed 42 throughout,
   octave indices 0 through 5 and lacunarity 2. Each samples the point scaled
   by its frequency `f = lacunarity^octave`.
3. Connect each noise value to **Ridge profile** to compute
   `(offset − abs(noise))²` with offset 1. Chain **Ridge octave** blocks by
   their total and weight sockets, starting with total 0 and weight 1.
   Each adds `signal × f^(−hurst)` to the total where
   `signal = profile × weight`. The next weight is
   `clamp(gain × signal, 0, 1)`. Use Hurst 1 and gain 2.
4. Compose the final total as base and the first profile's ridge as the color
   field. This ridge is `2 × clamp(profile, 0, 1) − 1`.

### Grenier ravines

1. Pass the slope through **Perpendicular** to make the unit direction of
   **Oriented Gabor** (seed 936, frequency 6). Connect its real and imaginary
   parts and all four derivatives to **Phasor profile**. Keep rounding 0.1
   and radial attenuation enabled. The first profile supplies height, both
   gradients, phase and the visualization ridge `−cos(phase)`.
2. Multiply the ravine amount 0.12 by a clamped [0, 1] mask if desired.
   **Enhance slope** adds the first profile's gradient times this amount to
   the source slope. Repeat the direction, field and profile stages with
   this slope. Enable **second** for the separate seed stream and frequency
   multiplier 3.
3. **Crest noise** takes the first phase and coordinates. It masks four
   noise octaves using the absolute phase. Its default contribution is zero.
   **Ravine detail** computes `amount × first + amount × crest_amplitude × crest
   + amount × 0.3 × first × second`. Disconnect second to omit that level.
4. Compose the normalized source, detail delta and first ridge. Select the
   delta socket to view ravines alone.

### Johansen erosion

1. **Altitude fade** maps normalized height to
   `clamp(2 × (height − 0.2) / (0.8 − 0.2) − 1, −1, 1)`.
   Feed this and the slopes into **Erosion setup**. Initial strength is
   `0.22 × 0.15` and frequency is `1 / (0.15 × 0.7)`.
2. Each **Phacelle noise** takes the coordinates, current slope and frequency
   with seed 1122. Route its cosine, sine and side vector to **Erosion octave**.
   Carry all eleven state sockets by name from setup or the preceding octave.
   They hold accumulated delta and magnitude, two slopes, mask, ridge mask,
   ridge target, fade, strength, frequency and rounding.
3. The octave adjusts the slope using the sine sign and side vector, adds
   the masked gully contribution to delta and updates both masks and targets.
   Strength halves and frequency doubles. Repeat five times or use **Erosion
   stack**. The [shared kernel](../../HeightmapGenerator/library/core/ErosionKernel.h)
   defines the exact update order.
4. **Erosion finish** takes the original fade and final delta, magnitude,
   target and ridge mask. It adds the height offset (zero by default) and
   emits `target × (1 − ridge_mask)`. Compose with the normalized base.

## Reproduce the checks

From the repository root with a matching Release DLL and Pillow installed,
run the following commands. The first regenerates and overwrites the ten
example graphs. The second refreshes the images and metrics. The timing table
above records the initial run.

```powershell
py tools/reconstruct_terrain.py
py tools/verify_reconstructions.py --strict --report docs/reconstructions
```

Omit `--report` for a read-only check. Strict mode checks the captured raw
buffer hashes, including duplicate borders. On a different compiler or
platform omit `--strict` to allow a different reference hash. The verifier
still checks the reconstructed fields against the running originals within
10⁻⁶, validates both error fields and their response to a changed seed, and
checks shared borders. Two extra parameter sets per method cover negative
chunk coordinates, 64-bit seeds, height-only reads and reverse-order parallel
requests. The observed maximum error across those cases was zero.

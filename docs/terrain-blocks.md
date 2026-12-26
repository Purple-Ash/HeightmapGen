# Terrain graph block reference

This is the lookup table for sockets, defaults, limits and exact calculations. For a short description and the main equations of a block, click **?** on it in the editor. For editor controls, scalar inputs and chunk processing blocks, see [Using the terrain graph](terrain-graph.md). For ready-to-open graphs, see the [reconstruction guide](reconstructions/README.md).

| What you want to see | Socket to connect to Output → height |
| --- | --- |
| The finished landscape | `height` on a complete terrain generator |
| Only the change made by a filter | `delta` on Grenier ravines or Johansen erosion |
| The shape of a single ravine level | `height` on Phasor profile |
| Ridge coloring as geometry | `ridge` on a complete generator |
| Steepness regardless of direction | `length` on Normalize vector, with both slopes connected |
| How far a reconstruction differs | Absolute of Difference between matching sockets |

## Reading the tables

- **Sockets** are listed as inputs → outputs and carry one number per sample. A question mark marks an optional input. The first output is used when a saved link omits a socket name. The code name under each block is its `type` in saved JSON.
- **Defaults** apply to a fresh block. Example graphs can override them.
- **Coordinates** `X,Y` are integer world samples: chunk `c`, local sample `i` and resolution `R` give `c × (R − 1) + i`, so neighboring chunks share a border. Lowercase `x,y,z` are values carried by wires.
- **Height units** belong to the source. The two complete erosion filters divide their input by its declared amplitude and apply their own amplitude at the end. Scalar math blocks usually declare amplitude one, whatever the earlier source used.
- **Precision** is double between modular blocks. Conventional generators and terrain buffers round to float32.
- **Previews** scale each channel for display only. Signed preview places zero at mid-gray.
- **Formulas** use `sat(t) = clamp(t, 0, 1)` and `lerp(a,b,t) = a + (b − a) × t`.

## Complete terrain generators

| Block and type | Sockets | Defaults | Notes and limits |
| --- | --- | --- | --- |
| **Musgrave ridges**<br>`musgrave` | `warp_x`?, `warp_y`? → `height`, `ridge` | `seed=42, scale=0.012, amplitude=1, octaves=6, lacunarity=2, hurst=1, offset=1, gain=2, distortion=1` | Octaves 1–16, lacunarity 1–16, Hurst and gain nonnegative. Height can exceed one. |
| **Grenier ravines**<br>`grenier` | `source`, `slope_x`?, `slope_y`?, `amplitude_mask`? → `height`, `ridge`, `delta`, `phase` | `seed=936, scale=0.025, amplitude=1, frequency=6, ravine_amplitude=0.04, second_frequency_ratio=3, second_amplitude_ratio=0.3, rounding=0.1, crest_amplitude=0.3, crest_octaves=4, second_level=true, radial_attenuation=true, blur_passes=60, kernel_density=0.4, crest_frequency_ratio=0.96` | Frequency and crest frequency ratio positive, second ratio at least 1, rounding 0–1, crest octaves 1–12, blur passes 0–1000, kernel density above 0 and at most 16. Amplitudes and the second amplitude ratio are nonnegative. |
| **Johansen erosion**<br>`erosion_filter` | `source` → `height`, `ridge`, `delta` | `seed=1122, scale=0.025, amplitude=1, erosion_scale=0.15, strength=0.22, octaves=5` | Octaves 0–16. The source amplitude must be positive. Each sample is evaluated locally, without water or sediment simulation. |

**Musgrave** samples at `(X × scale, Y × scale, 0)`. With no warp wires, every octave moves its own point by Vector noise at that point, as in Musgrave's book. Connecting **either** warp socket instead moves the point once, by `(warp_x, warp_y, 0)`, before the octaves. One unit of displacement spans `1 / scale` world samples, and zero distortion disables the warp. Octaves stop once the weight reaches zero. The ridge comes **only from octave zero**.

**Grenier** follows the [demo of its authors](../HeightmapGenerator/differences.md#grenier-ravines). It blurs the source with `blur_passes`, takes the slopes from the result and adds the ravines to it, so they replace the bumps of the source. The mask is clamped to [0, 1]. It scales the ravines and mixes the blurred heights with the source: a zero mask returns the source, but keeps the first phase (in radians) and ridge. `delta` contains only the ravines. It can be entirely positive, because the profile raises shoulders around lower channels.

To replace the slopes, supply **both** raw Slope X and Slope Y, preferably of a blurred height: on rough slopes ravines break into pieces. The block normalizes them, so do not feed it slopes already scaled by Height and slope. The blur counts world samples and does not grow with `scale`. A `kernel_density` below 1 leaves some patches without ravines, as in the demo.

**Johansen** uses the modular defaults for its hidden controls. `erosion_scale` sets the first feature size and also multiplies the initial strength. At zero strength the height is the scaled base, but the ridge can still vary.

## Coordinates and warping

| Block and type | Sockets | Defaults | Notes and limits |
| --- | --- | --- | --- |
| **World X**<br>`world_x` | none → `height` | `scale=1, amplitude=1` | `X × scale × amplitude`. Every row has the same ramp. |
| **World Y**<br>`world_y` | none → `height` | `scale=1, amplitude=1` | `Y × scale × amplitude`. Y runs along the sample grid, not upward. |
| **Scaled coordinates**<br>`coordinates` | none → `x`, `y`, `z` | `scale=0.012, z=0, octave=0, lacunarity=2` | `lacunarity^octave × (X × scale, Y × scale, z)`. Z is a constant slice through 3D noise. A larger scale makes features smaller. Octave 0–15, lacunarity 1–16. |
| **Displace coordinates**<br>`displace` | `x`, `y`, `z`, `dx`?, `dy`?, `dz`? → `x`, `y`, `z` | `distortion=1` | A missing displacement is zero. Changes coordinates only and samples nothing. |
| **Domain warp**<br>`domain_warp` | `source`, `warp_x`?, `warp_y`? → `height` | `strength_x=16, strength_y=16` | Strengths are in world samples: a value of 0.25 at strength 16 reads four samples farther along. Interpolates bilinearly. |

Use two signed noise fields with different seeds for a warp without a systematic shift. To warp a ridge as well, send it through a second Domain warp with identical controls.

## Noise sources

| Block and type | Sockets | Defaults | Notes and limits |
| --- | --- | --- | --- |
| **Seeded noise**<br>`noise` | none → `height` | `seed=42, scale=0.025, amplitude=1, octaves=4, lacunarity=2, persistence=0.5, signed=false` | Octaves 1–16, lacunarity 1–16, persistence 0–1. Use signed for displacement and unsigned for a base or mask. |
| **Legacy Perlin**<br>`legacy_perlin` | none → `height` | `seed=42, scale=0.025, amplitude=1` | Reproduces older terrain. A disconnected or zero seed keeps the original permutation; a wired integer shuffles it. |
| **Legacy Brownian**<br>`legacy_brownian` | none → `height` | `seed=42, scale=0.025, amplitude=1` | Four Legacy Perlin octaves at weights 1, 0.5, 0.25 and 0.125, divided by 1.875. A wired seed sets one permutation for all four. |
| **Voronoi**<br>`voronoi` | none → `height` | `seed=42, scale=0.025, amplitude=1` | `amplitude × min(1, distance to the nearest point)`. The seed chooses a Z slice, so use modest integers that stay distinct as floats. |
| **White noise**<br>`white_noise` | none → `height` | `seed=42, scale=1, amplitude=1` | 1,000 levels from 0 to 0.999. `scale` is ignored and the seed is converted to 32 bits. |
| **Vector noise**<br>`vector_noise` | `x`, `y`, `z` → `dx`, `dy`, `dz` | `seed=42` | Classic Perlin 3D with 0.5, 3.83 and 8.27 added to all axes. The code writes the last two as `0.5 + 3.33` and `0.5 + 7.77`. |
| **Classic Perlin 3D**<br>`perlin3` | `x`, `y`, `z` → `noise` | `seed=42, octave=0, lacunarity=2` | One signed sample at `lacunarity^octave`. Octave 0–15, lacunarity 1–16. Repeats every 256 lattice units. |

**Seeded noise** picks one of eight unit gradients per lattice corner, blends with `6t⁵ − 15t⁴ + 10t³`, multiplies by 1.6 and clamps to [−1, 1]. Octave `i` derives its seed from `seed + i`. **Legacy Perlin** uses corner gradients `±u ± 2v`. **Classic Perlin 3D** blends with `t² × (3 − 2t)`. To match Musgrave, use one seed for every octave. Set the index and lacunarity of the paired Ridge octave on Scaled coordinates, and leave them alone on Classic Perlin 3D: each octave must be scaled before Vector noise moves it.

## Slopes and directions

| Block and type | Sockets | Defaults | Notes and limits |
| --- | --- | --- | --- |
| **Slope X**<br>`gradient_x` | `source` → `height` | `step=1` | Central difference over `2 × step`, in height units per world sample. Step is an integer from 1 to 1024. |
| **Slope Y**<br>`gradient_y` | `source` → `height` | `step=1` | As Slope X, along Y. |
| **Blur**<br>`blur` | `source` → `height` | `passes=60` | Each pass weighs five neighbors by 0.090404, 0.241812, 0.335568, 0.241812 and 0.090404 along X, then Y. The standard deviation is about `1.1 × √passes` world samples. Passes 0–1000. Keeps the source amplitude. |
| **Height and slope**<br>`surface` | `source` → `height`, `slope_x`, `slope_y` | `scale=0.025, johansen_precision=false` | Slopes per scaled coordinate unit. Use the same scale as Scaled coordinates. The source amplitude must be positive. |
| **Normalize vector**<br>`normalize` | `x`, `y` → `x`, `y`, `length` | — | A zero input returns three zeros. |
| **Perpendicular**<br>`direction` | `x`, `y` → `x`, `y` | — | Unit vector `(−y, x) / length`, or `(1, 0)` when the length is at most 10⁻¹². |

With source amplitude `A` and scale `s`, Height and slope returns `H / A` and `(H(X+1, Y) − H(X−1, Y)) / (2 × A × s)`, likewise for Y. With `A = 2`, `s = 0.025` and a neighbor difference of 0.1 the slope is 1, while the raw Slope X block returns 0.05.

Turn on `johansen_precision` only for Johansen. It subtracts the float32 neighbors before scaling, whereas Grenier subtracts in double precision. The rounding difference can grow through Johansen's later octaves.

## Math and masks

| Block and type | Sockets | Defaults | Notes and limits |
| --- | --- | --- | --- |
| **Constant value**<br>`constant` | none → `height` | `value=0.5` | The same finite value everywhere. Its thumbnail can look black because there is no range to stretch. |
| **Combine**<br>`combine` | `first`, `second`, `mask`? → `height` | `operation=mix, factor=0.5` | `mix`, `add` or `multiply`. Mix is `lerp(first, second, sat(mask))`. A wired mask replaces `factor`; the other operations ignore both. |
| **Add**<br>`add` | `first`, `second` → `value` | — | No clamping. |
| **Product**<br>`product` | `first`, `second` → `value` | — | No clamping. Runs in the modular evaluator. |
| **Multiply**<br>`multiply` | `first`, `second` → `height` | — | As Product, through the original float32 generator. |
| **Difference**<br>`difference` | `first`, `second` → `value` | — | `first − second`, in the modular evaluator. |
| **Subtract**<br>`subtract` | `first`, `second` → `height` | — | As Difference, through the original float32 generator. |
| **Absolute**<br>`absolute` | `value` → `value` | — | Place after Difference to see the size of an error. |
| **Clamp**<br>`clamp` | `value` → `value` | `minimum=0, maximum=1` | Minimum cannot exceed maximum. Clamping a signed ridge to [0, 1] drops its negative half; add 1 and multiply by 0.5 to keep it. |
| **Power**<br>`power` | `value` → `value` | `exponent=2` | A negative base with a fractional power, or zero with a negative power, can be non-finite and stop the mesh or export. |
| **Smoothstep**<br>`smoothstep` | `value` → `value` | `low=0, high=1` | `t² × (3 − 2t)` for `t = sat((value − low) / (high − low))`. Requires `low < high`. |

## Musgrave components

| Block and type | Sockets | Defaults | Notes and limits |
| --- | --- | --- | --- |
| **Ridge profile**<br>`ridge_profile` | `noise` → `signal`, `ridge` | `offset=1` | `signal = (offset − abs(noise))²`, unclamped. `ridge = 2 × sat(signal) − 1`. Noise −0.25 gives signal 0.5625 and ridge 0.125. |
| **Ridge octave**<br>`ridge_octave` | `signal`, `total`?, `weight`? → `total`, `weight` | `octave=0, hurst=1, lacunarity=2, gain=2` | Octave 0–15, lacunarity 1–16, gain and Hurst nonnegative. A missing total is 0 and a missing weight is 1. Wire both outputs to the next octave. |

```text
weighted = signal × incoming_weight
total = incoming_total + weighted × (lacunarity^octave)^(−hurst)
weight = sat(gain × weighted)            uses the signal before spectral attenuation
```

## Grenier components

| Block and type | Sockets | Defaults | Notes and limits |
| --- | --- | --- | --- |
| **Oriented Gabor**<br>`gabor` | `x`, `y`, `dir_x`, `dir_y` → `real`, `imag`, `real_dx`, `real_dy`, `imag_dx`, `imag_dy` | `seed=936, frequency=6, second=false, ratio=3, kernel_density=0.4` | Frequency positive, ratio at least 1, density above 0 and at most 16. `second` selects a separate seed stream and multiplies the wave frequency by `ratio`; the kernels keep their size and number. Supply a unit direction; its length affects the phase rate. |
| **Phasor profile**<br>`profile` | `real`, `imag`, `real_dx`, `real_dy`, `imag_dx`, `imag_dy` → `height`, `grad_x`, `grad_y`, `ridge`, `phase` | `rounding=0.1, radial_attenuation=true` | Rounding 0–1. Phase zero is the valley bottom and ±π the high side. |
| **Enhance slope**<br>`enhance` | `slope_x`, `slope_y`, `grad_x`, `grad_y`, `amount` → `slope_x`, `slope_y` | — | `slope + amount × gradient`. Derivatives of a varying amount are omitted. |
| **Crest noise**<br>`crest` | `x`, `y`, `phase` → `detail`, `mask` | `seed=936, frequency=6, crest_octaves=4, frequency_ratio=0.96` | Frequency and ratio positive, octaves 1–12. `mask` is `smoothstep(0.25π, π, abs(phase))`. |
| **Ravine detail**<br>`detail` | `first`, `amount`, `crest`?, `second`? → `delta` | `crest_amplitude=0.3, second_amplitude_ratio=0.3` | Missing optional inputs are zero. `amount` is not clamped, so clamp a custom mask upstream. |

**Oriented Gabor** visits the 7 × 7 cells around `floor(frequency × (x,y))`. Each has a random number of centers at random positions, `kernel_density` on average. Centers more than three cells away weigh less than 2 × 10⁻⁸ and are skipped. For displacement `d` from a center:

```text
σ = 0.5 / frequency        g = exp(−dot(d,d) / (2σ²))
angle = 2π × frequency × (ratio if second else 1) × dot(d, direction)
real += g × cos(angle)        imag += g × sin(angle)
```

The other four outputs differentiate this field along X and Y with the direction held fixed.

**Phasor profile**, with `r = rounding`:

```text
phase = atan2(imag, real)        radius = hypot(real, imag)
angular = sqrt((1 + 2√r) × (phase / π)² + r) − √r
w = (2 / π) × atan(24 × radius)          1 when radial_attenuation is off
height = w × angular + (1 − w) × 0.5
ridge = −cos(phase)
```

The gradients use differences of ±0.001 in the real and imaginary values, then the chain rule with the four field derivatives.

**Crest noise** multiplies its mask by signed simplex noise at `(x,y) × frequency × frequency_ratio`, with a separate seed stream. Each octave doubles the frequency and halves the weight, and the sum is not divided by the weights. **Ravine detail** returns `amount × (first + crest_amplitude × crest + second_amplitude_ratio × first × second)`.

## Johansen components

*state* stands for these eleven sockets, wired by name from one octave to the **next**. A wire back to the same block would create a cycle.

| State socket | Value after Erosion setup, and role |
| --- | --- |
| `delta`, `magnitude` | 0. Accumulated signed change, and accumulated strength for the final offset. |
| `slope_x`, `slope_y` | `lerp(slope, slope × assumed_slope / L, assumed_slope_mix)`. Zero slope stays zero. |
| `mask`, `ridge_mask` | How much the first wave replaces the altitude fade, and steers the ridge target. |
| `target`, `fade` | The incoming fade clamped to [−1, 1]. They evolve separately for ridge and height. |
| `strength` | `strength × erosion_scale` |
| `frequency` | `1 / (erosion_scale × cell_scale)`. Both scales must be positive. |
| `rounding` | 1. Multiplies the rounding width of each octave. |

| Block and type | Sockets | Defaults | Notes and limits |
| --- | --- | --- | --- |
| **Altitude fade**<br>`altitude_fade` | `height` → `fade` | `valley_altitude=0.2, peak_altitude=0.8` | `clamp(2 × (height − valley) / (peak − valley) − 1, −1, 1)`. The peak must be higher than the valley. |
| **Erosion setup**<br>`erosion_start` | `slope_x`, `slope_y`, `fade` → *state* | `erosion_scale=0.15, strength=0.22, cell_scale=0.7, crease_rounding=0, ridge_rounding=0.1, input_rounding=0.1, input_onset=1.25, ridge_input_onset=2.8, assumed_slope=0.7, assumed_slope_mix=1` | Changes no terrain by itself. Match `cell_scale` to the Phacelle or stack block. |
| **Phacelle noise**<br>`phacelle` | `x`, `y`, `slope_x`, `slope_y`, `frequency` → `cosine`, `sine`, `side_x`, `side_y` | `seed=1122, cell_scale=0.7, normalization=0.5` | Cell scale positive, normalization 0–1. |
| **Erosion octave**<br>`erosion_step` | *state*, `cosine`, `sine`, `side_x`, `side_y` → *state* | `gully_weight=0.5, detail=1.5, crease_rounding=0, ridge_rounding=0.1, gully_onset=1.25, ridge_gully_onset=1.5, gain=0.5, lacunarity=2, octave_rounding=2` | One octave. Gain, lacunarity and octave rounding apply to the next step. |
| **Erosion stack**<br>`erosion_stack` | *state*, `x`, `y` → *state* | `gully_weight=0.5, detail=1.5, crease_rounding=0, ridge_rounding=0.1, gully_onset=1.25, ridge_gully_onset=1.5, gain=0.5, lacunarity=2, octave_rounding=2, seed=1122, cell_scale=0.7, normalization=0.5, octaves=5` | Phacelle noise and Erosion octave repeated 0–16 times with fixed settings. Zero passes the state through. |
| **Erosion finish**<br>`erosion_end` | `delta`, `magnitude`, `target`, `ridge_mask`, `initial_fade` → `delta`, `ridge`, `offset` | `height_offset=0, height_offset_fade=0` | Connect `initial_fade` to the original Altitude fade. `delta` already includes `offset`. |

**Erosion setup** and **Erosion octave** share two mask functions. `ease` opens a mask quickly near zero and `start` rounds the beginning of a ramp of width `w`:

```text
ease(t) = 1 − (1 − sat(t))²
start(t,w) = t  when w ≤ 0;    t² / (2w)  when t < w;    t − w / 2  otherwise
```

Setup computes the masks from the actual slope, before the assumed-slope blend:

```text
L = max(length(input_slope), 10⁻¹⁰)
r = lerp(crease_rounding, ridge_rounding, sat(fade + 0.5)) × input_rounding
mask = ease(start(L × input_onset, r × input_onset))
ridge_mask = ease(L × ridge_input_onset)
```

**Phacelle noise** builds one local wave along the current slope:

1. Normalize the slope to `u`, or zero for lengths at most 10⁻¹⁰. Set `p = (x,y) × frequency` and `v = (−u.y, u.x) × cell_scale × 2π`.
2. Visit offsets −1 to 2 around `floor(p)`. Each cell pivot is jittered by [−0.5, 0.5) per axis. Keep displacements `d` with a squared length below 2.249954837665299.
3. Average the cosine and sine of `dot(d,v) + π/2`, weighted by `exp(−2 × dot(d,d)) − 0.01111`. With negligible total weight the pair is zero.
4. Divide the pair by `max(length(pair), 1 − normalization, 10⁻¹⁰)`. Return `side = −frequency × v`.

**Erosion octave** updates the state in this order:

```text
s = abs(sine)
slope += side × sign(sine) × strength × gully_weight
fade = lerp(fade, cosine × gully_weight, mask)
delta += fade × strength
magnitude += strength

r = lerp(crease_rounding, ridge_rounding, sat(cosine + 0.5)) × rounding
next_mask = ease(start(s × gully_onset, r × gully_onset))
mask = (1 − (1 − sat(mask))^detail) × next_mask

target = lerp(target, cosine, ridge_mask)
ridge_mask *= ease(s × ridge_gully_onset)
strength *= gain;    frequency *= lacunarity;    rounding *= octave_rounding
```

With mask 1, strength 0.04, cosine −0.5 and gully weight 0.5, one octave adds −0.01 to delta and 0.04 to magnitude.

**Erosion finish** returns:

```text
offset = lerp(height_offset, −initial_fade, height_offset_fade) × magnitude
delta = incoming_delta + offset
ridge = target × (1 − ridge_mask)
```

## Composition and output

| Block and type | Sockets | Defaults | Notes and limits |
| --- | --- | --- | --- |
| **Extract channel**<br>`channel` | `source` → `value` | — | Copies one named socket without conversion, such as `Grenier ravines.phase`. |
| **Pack layers**<br>`pack` | `height`, `ridge` → `height`, `ridge` | — | Groups two fields as float32 layers. An explicit Output connection still needs its own ridge wire. |
| **Height composition**<br>`compose` | `base`?, `delta`?, `ridge`? → `height`, `ridge`, `delta` | `amplitude=1` | Needs `base` or `delta`; missing values are zero. `height = amplitude × (base + delta)` and `delta = amplitude × delta`. The ridge is unchanged. |
| **Output**<br>`output` | `source`, `ridge`? → none | — | The permanent endpoint. The editor labels `source` as **height**. The mesh uses only height. |

- With ridge export on and a ridge connected, the two layers are interleaved as `[height, ridge]`. Older saves without a named height socket can pass along the generator's own ridge.
- `Cx × Cy` chunks of resolution `R` give `[Cx × (R − 1) + 1] × [Cy × (R − 1) + 1]` pixels.
- Height PNGs map the stitched minimum and maximum to 0 and 65535, with the original range in the JSON beside them. A constant height gives zero pixels. Ridge PNGs map [−1, 1] to [0, 65535] and clip outside it.
- **Vertical scale** affects only the 3D view.

## Wiring examples

**Restrict erosion to steep areas.** Connect the source to Slope X and Slope Y, both to Normalize vector, and `length` to Smoothstep. Start with `low=0.005` and `high=0.03`, in height units per world sample, and adjust for the source amplitude. Connect the result to Grenier's `amplitude_mask`.

**Combine two filters without adding the base twice.** Feed one unit-amplitude base to Grenier and Johansen, both with amplitude one. Mix their `delta` sockets with Combine and send the result to `Height composition.delta`, with the original source on `base`, or a Blur of it to replace its bumps with ravines. Wire the ridge separately. For sequential erosion, feed the first filter's height into the second instead.

**Check a reconstruction.** Open a [comparison graph](reconstructions/README.md) and change only the original seed to make differences visible. For raw samples, run the [verification script](../tools/verify_terrain.py).

## Implementation links

| Area | Source |
| --- | --- |
| Sockets, saved fields and defaults | [Graph definitions](../tools/terrain_graph.py) and [component definitions](../tools/terrain_components.py) |
| Scalar math, warping and gradients | [Original generators](../HeightmapGenerator/library/core/ScalarGraphGenerators.cpp) and [modular evaluator](../HeightmapGenerator/library/core/TerrainComponent.cpp) |
| Noise | [Seeded](../HeightmapGenerator/library/core/WorldNoise.h), [legacy Perlin and Brownian](../HeightmapGenerator/library/core/PerlinGenerator.cpp), [Voronoi](../HeightmapGenerator/library/core/VoronoiGenerator.cpp), [white](../HeightmapGenerator/library/core/Helpers.h) |
| Musgrave | [Generator](../HeightmapGenerator/library/core/MusgraveGenerator.cpp) and [classic noise](../HeightmapGenerator/library/core/ClassicNoise.h) |
| Grenier | [Generator](../HeightmapGenerator/library/core/GrenierGenerator.cpp), [wave field and profile](../HeightmapGenerator/library/core/RavineKernel.h) and [blur](../HeightmapGenerator/library/core/BlurGenerator.cpp) |
| Johansen | [Generator](../HeightmapGenerator/library/core/ErosionFilterGenerator.cpp) and [Phacelle and octave updates](../HeightmapGenerator/library/core/ErosionKernel.h) |

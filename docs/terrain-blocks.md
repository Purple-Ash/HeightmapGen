# Terrain graph block reference

Use this guide to trace a wire, adjust a filter or build a terrain graph from individual stages. It covers all 47 blocks in **Add block** and the permanent **Output**. The index follows the editor menus. The detailed sections group related steps in the order you would wire them.

| What you want to see | Socket to connect to Output → height |
| --- | --- |
| The finished landscape | `height` on any of the three complete terrain generators |
| Only the change made by a filter | `delta` on [Grenier ravines](#grenier-ravines) or [Johansen erosion](#johansen-erosion) |
| The shape of a single ravine level | `height` on [Phasor profile](#phasor-profile) |
| Ridge coloring as geometry | `ridge` on a complete generator |
| Steepness regardless of direction | `length` on [Normalize vector](#normalize-vector) with both slope components connected |
| How far a reconstruction differs | [Absolute](#absolute) of [Difference](#difference) between matching sockets |

For ready-to-open graphs and measured comparisons, see the [reconstruction guide](reconstructions/README.md). For editor controls, see [Using the terrain graph](terrain-graph.md).

## Block index

| Editor menu | Blocks |
| --- | --- |
| Terrain | [Grenier ravines](#grenier-ravines) · [Johansen erosion](#johansen-erosion) · [Musgrave ridges](#musgrave-ridges) |
| Coordinates | [Displace coordinates](#displace-coordinates) · [Domain warp](#domain-warp) · [Scaled coordinates](#scaled-coordinates) · [World X](#world-x) · [World Y](#world-y) |
| Noise | [Classic Perlin 3D](#classic-perlin-3d) · [Crest noise](#crest-noise) · [Legacy Brownian](#legacy-brownian) · [Legacy Perlin](#legacy-perlin) · [Oriented Gabor](#oriented-gabor) · [Phacelle noise](#phacelle-noise) · [Seeded noise](#seeded-noise) · [Vector noise](#vector-noise) · [Voronoi](#voronoi) · [White noise](#white-noise) |
| Math | [Absolute](#absolute) · [Add](#add) · [Clamp](#clamp) · [Combine](#combine) · [Constant value](#constant-value) · [Difference](#difference) · [Multiply](#multiply) · [Normalize vector](#normalize-vector) · [Perpendicular](#perpendicular) · [Power](#power) · [Product](#product) · [Slope X](#slope-x) · [Slope Y](#slope-y) · [Smoothstep](#smoothstep) · [Subtract](#subtract) |
| Terrain components | [Altitude fade](#altitude-fade) · [Enhance slope](#enhance-slope) · [Erosion finish](#erosion-finish) · [Erosion octave](#erosion-octave) · [Erosion setup](#erosion-setup) · [Erosion stack](#erosion-stack) · [Height and slope](#height-and-slope) · [Phasor profile](#phasor-profile) · [Ravine detail](#ravine-detail) · [Ridge octave](#ridge-octave) · [Ridge profile](#ridge-profile) |
| Output | [Extract channel](#extract-channel) · [Height composition](#height-composition) · [Pack layers](#pack-layers) |
| Permanent | [Output](#output) |

## Reading the entries

- **Sockets** carry one number per sample. A question mark marks an optional input. Inputs without a question mark are required. The first output is the default when a saved link omits a socket name. Block types match the `type` values in saved JSON. Each instance has its own `id`. The inspector displays underscores as spaces.
- **Defaults** are the values used when adding a fresh block. Example graphs can override them. The default Seeded noise block has four octaves, for example, while the supplied filter reconstructions use five.
- **Coordinates** `X,Y` denote integer world samples. For chunk index `c`, local sample `i` and resolution `R`, the corresponding world coordinate is `c × (R − 1) + i`. Neighboring chunks share a border. Lowercase `x,y,z` are data carried by wires. Changing a coordinate wire affects only the blocks that consume it.
- **Height units** matter when chaining filters. A source deals in its own output units. The two complete erosion filters divide the input by its declared amplitude and apply their own output amplitude at the end. Scalar math blocks usually declare amplitude one, even if an earlier source had a different amplitude.
- **Precision** matters for exact reconstruction. The native component evaluator carries intermediate results in double precision. Passing through a conventional generator or a terrain buffer can round values to float32. The original Multiply and Subtract blocks remain available alongside Product and Difference.
- **Previews** scale channels independently for display. In Automatic mode the first channels supply red, green and blue, with a single field shown in grayscale. Select a socket to inspect it alone. Signed preview places zero at mid-gray. Neither preview mode changes the underlying field.
- **Formulas** use `sat(t) = clamp(t, 0, 1)`, `lerp(a,b,t) = a + (b − a) × t`, and `^` for exponentiation. An octave is one frequency level. Every octave runs at the same world location, even when it samples a different frequency.

## Complete terrain generators

### Musgrave ridges

Generates an entire mountain surface from coordinates. No source heightmap is required. The [expanded Musgrave graph](../tools/examples/reconstructions/Musgrave/modular.json) exposes each octave.

- **Inputs**  `warp_x`?, `warp_y`?
- **Outputs**  `height`, `ridge`
- **Defaults**  `seed=42`, `scale=0.012`, `amplitude=1`, `octaves=6`, `lacunarity=2`, `hurst=1`, `offset=1`, `gain=2`, `distortion=1`
- **Block type**  `musgrave`

1. Form `p = (X × scale, Y × scale, 0)`. With both warp sockets empty, evaluate [Vector noise](#vector-noise) once at that point. Connecting **either** socket replaces all three components with `(warp_x, warp_y, 0)`, with zero for a missing axis. Add `distortion × vector` to `p`. Zero distortion disables the warp.
2. Start `total = 0`, `weight = 1`. For octave `i`, take [Classic Perlin 3D](#classic-perlin-3d) at `p × lacunarity^i`, using the same seed. [Ridge profile](#ridge-profile) folds the noise and [Ridge octave](#ridge-octave) accumulates the weighted result. Stop if the next weight is zero.
3. Return `height = amplitude × total`. The visualization ridge comes **only from octave zero**. Later octaves change the surface without changing that ridge. Height can exceed one.

Use 1–16 octaves and lacunarity 1–16. Increasing `hurst` suppresses fine detail. Larger `gain` lets more of it survive in low-signal areas. `offset` sets the height of the fold at noise zero. Both Hurst and gain must be nonnegative. One unit of displacement here spans `1 / scale` world samples.

### Grenier ravines

Adds slope-oriented ravines to an existing surface. The [expanded Grenier graph](../tools/examples/reconstructions/Grenier/modular.json) shows the two levels separately.

- **Inputs**  `source`, `slope_x`?, `slope_y`?, `amplitude_mask`?
- **Outputs**  `height`, `ridge`, `delta`, `phase`
- **Defaults**  `seed=936`, `scale=0.025`, `amplitude=1`, `frequency=6`, `ravine_amplitude=0.12`, `second_frequency_ratio=3`, `second_amplitude_ratio=0.3`, `rounding=0.1`, `crest_amplitude=0`, `crest_octaves=4`, `second_level=true`, `radial_attenuation=true`
- **Block type**  `grenier`

1. Divide the source by its declared amplitude. Without slope inputs, compute adjacent central differences as in [Height and slope](#height-and-slope). Alternatively supply **both** raw [Slope X](#slope-x) and [Slope Y](#slope-y) fields. The block divides those inputs by the source amplitude and filter scale itself. Feeding already scaled slopes here applies that conversion twice.
2. Set `amount = ravine_amplitude × sat(amplitude_mask)`, using 1 for an absent mask. Sample at `(X,Y) × scale`. [Perpendicular](#perpendicular), [Oriented Gabor](#oriented-gabor) and [Phasor profile](#phasor-profile) produce the first profile at `frequency`. Its phase in radians and ridge pass straight to the corresponding sockets.
3. If `second_level` is on, [Enhance slope](#enhance-slope) redirects the second pattern. Its frequency is multiplied by `second_frequency_ratio`. [Crest noise](#crest-noise) adds optional fine detail. [Ravine detail](#ravine-detail) combines the levels using `second_amplitude_ratio` and `crest_amplitude`.
4. Compose the normalized base and detail. `delta` is the detail multiplied by output amplitude. With the defaults the profile raises shoulders around lower channels, so the change can be entirely positive. A zero mask removes the change while leaving the first phase and ridge available.

Use positive frequency, a second frequency ratio of at least one, rounding in [0, 1] and 1–12 crest octaves. Ravine amplitude, crest amplitude and second amplitude ratio must be nonnegative. Both levels share rounding and radial attenuation.

### Johansen erosion

Applies Rune Skovbo Johansen’s slope-guided filter to a base. It evaluates a local pattern at each world sample. There is no shared water or sediment simulation.

- **Inputs**  `source`
- **Outputs**  `height`, `ridge`, `delta`
- **Defaults**  `seed=1122`, `scale=0.025`, `amplitude=1`, `erosion_scale=0.15`, `strength=0.22`, `octaves=5`
- **Block type**  `erosion_filter`

1. [Height and slope](#height-and-slope) divides by the positive source amplitude and converts slopes to filter units, with `johansen_precision` enabled. Coordinates use the filter’s `scale`.
2. [Altitude fade](#altitude-fade) and [Erosion setup](#erosion-setup) initialize the state. `erosion_scale` controls the starting feature size and also multiplies initial strength. Raising `strength` increases relief and how strongly the next octave turns.
3. Repeat [Phacelle noise](#phacelle-noise) and [Erosion octave](#erosion-octave) with the selected seed for 0–16 octaves. [Erosion finish](#erosion-finish) computes the final change and ridge. The single block uses the modular defaults for hidden controls, including zero offset.
4. `height = amplitude × (normalized base + change)`. `delta = amplitude × change`. At zero strength the height returns to the scaled base, but the ridge can still vary.

Use the [expanded graph](../tools/examples/reconstructions/Johansen/modular.json) to alter individual steps or the [stack graph](../tools/examples/reconstructions/Johansen/stack.json) to change all iterations together.

## Coordinates and warping

### World X

Returns `X × scale × amplitude` at the current integer world sample. Every row has the same ramp. Use it as a position-dependent mask input or as an explicit horizontal coordinate.

- **Inputs**  None
- **Outputs**  `height`
- **Defaults**  `scale=1`, `amplitude=1`
- **Block type**  `world_x`

### World Y

Returns `Y × scale × amplitude`. Every column has the same ramp. This Y runs along the sample grid. Elevation travels on the height wire.

- **Inputs**  None
- **Outputs**  `height`
- **Defaults**  `scale=1`, `amplitude=1`
- **Block type**  `world_y`

### Scaled coordinates

Emits `(X × scale, Y × scale, z)`. The Z value is a constant slice through a 3D noise volume. Increasing scale makes features smaller in world samples. Set scale to 0.025 for the supplied erosion graphs and 0.012 for the supplied Musgrave graph.

- **Inputs**  None
- **Outputs**  `x`, `y`, `z`
- **Defaults**  `scale=0.012`, `z=0`
- **Block type**  `coordinates`

### Displace coordinates

Computes `(x + distortion × dx, y + distortion × dy, z + distortion × dz)`. Each missing displacement is zero. All three components use the original input point. Feed the resulting coordinates into a sampler such as Classic Perlin 3D. A negative distortion reverses the displacement. This block does no sampling or interpolation itself.

- **Inputs**  `x`, `y`, `z`, `dx`?, `dy`?, `dz`?
- **Outputs**  `x`, `y`, `z`
- **Defaults**  `distortion=1`
- **Block type**  `displace`

### Domain warp

Looks up a completed source field at a displaced position. At the original world sample, read the warp fields and compute `q = (X + strength_x × warp_x, Y + strength_y × warp_y)`. Each absent axis contributes zero. The strengths are in world samples. A value of 0.25 at strength 16 reads four samples farther along that axis.

- **Inputs**  `source`, `warp_x`?, `warp_y`?
- **Outputs**  `height`
- **Defaults**  `strength_x=16`, `strength_y=16`
- **Block type**  `domain_warp`

Bilinearly interpolate the four integer source samples around `q`. The native generator can warp a requested companion layer in the same way. The editor exposes a primary height socket here. To route a warped ridge independently, warp the original ridge socket with identical controls in a second block. Use two different signed noise seeds for a warp without a systematic positive shift.

## Noise sources

### Seeded noise

Builds seeded 2D fractal gradient noise. Start at `(X,Y) × scale`. Each octave picks one of eight unit gradients per lattice corner, interpolates their dot products with the quintic fade `6t⁵ − 15t⁴ + 10t³`, multiplies by 1.6 and clamps to [−1, 1]. Each octave derives a separate seed from `seed + i`.

- **Inputs**  None
- **Outputs**  `height`
- **Defaults**  `seed=42`, `scale=0.025`, `amplitude=1`, `octaves=4`, `lacunarity=2`, `persistence=0.5`, `signed=false`
- **Block type**  `noise`

`lacunarity` multiplies the sampling frequency each octave. `persistence` multiplies its weight. Divide the weighted sum by the sum of weights to obtain `n`. With `signed` on, emit `amplitude × n`. Otherwise emit `amplitude × (n + 1) / 2`. Use signed mode for displacement and unsigned mode for a base or mask. Supported ranges are 1–16 octaves, lacunarity 1–16 and persistence 0–1.

### Legacy Perlin

Samples a 2D gradient field at `scale × (X,Y)` with a fixed 256-entry permutation table, quintic interpolation and corner gradients of the form `±u ± 2v`. Returns `amplitude × (noise + 1) / 2` without a final clamp. A wired integer shuffles the table deterministically. Seed zero and disconnected seeds keep the original permutation. Use this block to reproduce older terrain.

- **Inputs**  None
- **Outputs**  `height`
- **Defaults**  `seed=42`, `scale=0.025`, `amplitude=1`
- **Block type**  `legacy_perlin`

### Legacy Brownian

Sums four [Legacy Perlin](#legacy-perlin) evaluations at 1×, 2×, 4× and 8× the base scale, weighted by 1, 0.5, 0.25 and 0.125. The result is divided by 1.875. The amplitude applies to the whole result. A connected seed sets the same permutation for all four octaves.

- **Inputs**  None
- **Outputs**  `height`
- **Defaults**  `seed=42`, `scale=0.025`, `amplitude=1`
- **Block type**  `legacy_brownian`

### Voronoi

Samples a 3D cellular field at `(X × scale, Y × scale, seed)`. Each lattice cell has one deterministic jittered point. The generator searches the surrounding 3 × 3 × 3 cells and returns `amplitude × min(1, nearest Euclidean distance)`. Cell centers form pits. The seed chooses a Z slice, so use modest integer values that remain distinct as float coordinates.

- **Inputs**  None
- **Outputs**  `height`
- **Defaults**  `seed=42`, `scale=0.025`, `amplitude=1`
- **Block type**  `voronoi`

### White noise

Hashes the integer X and Y coordinates and the seed converted to 32 bits. The output is one of 1,000 values from 0 through 0.999 in steps of 0.001, multiplied by amplitude. Adjacent samples have no interpolation. The exposed `scale` setting is ignored.

- **Inputs**  None
- **Outputs**  `height`
- **Defaults**  `seed=42`, `scale=1`, `amplitude=1`
- **Block type**  `white_noise`

### Vector noise

Evaluates the same seeded [Classic Perlin 3D](#classic-perlin-3d) field three times at the incoming point. Add 0.5 to all axes for `dx`, 3.83 for `dy` and 8.27 for `dz`. The implementation uses `0.5 + 3.33` and `0.5 + 7.77` for the last two shifts. These are three displacement values. Connect them to [Displace coordinates](#displace-coordinates) to move a point.

- **Inputs**  `x`, `y`, `z`
- **Outputs**  `dx`, `dy`, `dz`
- **Defaults**  `seed=42`
- **Block type**  `vector_noise`

### Classic Perlin 3D

Evaluates **one** signed 3D gradient noise sample. Multiply each input coordinate by `lacunarity` once per octave index. Index zero leaves the coordinates unchanged. A seed-local table supplies unit gradients at the eight corners. Cubic interpolation uses `t² × (3 − 2t)`. The field repeats every 256 lattice units along each axis.

- **Inputs**  `x`, `y`, `z`
- **Outputs**  `noise`
- **Defaults**  `seed=42`, `octave=0`, `lacunarity=2`
- **Block type**  `perlin3`

Use indices 0–15 and lacunarity 1–16. To match Musgrave, keep the same seed in every octave and match each index and lacunarity to its Ridge octave block.

## Slopes and directions

### Slope X

Computes `[H(X + step,Y) − H(X − step,Y)] / (2 × step)`. A positive result means the field rises toward increasing X. The integer step is 1–1024 world samples. A larger step measures a wider trend and may miss short features. No amplitude or coordinate-scale correction is applied.

- **Inputs**  `source`
- **Outputs**  `height`
- **Defaults**  `step=1`
- **Block type**  `gradient_x`

### Slope Y

Computes `[H(X,Y + step) − H(X,Y − step)] / (2 × step)`. Pair with Slope X at the same integer step (1–1024) for a gradient in world samples. Neighbor reads cross chunk boundaries. For slope magnitude, connect both to [Normalize vector](#normalize-vector) and read `length`.

- **Inputs**  `source`
- **Outputs**  `height`
- **Defaults**  `step=1`
- **Block type**  `gradient_y`

### Height and slope

Converts a source into a base height and its two partial derivatives. Let `A` be the declared amplitude of the directly connected source. It must be positive. Let `s` be this block’s scale.

- **Inputs**  `source`
- **Outputs**  `height`, `slope_x`, `slope_y`
- **Defaults**  `scale=0.025`, `johansen_precision=false`
- **Block type**  `surface`

```text
height  = H(X, Y) / A
slope_x = (H(X+1, Y) − H(X−1, Y)) / (2 × A × s)
slope_y = (H(X, Y+1) − H(X, Y−1)) / (2 × A × s)
```

The derivatives measure change per scaled coordinate unit. Use the same `scale` as [Scaled coordinates](#scaled-coordinates). With `A = 2`, `s = 0.025` and a neighbor difference of 0.1, the slope is 1. The raw Slope X or Y block would return 0.05.

Leave `johansen_precision` off for Grenier, which subtracts in double precision. Turning it on subtracts the two float32 neighbor samples before multiplying by the reciprocal denominator. This small rounding difference can propagate through Johansen’s later octaves.

### Normalize vector

Emits `length = sqrt(x² + y²)` and the components `(x / length, y / length)`. A zero input returns three zeros. Use the first two outputs to keep direction without strength, or the third as a steepness field.

- **Inputs**  `x`, `y`
- **Outputs**  `x`, `y`, `length`
- **Block type**  `normalize`

### Perpendicular

Returns the unit vector `(-y, x) / hypot(x,y)`. If length is at most 10⁻¹², the fallback is `(1,0)`. For an uphill gradient this gives a direction along a contour. Grenier’s waves vary in this direction, leaving elongated channels along the slope.

- **Inputs**  `x`, `y`
- **Outputs**  `x`, `y`
- **Block type**  `direction`

## Math and masks

### Constant value

Emits the same finite value at every point. Use it for a uniform amount, a mask or a test surface. A constant can look black in a thumbnail because the preview has no range to stretch.

- **Inputs**  None
- **Outputs**  `height`
- **Defaults**  `value=0.5`
- **Block type**  `constant`

### Combine

With `operation = mix`, compute `lerp(first, second, t)` where `t = sat(mask)` if wired, otherwise `t = sat(factor)`. A mask replaces the factor. Zero selects first and one selects second. The other operations return `first + second` or `first × second` and ignore both controls. Only the selected scalar fields participate. Blend two ridge maps separately if needed.

- **Inputs**  `first`, `second`, `mask`?
- **Outputs**  `height`
- **Defaults**  `operation=mix`, `factor=0.5`
- **Block type**  `combine`

### Add

Returns `first + second` without clamping. To add a signed detail layer once, use the filter’s `delta` as second. Using a filter’s final height here can add the base twice.

- **Inputs**  `first`, `second`
- **Outputs**  `value`
- **Block type**  `add`

### Product

Returns `first × second` without clamping. The sign of either input matters. Use a clamped [0, 1] second input for attenuation or a negative constant to invert a change.

- **Inputs**  `first`, `second`
- **Outputs**  `value`
- **Block type**  `product`

### Multiply

Returns `first × second` through the original float32 generator. A mask of 0.25 leaves a quarter of the signal. [Product](#product) performs the same operation within the modular evaluator.

- **Inputs**  `first`, `second`
- **Outputs**  `height`
- **Block type**  `multiply`

### Difference

Returns `first − second`. In the comparison graphs, first is the original socket and second is its reconstructed counterpart. Use a signed preview to see the direction of the error.

- **Inputs**  `first`, `second`
- **Outputs**  `value`
- **Block type**  `difference`

### Subtract

Returns `first − second` through the original float32 generator. Swapping the inputs reverses the sign. Use [Difference](#difference) inside a modular calculation to retain intermediate precision.

- **Inputs**  `first`, `second`
- **Outputs**  `height`
- **Block type**  `subtract`

### Absolute

Returns `abs(value)`. It folds negative samples above zero. Place it after Difference to see the magnitude of an error regardless of which branch is higher.

- **Inputs**  `value`
- **Outputs**  `value`
- **Block type**  `absolute`

### Clamp

Limits each value to the closed interval [minimum, maximum]. Values already inside are unchanged. The minimum cannot exceed the maximum. Clamping a signed ridge to [0, 1] discards its negative half. To preserve both halves, add 1 and multiply by 0.5 instead.

- **Inputs**  `value`
- **Outputs**  `value`
- **Defaults**  `minimum=0`, `maximum=1`
- **Block type**  `clamp`

### Power

Raises the input to `exponent`. On [0, 1], powers above one suppress weaker values and powers between zero and one lift them. A negative base with a fractional power or zero with a negative power may yield a non-finite result and stop the mesh or export. Use Absolute first if you intend to raise the magnitude.

- **Inputs**  `value`
- **Outputs**  `value`
- **Defaults**  `exponent=2`
- **Block type**  `power`

### Smoothstep

Set `t = sat((value − low) / (high − low))` and emit `t² × (3 − 2t)`. The output is zero below the lower edge and one above the upper edge, with a smooth transition and flat ends. Require `low < high`. Useful for applying detail gradually above a chosen elevation.

- **Inputs**  `value`
- **Outputs**  `value`
- **Defaults**  `low=0`, `high=1`
- **Block type**  `smoothstep`

## Musgrave components

### Ridge profile

Computes `signal = (offset − abs(noise))²`. At the default offset, noise near zero becomes a high narrow crest. The separate color field is `ridge = 2 × sat(signal) − 1`. The signal itself remains unclamped. For noise −0.25 and offset 1, signal is 0.5625 and ridge is 0.125.

- **Inputs**  `noise`
- **Outputs**  `signal`, `ridge`
- **Defaults**  `offset=1`
- **Block type**  `ridge_profile`

### Ridge octave

Adds one already shaped signal to a running multifractal. Feed `signal` from Ridge profile. The missing initial total is zero and the missing weight is one. Wire both outputs to the following octave.

- **Inputs**  `signal`, `total`?, `weight`?
- **Outputs**  `total`, `weight`
- **Defaults**  `octave=0`, `hurst=1`, `lacunarity=2`, `gain=2`
- **Block type**  `ridge_octave`

```text
weighted = signal × incoming_weight
frequency = lacunarity^octave
total = incoming_total + weighted × frequency^(−hurst)
weight = sat(gain × weighted)
```

The next weight uses the signal **before** spectral attenuation. Increasing Hurst damps high frequencies while gain controls where later details can survive. An incoming weight of zero stops further contributions in a connected chain. Indices run from 0 to 15. Lacunarity is 1–16 and gain and Hurst are nonnegative.

## Grenier components

### Oriented Gabor

Creates a complex wave field and its spatial derivatives. Use scaled coordinates and a unit direction such as the output of Perpendicular. The block takes the direction as supplied. Its magnitude also affects the phase rate.

- **Inputs**  `x`, `y`, `dir_x`, `dir_y`
- **Outputs**  `real`, `imag`, `real_dx`, `real_dy`, `imag_dx`, `imag_dy`
- **Defaults**  `seed=936`, `frequency=6`, `second=false`, `ratio=3`
- **Block type**  `gabor`

With `second` off, effective frequency `f = frequency`. Switching it on selects a separate seed stream and uses `f = frequency × ratio`. Frequency must be positive and ratio at least one. Each cell has one deterministic jittered center. The block visits a 5 × 5 neighborhood around `floor(f × (x,y))`. For displacement `d` from each center it computes

```text
σ = 0.5 / f
g = exp(−dot(d,d) / (2σ²))
angle = 2π × f × dot(d, direction)
real += g × cos(angle)
imag += g × sin(angle)
```

Weights below 10⁻⁸ are skipped. The other four outputs differentiate the Gaussian and the wave along X and Y, holding the local direction fixed. Connect all six outputs by name to Phasor profile. They describe a field before any height shaping.

### Phasor profile

Converts the Gabor field into a rounded ravine profile. Let `r = rounding` in [0, 1]. Phase zero is the bottom of the profile and ±π marks its high side.

- **Inputs**  `real`, `imag`, `real_dx`, `real_dy`, `imag_dx`, `imag_dy`
- **Outputs**  `height`, `grad_x`, `grad_y`, `ridge`, `phase`
- **Defaults**  `rounding=0.1`, `radial_attenuation=true`
- **Block type**  `profile`

```text
phase = atan2(imag, real)
radius = hypot(real, imag)
angular = sqrt((1 + 2√r) × (phase / π)² + r) − √r
w = (2 / π) × atan(24 × radius)    if radial_attenuation is on, else 1
height = w × angular + (1 − w) × 0.5
ridge = −cos(phase)
```

Higher rounding softens the valley bottom. Radial attenuation moves weak, ambiguous waves toward height 0.5. `grad_x` and `grad_y` estimate how this profile changes in space. The code perturbs the real and imaginary values by ±0.001 to estimate the two profile derivatives, then applies the chain rule with the four field derivatives. This height is a pattern before amplitude and base composition.

### Enhance slope

Returns both components of `slope + amount × profile_gradient`. Feed the first profile’s `grad_x` and `grad_y` here. The next level then follows the base plus the first ravines. With amount zero the original slope passes through. If amount varies spatially, this formula omits derivatives of the amount field.

- **Inputs**  `slope_x`, `slope_y`, `grad_x`, `grad_y`, `amount`
- **Outputs**  `slope_x`, `slope_y`
- **Block type**  `enhance`

### Crest noise

Builds a mask from first-level phase using `smoothstep(0.25π, 0.35π, abs(phase))`. Near a valley the mask is zero. It reaches one toward a crest. The `detail` output is that mask multiplied by signed fractal noise sampled at `(x,y) × frequency × 4` with a separate seed stream, lacunarity 2 and persistence 0.5. Use positive frequency and 1–12 octaves. The `mask` socket exposes the envelope alone. The following Ravine detail block sets its contribution.

- **Inputs**  `x`, `y`, `phase`
- **Outputs**  `detail`, `mask`
- **Defaults**  `seed=936`, `frequency=6`, `crest_octaves=4`
- **Block type**  `crest`

### Ravine detail

Computes a change in normalized base units. Connect profile heights to `first` and `second`, and the already masked Crest noise detail to `crest`. Each missing optional field contributes zero.

- **Inputs**  `first`, `amount`, `crest`?, `second`?
- **Outputs**  `delta`
- **Defaults**  `crest_amplitude=0`, `second_amplitude_ratio=0.3`
- **Block type**  `detail`

```text
delta = amount × first
      + amount × crest_amplitude × crest
      + amount × second_amplitude_ratio × first × second
```

The multiplication by the first profile suppresses second-level detail near the primary valley bottoms. A zero crest amplitude disables the crest contribution even with a connected wire. The modular block uses `amount` directly, so clamp a custom mask upstream. To get the final surface, feed this delta and the normalized base to [Height composition](#height-composition).

## Johansen components

### Mask functions

The setup and octave blocks use two small functions. `ease` opens a mask quickly near zero. `start` rounds the beginning of a linear ramp. Here `w` is the rounding width.

```text
ease(t) = 1 − (1 − sat(t))²
start(t,w) = t                  when w ≤ 0
             t² / (2w)         when w > 0 and t < w
             t − w / 2         otherwise
```

Each iteration has separate input and output sockets for the state. Feed the outputs into the **next** octave. A wire back to the same block would create a cycle.

### Altitude fade

Maps normalized base height to `clamp(2 × (height − valley_altitude) / (peak_altitude − valley_altitude) − 1, −1, 1)`. The valley threshold gives −1, the midpoint gives zero and the peak threshold gives +1. The peak must be higher than the valley. In Johansen’s filter this value guides both the first height change and the initial ridge target.

- **Inputs**  `height`
- **Outputs**  `fade`
- **Defaults**  `valley_altitude=0.2`, `peak_altitude=0.8`
- **Block type**  `altitude_fade`

### Erosion setup

Initializes the eleven fields that travel through the octave chain. Feed both normalized derivatives from Height and slope plus Altitude fade. The setup changes no terrain by itself.

- **Inputs**  `slope_x`, `slope_y`, `fade`
- **Outputs**  `delta`, `magnitude`, `slope_x`, `slope_y`, `mask`, `ridge_mask`, `target`, `fade`, `strength`, `frequency`, `rounding`
- **Defaults**  `erosion_scale=0.15`, `strength=0.22`, `cell_scale=0.7`, `crease_rounding=0`, `ridge_rounding=0.1`, `input_rounding=0.1`, `input_onset=1.25`, `ridge_input_onset=2.8`, `assumed_slope=0.7`, `assumed_slope_mix=1`
- **Block type**  `erosion_start`

| State socket | Initial value and role |
| --- | --- |
| `delta` | 0. Accumulates signed changes. |
| `magnitude` | 0. Accumulates octave strengths for the final offset. |
| `slope_x`, `slope_y` | Blend of the incoming slope and a vector in its direction with length `assumed_slope`. The blend factor is `assumed_slope_mix` in [0, 1]. Zero slope stays zero. |
| `mask` | How much the first wave replaces the altitude fade. Computed from actual slope before the assumed-slope blend. |
| `ridge_mask` | How much the first wave steers the ridge target. |
| `target`, `fade` | Both start at the incoming fade clamped to [−1, 1]. They evolve separately for ridge and height. |
| `strength` | `strength × erosion_scale`. This is the amplitude used by the first octave. |
| `frequency` | `1 / (erosion_scale × cell_scale)`. Both scales must be positive. |
| `rounding` | 1. Multiplies the per-octave rounding width. |

The onset controls determine how quickly the masks open as the slope steepens. Using the [mask functions](#mask-functions), the exact initial masks are

```text
L = max(length(input_slope), 10⁻¹⁰)
r = lerp(crease_rounding, ridge_rounding, sat(fade + 0.5)) × input_rounding
mask = ease(start(L × input_onset, r × input_onset))
ridge_mask = ease(L × ridge_input_onset)
```

The assumed vector is `input_slope × assumed_slope / L`. Keep `cell_scale` consistent with the Phacelle or stack block when reconstructing the original.

### Phacelle noise

Builds one local wave oriented by the current gully slope. Connect scaled X and Y, then pass the current state’s slope and frequency. The two phase outputs drive height and masking. The side vector steers the next octave.

- **Inputs**  `x`, `y`, `slope_x`, `slope_y`, `frequency`
- **Outputs**  `cosine`, `sine`, `side_x`, `side_y`
- **Defaults**  `seed=1122`, `cell_scale=0.7`, `normalization=0.5`
- **Block type**  `phacelle`

1. Normalize the slope to `u`, using zero for lengths at most 10⁻¹⁰. Set `p = (x,y) × frequency` and `v = (−u.y, u.x) × cell_scale × 2π`.
2. Visit a 4 × 4 neighborhood with offsets −1 through 2 around `floor(p)`. Each seed-dependent cell pivot has jitter in [−0.5, 0.5) on each axis. For displacement `d` from a pivot, keep squared distances below 2.249954837665299.
3. Average the cosine and sine of `dot(d,v) + π/2`, weighted by `exp(−2 × dot(d,d)) − 0.01111`. With negligible total weight the phase pair is zero.
4. Divide the averaged pair by `max(length(pair), 1 − normalization, 10⁻¹⁰)`. Higher normalization strengthens weak blended waves. Return `side = −frequency × v` as two additional scalars.

Keep `cell_scale` positive and `normalization` in [0, 1]. These are wave components, so feeding cosine directly into Output shows the pattern before erosion.

### Erosion octave

Advances the [eleven state fields](#erosion-setup) by one octave. Connect the four Phacelle outputs and every previous state socket by name. The following updates happen in order. The symbol `slope` groups the two slope wires and `side` groups the two side wires.

- **Inputs**  `delta`, `magnitude`, `slope_x`, `slope_y`, `mask`, `ridge_mask`, `target`, `fade`, `strength`, `frequency`, `rounding`, `cosine`, `sine`, `side_x`, `side_y`
- **Outputs**  `delta`, `magnitude`, `slope_x`, `slope_y`, `mask`, `ridge_mask`, `target`, `fade`, `strength`, `frequency`, `rounding`
- **Defaults**  `gully_weight=0.5`, `detail=1.5`, `crease_rounding=0`, `ridge_rounding=0.1`, `gully_onset=1.25`, `ridge_gully_onset=1.5`, `gain=0.5`, `lacunarity=2`, `octave_rounding=2`
- **Block type**  `erosion_step`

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
strength *= gain
frequency *= lacunarity
rounding *= octave_rounding
```

`gully_weight` affects both slope steering and height. Higher `detail` keeps more of a partially open mask. The two onset values separately control how quickly the height and ridge masks open with the sine magnitude. Crease and ridge rounding soften the transition at opposite wave phases. Gain, lacunarity and octave rounding apply to the **next** step.

For example, with mask 1, strength 0.04, cosine −0.5 and gully weight 0.5, this octave adds −0.01 to delta and 0.04 to magnitude.

### Erosion stack

Repeats [Phacelle noise](#phacelle-noise) followed by [Erosion octave](#erosion-octave) internally. The incoming state supplies the starting frequency and strength. Coordinates stay fixed while slope and frequency evolve. Each iteration uses the same seed, cell scale, normalization and octave parameters.

- **Inputs**  `delta`, `magnitude`, `slope_x`, `slope_y`, `mask`, `ridge_mask`, `target`, `fade`, `strength`, `frequency`, `rounding`, `x`, `y`
- **Outputs**  `delta`, `magnitude`, `slope_x`, `slope_y`, `mask`, `ridge_mask`, `target`, `fade`, `strength`, `frequency`, `rounding`
- **Defaults**  `gully_weight=0.5`, `detail=1.5`, `crease_rounding=0`, `ridge_rounding=0.1`, `gully_onset=1.25`, `ridge_gully_onset=1.5`, `gain=0.5`, `lacunarity=2`, `octave_rounding=2`, `seed=1122`, `cell_scale=0.7`, `normalization=0.5`, `octaves=5`
- **Block type**  `erosion_stack`

An octave count of zero passes the state through. The maximum is 16. Use a stack for repeated settings or individual pairs to tune one level independently. A stack can also continue after a hand-wired octave. Connect its outputs to Erosion finish to obtain a terrain change and a color field.

### Erosion finish

Converts the final state to a change and ridge. Connect `initial_fade` to the original Altitude fade, even after many iterations.

- **Inputs**  `delta`, `magnitude`, `target`, `ridge_mask`, `initial_fade`
- **Outputs**  `delta`, `ridge`, `offset`
- **Defaults**  `height_offset=0`, `height_offset_fade=0`
- **Block type**  `erosion_end`

```text
offset = lerp(height_offset, −initial_fade, height_offset_fade) × magnitude
delta = incoming_delta + offset
ridge = target × (1 − ridge_mask)
```

At default settings the offset is zero. Setting `height_offset_fade` to one applies the negative initial fade times accumulated magnitude. A smaller remaining ridge mask lets more of the signed target through. The returned delta already includes offset. Adding offset a second time would double it.

## Composition and output

### Extract channel

Copies the selected input socket to a single `value` output. Choose the channel by dragging from the named source socket. For example, connect `Grenier ravines.phase` to isolate radians for a downstream scalar block. No conversion or range remapping is applied.

- **Inputs**  `source`
- **Outputs**  `value`
- **Block type**  `channel`

### Pack layers

Pairs two required fields as height and ridge. The values pass through as float32 and the native buffer includes the second layer when requested. This is useful for grouping fields before another layer-aware operation. A new explicit Output connection still needs a separate ridge wire for ridge export.

- **Inputs**  `height`, `ridge`
- **Outputs**  `height`, `ridge`
- **Block type**  `pack`

### Height composition

Requires at least one of `base` or `delta`. Missing values are zero. This is the shared final stage for all three reconstructions.

- **Inputs**  `base`?, `delta`?, `ridge`?
- **Outputs**  `height`, `ridge`, `delta`
- **Defaults**  `amplitude=1`
- **Block type**  `compose`

```text
height = amplitude × (base + delta)
delta_out = amplitude × delta
ridge_out = ridge
```

The ridge passes through unchanged and an unwired ridge socket reads zero. A companion layer is available on the composed native result when a ridge input is present and the layer is requested. For a normalized base of 0.6, a delta of −0.1 and amplitude 2, the outputs are height 1.0 and delta −0.2. If a filter already supplies a scaled delta, keep that distinction in mind before multiplying again.

### Output

The permanent endpoint of the editor. Its required input is labeled **height** and stored as `source` in JSON. Connect any scalar here to inspect it as geometry. The optional **ridge** wire supplies the companion map. The rotating mesh uses only height. No output sockets leave this block.

- **Inputs**  `source`, `ridge`?
- **Outputs**  None
- **Block type**  `output`

- New explicit connections export one float per sample unless a ridge is connected and ridge export is enabled. Two layers use interleaved pairs `[height, ridge]`. Older saves without a named height socket can pass along the generator’s existing ridge.
- Resolution `R` includes both borders. A grid of `Cx × Cy` chunks yields `[Cx × (R − 1) + 1] × [Cy × (R − 1) + 1]` pixels. Start coordinates choose the first chunk. Workers control concurrent requests.
- Height PNG export maps the stitched minimum and maximum to 0 and 65535. A constant height produces zero-valued pixels. The adjacent JSON stores the original range. Ridge PNG export maps [−1, 1] to [0, 65535] and clips outside that range. Zero ridge is mid-gray.
- The viewer’s **Vertical scale** multiplies raw height differences and applies only to the 3D view. Changing it leaves graph values and PNGs unchanged.

## Wiring examples

**Restrict erosion to steep areas.** Connect the same source to Slope X and Slope Y. Feed both into Normalize vector and send `length` to Smoothstep. For raw slopes, try `low=0.005` and `high=0.03` as a starting point. Connect the result to Grenier’s `amplitude_mask`. Both thresholds are in height units per world sample. Adjust them for the amplitude of the source.

**Combine two filters without adding the base twice.** Start with a unit-amplitude base and set both filter amplitudes to one. Feed that base to Grenier and Johansen in parallel. Mix their two `delta` sockets with Combine, then connect the result to `Height composition.delta` and the original source to `base`. Supply the desired ridge separately. For sequential erosion, feed the first filter’s complete height into the second filter instead.

**Check a reconstruction.** Open a [comparison graph](reconstructions/README.md). The height and ridge branches each take an absolute difference. Changing only the original seed should make differences visible. For a numerical check use the [verification script](../tools/verify_reconstructions.py), which reads the raw samples before display scaling.

## Implementation links

| Area | Source |
| --- | --- |
| Editor sockets, saved fields and defaults | [Graph definitions](../tools/terrain_graph.py) and [component definitions](../tools/terrain_components.py) |
| Scalar math, warping and gradients | [Original scalar generators](../HeightmapGenerator/library/core/ScalarGraphGenerators.cpp) and [modular evaluator](../HeightmapGenerator/library/core/TerrainComponent.cpp) |
| Noise sources | [Seeded noise](../HeightmapGenerator/library/core/WorldNoise.h), [legacy Perlin and Brownian](../HeightmapGenerator/library/core/PerlinGenerator.cpp), [Voronoi](../HeightmapGenerator/library/core/VoronoiGenerator.cpp) and [white noise](../HeightmapGenerator/library/core/Helpers.h) |
| Musgrave | [Complete generator](../HeightmapGenerator/library/core/MusgraveGenerator.cpp) and [classic noise](../HeightmapGenerator/library/core/ClassicNoise.h) |
| Grenier | [Complete generator](../HeightmapGenerator/library/core/GrenierGenerator.cpp) and [wave field and profile](../HeightmapGenerator/library/core/RavineKernel.h) |
| Johansen | [Complete generator](../HeightmapGenerator/library/core/ErosionFilterGenerator.cpp) and [Phacelle and octave updates](../HeightmapGenerator/library/core/ErosionKernel.h) |

[Back to the block index](#block-index)

"""Each block type has a short description and its main equations."""

BLOCK_HELP = {
    "input": (
        "Expose named graph-wide numbers. Purple squares carry integers and teal squares carry "
        "floats. Use one integer to drive multiple seeds.",
        "number = Value if supplied, otherwise Default",
    ),
    "scalar_math": (
        "Calculate one number for the entire graph. Connect either operand or type it. "
        "Integer operations include shifts and bitwise AND, OR and XOR.",
        "absolute = |a|\nOther operations: a op b",
    ),
    # Terrain
    "musgrave": (
        "Sums ridges across octaves. Each octave bends its own point and sets the next layer’s weight. "
        "Raise Hurst to soften fine detail.",
        "initial weight = 1\n"
        "f = lacunarity^octave     p = f × scale × (X, Y, 0)\n"
        "n = Perlin3D(p + distortion × vector noise(p))\n"
        "s = weight × (offset − |n|)²\n"
        "next weight = clamp(gain × s, 0, 1)\n"
        "height = amplitude × Σ(s / f^hurst)",
    ),
    "grenier": (
        "Blurs the source and adds ravines along its slopes. The pattern combines the main ravines "
        "with crest noise and a second level. The mask defaults to 1.",
        "m = clamp(amplitude mask, 0, 1)\n"
        "base = [m × blurred + (1 − m) × source] / source amplitude\n"
        "amount = ravine amplitude × m\n"
        "delta = amplitude × amount × pattern\n"
        "height = amplitude × base + delta",
    ),
    "erosion_filter": (
        "Shapes gullies and ridges along slopes. Each octave contributes its updated fade "
        "times its strength. Raise strength for deeper relief.",
        "base = source / source amplitude\n"
        "delta = amplitude × Σ(fade × strength)\n"
        "height = amplitude × base + delta",
    ),

    # Coordinates
    "world_x": (
        "Returns the horizontal position of each sample. Use it to vary a mask from left to "
        "right.",
        "height = X × scale × amplitude",
    ),
    "world_y": (
        "Returns the row position of each sample. Use it to vary a mask along the Y axis.",
        "height = Y × scale × amplitude",
    ),
    "coordinates": (
        "Scales world X and Y for noise sampling. Change Z to explore a different slice of 3D "
        "noise. Raise Octave for one layer of a fractal.",
        "f = lacunarity^octave\n"
        "(x, y, z) = f × (scale × X, scale × Y, chosen slice)",
    ),
    "displace": (
        "Shifts X, Y and Z by the connected offsets. Distortion controls how far the "
        "coordinates move.",
        "p = (x, y, z)     d = (dx, dy, dz)\n"
        "p′ = p + distortion × d",
    ),
    "domain_warp": (
        "Bends a surface by sampling it at shifted positions. Connect signed noise to warp X "
        "and Y.",
        "x = X + strength X × warp X\n"
        "y = Y + strength Y × warp Y\n"
        "height = bilinear(source, x, y)",
    ),

    # Noise
    "noise": (
        "Blends noise layers, starting at octave i = 0. Add octaves for finer detail or "
        "enable Signed for warping.",
        "wᵢ = persistenceⁱ\n"
        "n = Σ(wᵢ × noiseᵢ) / Σwᵢ\n"
        "Signed on    height = amplitude × n\n"
        "Signed off    height = amplitude × (n + 1) / 2",
    ),
    "legacy_perlin": (
        "Generates smooth 2D noise for older terrain graphs. A wired seed changes the pattern.",
        "p = scale × (X, Y)\n"
        "height = amplitude × (Perlin(p) + 1) / 2",
    ),
    "legacy_brownian": (
        "Blends four fixed layers of Legacy Perlin for a rougher surface. A wired seed controls all four layers.",
        "P(k) = Legacy Perlin at k × scale\n"
        "sum = P(1) + P(2)/2 + P(4)/4 + P(8)/8\n"
        "height = sum / 1.875",
    ),
    "voronoi": (
        "Measures distance to the nearest scattered point. This creates cells with low centers "
        "and raised edges.",
        "p = (X × scale, Y × scale, seed)\n"
        "d = distance to nearest point from p\n"
        "height = amplitude × min(d, 1)",
    ),
    "white_noise": (
        "Gives each sample a random value with no smoothing. Change the seed for a different "
        "pattern.",
        "n = hash(X, Y, seed) mod 1000\n"
        "height = amplitude × n / 1000",
    ),
    "vector_noise": (
        "Generates three noise offsets. Connect them to Displace coordinates to bend a 3D noise "
        "pattern.",
        "N(t) = Perlin3D(x + t, y + t, z + t)\n"
        "(dx, dy, dz) = (N(0.5), N(3.83), N(8.27))",
    ),
    "perlin3": (
        "Samples one layer of signed 3D noise at the supplied coordinates. Higher octaves add "
        "finer features.",
        "f = lacunarity^octave\n"
        "noise = Perlin3D(f × x, f × y, f × z)",
    ),
    "gabor": (
        "Adds waves from scattered points. Here d leads from a point to the sample. Second raises "
        "the wave frequency but keeps the size of the waves. Send all six outputs to Phasor profile.",
        "F = frequency × (ratio if second else 1)\n"
        "θ = 2πF × dot(d, direction)\n"
        "w = exp(−2 × frequency² × |d|²)\n"
        "(real, imag) = Σ w × (cos θ, sin θ)",
    ),
    "crest": (
        "Uses the ravine phase to add fine noise near crests while keeping valley floors "
        "smooth.",
        "mask = smoothstep(0.25π, π, |phase|)\n"
        "p = frequency ratio × frequency × (x, y)\n"
        "detail = mask × Σ(simplex(2ⁱ × p) / 2ⁱ)",
    ),
    "phacelle": (
        "Blends waves from nearby cells. The unit slope is u and d points from a cell pivot "
        "to the scaled sample. Feed the outputs into Erosion octave.",
        "v = 2π × cell scale × (−u.y, u.x)\n"
        "θ = dot(d, v) + π/2\n"
        "w = max(0, exp(−2 × |d|²) − 0.01111)\n"
        "p = Σ[w × (cos θ, sin θ)] / Σw\n"
        "k = max(|p|, 1 − normalization, 10⁻¹⁰)\n"
        "(cosine, sine) = p / k\n"
        "side = −frequency × v",
    ),

    # Math
    "constant": (
        "Supplies the same value everywhere. Use it for a flat surface or a uniform input such "
        "as strength.",
        "height(X, Y) = value",
    ),
    "combine": (
        "Adds, multiplies or blends two inputs. In Mix mode, a mask overrides the factor. Zero "
        "picks the first input and one picks the second.",
        "Add = first + second\n"
        "Multiply = first × second\n"
        "t = clamp(mask if wired else factor, 0, 1)\n"
        "Mix = (1 − t) × first + t × second",
    ),
    "add": (
        "Sums two inputs. Connect a base height and a filter’s delta to add just the change.",
        "value = first + second",
    ),
    "product": (
        "Multiplies two values. Use a mask from zero to one to control how much detail passes "
        "through.",
        "value = first × second",
    ),
    "multiply": (
        "Multiplies two inputs using the original 32-bit generator. A mask of 0.5 halves the "
        "height.",
        "height = first × second",
    ),
    "difference": (
        "Subtracts the second value from the first. Use Signed preview to see which surface is "
        "higher.",
        "value = first − second",
    ),
    "subtract": (
        "Subtracts the second input from the first using the original 32-bit generator. Swap "
        "them to reverse the sign.",
        "height = first − second",
    ),
    "absolute": (
        "Turns negative values positive. Use after Difference to see the size of an error in "
        "either direction.",
        "output = |value|",
    ),
    "clamp": (
        "Limits values to the chosen minimum and maximum. Values inside the range stay "
        "unchanged.",
        "lo = minimum     hi = maximum\n"
        "output = min(max(value, lo), hi)",
    ),
    "power": (
        "Raises each value to an exponent. On a mask from zero to one, an exponent above one "
        "darkens midtones.",
        "output = value ^ exponent",
    ),
    "smoothstep": (
        "Creates a mask that fades smoothly from zero at Low to one at High. Use height to "
        "gradually reveal detail.",
        "u = (value − low) / (high − low)\n"
        "t = clamp(u, 0, 1)\n"
        "output = t² × (3 − 2t)",
    ),
    "gradient_x": (
        "Measures how quickly height changes along X. Increase Step to measure the slope over a "
        "wider distance.",
        "h = source     s = step\n"
        "slope X = [h(X+s, Y) − h(X−s, Y)] / (2s)",
    ),
    "gradient_y": (
        "Measures how quickly height changes along Y. Pair it with Slope X to get the full "
        "gradient.",
        "h = source     s = step\n"
        "slope Y = [h(X, Y+s) − h(X, Y−s)] / (2s)",
    ),
    "blur": (
        "Smooths out bumps before you measure slopes or add ravines. More passes remove larger bumps.",
        "one pass, along X and then Y:\n"
        "h′ = 0.336h + 0.242(h₋₁ + h₊₁) + 0.090(h₋₂ + h₊₂)\n"
        "radius ≈ 1.1 × √passes samples",
    ),
    "normalize": (
        "Splits a vector into a unit direction and its length. With X and Y slopes, length "
        "gives steepness.",
        "length = √(x² + y²)\n"
        "direction = (x, y) / length\n"
        "If length = 0, direction = (0, 0)",
    ),
    "direction": (
        "Rotates a vector 90 degrees and gives it unit length. Feed in a slope to get a "
        "direction along a contour.",
        "L = √(x² + y²)\n"
        "direction = (−y, x) / L\n"
        "If L ≤ 10⁻¹², direction = (1, 0)",
    ),

    # Terrain components
    "ridge_profile": (
        "Folds noise into sharp crests. Send signal to Ridge octave and use ridge for coloring.",
        "signal = (offset − |noise|)²\n"
        "ridge = 2 × clamp(signal, 0, 1) − 1",
    ),
    "ridge_octave": (
        "Adds one weighted ridge layer to the running height. Pass total and weight to the next "
        "octave.",
        "f = lacunarity^octave\n"
        "s = signal × weight\n"
        "total′ = total + s / f^hurst\n"
        "weight′ = clamp(gain × s, 0, 1)",
    ),
    "surface": (
        "Divides height by the source amplitude and measures both slopes. Match the scale to "
        "Scaled coordinates.",
        "h = source / source amplitude\n"
        "d = 2 × scale\n"
        "slope X = [h(X+1, Y) − h(X−1, Y)] / d\n"
        "slope Y = [h(X, Y+1) − h(X, Y−1)] / d",
    ),
    "profile": (
        "Turns Gabor waves into ravines. Rounding softens valley floors. Turning off radial "
        "attenuation fixes w at 1.",
        "phase = atan2(imag, real)\n"
        "r = √rounding     t = phase / π\n"
        "shape = √((1 + 2r)t² + r²) − r\n"
        "w = (2/π) × atan(24 × √(real² + imag²))\n"
        "height = 0.5 + w × (shape − 0.5)\n"
        "ridge = −cos(phase)",
    ),
    "enhance": (
        "Adjusts the base slope to include the first ravines so finer channels follow the new "
        "terrain.",
        "slope X′ = slope X + amount × grad X\n"
        "slope Y′ = slope Y + amount × grad Y",
    ),
    "detail": (
        "Combines the main ravines with optional crest noise and a second profile. Send delta "
        "to Height composition.",
        "a = crest amplitude\n"
        "b = second amplitude ratio\n"
        "profile = first × (1 + b × second)\n"
        "delta = amount × (profile + a × crest)",
    ),
    "altitude_fade": (
        "Maps valley height to −1 and peak height to +1. This guides where erosion lowers or "
        "raises the terrain.",
        "v = valley altitude     p = peak altitude\n"
        "t = (height − v) / (p − v)\n"
        "fade = clamp(2t − 1, −1, 1)",
    ),
    "erosion_start": (
        "Uses both slopes and altitude fade to set the starting strength, frequency and masks "
        "for erosion.",
        "strength₀ = strength × erosion scale\n"
        "frequency₀ = 1 / (erosion scale × cell scale)\n"
        "fade₀ = target₀ = clamp(fade, −1, 1)",
    ),
    "erosion_step": (
        "Applies one level of Phacelle noise. It adds to the height change and steers the next "
        "level of gullies.",
        "g = cosine × gully weight\n"
        "fade′ = (1 − mask) × fade + mask × g\n"
        "delta′ = delta + strength × fade′",
    ),
    "erosion_stack": (
        "Repeats Phacelle noise and Erosion octave. Steps start at i = 0. Each step uses the "
        "updated fade and the current strength.",
        "strengthᵢ = strength₀ × gainⁱ\n"
        "frequencyᵢ = frequency₀ × lacunarityⁱ\n"
        "delta′ = delta + Σ(strengthᵢ × fadeᵢ₊₁)",
    ),
    "erosion_end": (
        "Calculates the final height change and ridge map. Connect the original Altitude fade "
        "to initial fade.",
        "t = height offset fade\n"
        "a = (1 − t) × height offset − t × initial fade\n"
        "offset = a × magnitude\n"
        "delta′ = delta + offset\n"
        "ridge = target × (1 − ridge mask)",
    ),

    # Chunk processing
    "hydraulic_erosion": (
        "Simulates droplets on padded terrain. Iterations controls droplet density. "
        "Connect to math, Chunk Blender or Output. Refresh previews after editing.",
        "margin = erosion radius + padding",
    ),
    "bp": (
        "Runs an ONNX generator on deterministic noise for each chunk. "
        "Choose a model from StreamingAssets and match its output resolution.",
        "latent = noise(seed, chunk X, chunk Y)",
    ),
    "model_erosion": (
        "Runs a learned erosion model on the connected terrain with a surrounding margin. "
        "Set Output resolution to match the model.",
        "margin = (input width − output width) / 2",
    ),
    "blender": (
        "Blends adjacent edges and corners. Connect to Output to keep any ridge data, "
        "or to math to process just the height. Blend once per branch.",
        "1 ≤ blending radius ≤ resolution / 2",
    ),

    # Output
    "channel": (
        "Copies one socket to a single value without rescaling it. Connect the channel you want "
        "to isolate.",
        "value = selected source channel",
    ),
    "pack": (
        "Pairs height and ridge into two layers. Connect both outputs separately to Output to "
        "export both maps.",
        "layers = (height, ridge)",
    ),
    "compose": (
        "Adds delta to the base height and scales the result by amplitude. The ridge map passes "
        "through unchanged.",
        "height = amplitude × (base + delta)\n"
        "delta′ = amplitude × delta\n"
        "ridge′ = ridge",
    ),
    "output": (
        "Connect height for the 3D preview and PNG export. Connect ridge to export a second map "
        "for coloring.",
        "R = chunk resolution\n"
        "width in pixels = chunks X × (R − 1) + 1\n"
        "height in pixels = chunks Y × (R − 1) + 1",
    ),
}

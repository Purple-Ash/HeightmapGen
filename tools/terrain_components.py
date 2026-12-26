"""Socket and parameter order is the native TerrainComponentSettings ABI."""

STATE = "delta magnitude slope_x slope_y mask ridge_mask target fade strength frequency rounding"
WAVE = "cosine sine side_x side_y"
FIELD = "real imag real_dx real_dy imag_dx imag_dy"
UPDATE = dict(gully_weight=0.5, detail=1.5, crease_rounding=0.0, ridge_rounding=0.1,
              gully_onset=1.25, ridge_gully_onset=1.5, gain=0.5, lacunarity=2.0,
              octave_rounding=2.0)
NOISE = dict(seed=42)
SPACE = dict(scale=0.025)
COMPONENTS = {}


def block(code, key, title, group, inputs, outputs, **params):
    COMPONENTS[key] = dict(op=code, title=title, group=group, inputs=inputs.split(),
                           outputs=outputs.split(), params=params)


block(0, "channel", "Extract channel", "Output", "source", "value")
block(1, "pack", "Pack layers", "Output", "height ridge", "height ridge")
block(2, "absolute", "Absolute", "Math", "value", "value")
block(3, "clamp", "Clamp", "Math", "value", "value", minimum=0.0, maximum=1.0)
block(4, "power", "Power", "Math", "value", "value", exponent=2.0)
block(5, "add", "Add", "Math", "first second", "value")
block(6, "product", "Product", "Math", "first second", "value")
block(7, "difference", "Difference", "Math", "first second", "value")
block(8, "smoothstep", "Smoothstep", "Math", "value", "value", low=0.0, high=1.0)
block(9, "coordinates", "Scaled coordinates", "Coordinates", "", "x y z", scale=0.012, z=0.0,
      octave=0, lacunarity=2.0)
block(10, "vector_noise", "Vector noise", "Noise", "x y z", "dx dy dz", **NOISE)
block(11, "displace", "Displace coordinates", "Coordinates",
      "x y z dx dy dz", "x y z", distortion=1.0)
block(12, "perlin3", "Classic Perlin 3D", "Noise", "x y z", "noise",
      **NOISE, octave=0, lacunarity=2.0)
block(13, "ridge_profile", "Ridge profile", "Terrain components",
      "noise", "signal ridge", offset=1.0)
block(14, "ridge_octave", "Ridge octave", "Terrain components",
      "signal total weight", "total weight", octave=0, hurst=1.0, lacunarity=2.0, gain=2.0)
block(15, "surface", "Height and slope", "Terrain components",
      "source", "height slope_x slope_y", **SPACE, johansen_precision=False)
block(16, "direction", "Perpendicular", "Math", "x y", "x y")
block(17, "gabor", "Oriented Gabor", "Noise", "x y dir_x dir_y", FIELD,
      seed=936, frequency=6.0, second=False, ratio=3.0, kernel_density=0.4)
block(18, "profile", "Phasor profile", "Terrain components", FIELD,
      "height grad_x grad_y ridge phase", rounding=0.1, radial_attenuation=True)
block(19, "enhance", "Enhance slope", "Terrain components",
      "slope_x slope_y grad_x grad_y amount", "slope_x slope_y")
block(20, "crest", "Crest noise", "Noise", "x y phase", "detail mask",
      seed=936, frequency=6.0, crest_octaves=4, frequency_ratio=0.96)
block(21, "detail", "Ravine detail", "Terrain components",
      "first amount crest second", "delta", crest_amplitude=0.3, second_amplitude_ratio=0.3)
block(22, "compose", "Height composition", "Output",
      "base delta ridge", "height ridge delta", amplitude=1.0)
block(23, "altitude_fade", "Altitude fade", "Terrain components",
      "height", "fade", valley_altitude=0.2, peak_altitude=0.8)
block(24, "erosion_start", "Erosion setup", "Terrain components",
      "slope_x slope_y fade", STATE, erosion_scale=0.15, strength=0.22, cell_scale=0.7,
      crease_rounding=0.0, ridge_rounding=0.1, input_rounding=0.1, input_onset=1.25,
      ridge_input_onset=2.8, assumed_slope=0.7, assumed_slope_mix=1.0)
block(25, "phacelle", "Phacelle noise", "Noise", "x y slope_x slope_y frequency",
      WAVE, seed=1122, cell_scale=0.7, normalization=0.5)
block(26, "erosion_step", "Erosion octave", "Terrain components",
      STATE + " " + WAVE, STATE, **UPDATE)
block(27, "erosion_stack", "Erosion stack", "Terrain components",
      STATE + " x y", STATE, **UPDATE, seed=1122, cell_scale=0.7, normalization=0.5, octaves=5)
block(28, "erosion_end", "Erosion finish", "Terrain components",
      "delta magnitude target ridge_mask initial_fade", "delta ridge offset",
      height_offset=0.0, height_offset_fade=0.0)
block(29, "normalize", "Normalize vector", "Math", "x y", "x y length")

OPTIONAL = {"displace": {"dx", "dy", "dz"}, "ridge_octave": {"total", "weight"},
            "detail": {"crest", "second"}, "compose": {"base", "delta", "ridge"}}
ORIGINAL_OUTPUTS = {"input": [], "scalar_math": [], "musgrave": ["height", "ridge"],
                    "grenier": ["height", "ridge", "delta", "phase"],
                    "erosion_filter": ["height", "ridge", "delta"], "output": []}


def sockets(kind):
    if kind in COMPONENTS:
        return COMPONENTS[kind]["outputs"]
    return ORIGINAL_OUTPUTS.get(kind, ["height"])


def group(kind):
    if kind in ("input", "scalar_math"):
        return "Scalars"
    if kind in ("hydraulic_erosion", "model_erosion", "bp", "blender"):
        return "Chunk processing"
    if kind in COMPONENTS:
        return COMPONENTS[kind]["group"]
    if kind in ORIGINAL_OUTPUTS:
        return "Terrain"
    if kind in ("world_x", "world_y", "domain_warp"):
        return "Coordinates"
    if kind in ("gradient_x", "gradient_y", "blur", "combine", "constant", "subtract", "multiply"):
        return "Math"
    return "Noise"

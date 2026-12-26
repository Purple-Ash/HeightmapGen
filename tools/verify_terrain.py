"""Check that native terrain, the graph rules and the rebuilt generators have not changed."""
import argparse
from array import array
from concurrent.futures import ThreadPoolExecutor
from copy import deepcopy
from hashlib import sha256
import json
import os
from pathlib import Path
from statistics import median
from tempfile import TemporaryDirectory
from time import perf_counter

from PIL import Image

from reconstruct_terrain import MODELS, ROOT as RECONSTRUCTIONS, build
from terrain_graph import (CHUNK_TYPES, MODEL_DIR, ROOT, SPECS, NativeGraph, chunk_nodes, default_dll, export_png,
                           render_chunk_thumbnail, sample_height_grid, validate_graph)
from terrain_scalars import resolve_scalars

PRESETS = MODEL_DIR / "Presets"
GOLDEN = Path(__file__).with_name("golden_hashes.json")
TOLERANCE = 1e-6
SQUARE = [(0, 0), (1, 0), (0, 1), (1, 1)]


def load(path):
    return json.loads(path.read_text(encoding="utf-8"))


def read(dll, graph, resolution, coords, ridge=False, model_dir=MODEL_DIR):
    # Blender output depends slightly on request order, so always read serially.
    with NativeGraph(dll, graph, resolution, ridge, model_dir=model_dir) as native:
        return native.stride, native.layer_mask, [bytes(native.read_chunk(*pos)) for pos in coords]


def rejects(graph, message=""):
    try:
        validate_graph(graph)
    except ValueError as error:
        assert message in str(error), error
    else:
        raise AssertionError(f"Accepted an invalid graph, expected: {message or 'ValueError'}")


def graph_files():
    return {path.relative_to(folder).as_posix(): path
            for folder in (PRESETS, ROOT / "tools/examples") for path in sorted(folder.rglob("*.json"))}


def graph_hash(dll, path):
    """Hash a small window. Models need their own resolution and chunk stages have no ridge."""
    graph = load(path)
    kinds = {node["type"] for node in graph["nodes"]}
    resolution = graph["export"]["resolution"] if kinds & {"bp", "model_erosion"} else 33
    layers, coords = ((False,), [(-2, 1)]) if kinds & CHUNK_TYPES else ((False, True), [(0, 0), (-2, 1)])
    return sha256(b"".join(chunk for ridge in layers
                           for chunk in read(dll, graph, resolution, coords, ridge)[2])).hexdigest()


def study_hash(dll, name):
    """Equals chunks_sha256 for the 1 x 1 grid in Time Capture's times.csv."""
    graph = load(PRESETS / name)
    export = graph["export"]
    side = max(1, 512 // export["resolution"])
    coords = [(x, y) for y in range(side) for x in range(side)]
    return sha256(b"".join(read(dll, graph, export["resolution"], coords, export["ridge"])[2])).hexdigest()


def captured_hash(dll, name):
    """Compare with the DLL that preceded the modular blocks (a3237af). Only Johansen kept its terrain."""
    graph = load(RECONSTRUCTIONS / name / "original.json")
    return sha256(b"".join(read(dll, graph, 127, SQUARE, True)[2])).hexdigest()


def verify_hashes(dll, study):
    golden = load(GOLDEN)
    files = graph_files()
    assert files.keys() == golden["graphs"].keys(), "Add new graphs to golden_hashes.json"
    jobs = {("graphs", name): (graph_hash, path) for name, path in files.items()}
    jobs.update({("captured", name): (captured_hash, name) for name in golden["captured"]})
    if study:
        jobs.update({("study", name): (study_hash, name) for name in golden["study"]})
    with ThreadPoolExecutor(4) as pool:
        actual = dict(zip(jobs, pool.map(lambda job: job[0](dll, job[1]), jobs.values())))
    changed = [f"{name} ({group}): {value}" for (group, name), value in actual.items() if golden[group][name] != value]
    assert not changed, "Terrain changed:\n" + "\n".join(changed)
    print(f"PASS: {len(actual)} golden terrain hashes")


def verify_math(dll):
    graph = load(PRESETS / "06-erosion-difference.terrain.json")
    positions = [(-1, -1), (0, -1)]

    def values(node):
        stride, mask, data = read(dll, {**graph, "output": node}, 17, positions, True)
        assert stride == 1 and mask == 0
        return array("f", b"".join(data))

    assert chunk_nodes(graph["nodes"]) == {"hydro", "blend", "removed", "out"}
    base, hydro, blend = map(values, ("base", "hydro", "blend"))
    diff = next(n for n in graph["nodes"] if n["id"] == "removed")
    for key, source in (("hydro", hydro), ("blend", blend)):
        diff["inputs"]["second"] = key
        assert values("out") == array("f", (a - b for a, b in zip(base, source)))
    assert render_chunk_thumbnail(graph, "hydro", 17, -1, -1, dll=dll).getextrema() == (0, 255)
    graph["nodes"].extend([
        dict(id="mag", type="absolute", inputs=dict(value="removed")),
        dict(id="square", type="power", inputs=dict(value="mag")),
        dict(id="bounded", type="clamp", inputs=dict(value="square")),
        dict(id="fade", type="smoothstep", inputs=dict(value="bounded")),
        dict(id="mix", type="combine", inputs=dict(first="hydro", second="blend", mask="fade")),
        *(dict(id=key, type=key, inputs=dict(first="mag", second="mag"))
          for key in ("subtract", "difference", "add", "product", "multiply")),
    ])
    mag = values("mag")
    assert mag == array("f", map(abs, values("removed")))
    assert values("multiply") == values("product") == values("square")
    assert values("add") == array("f", (2 * x for x in mag))
    assert not any(values("difference")) and not any(values("subtract"))
    assert values("mix") == array("f", (a + (b - a) * m for a, b, m in zip(hydro, blend, values("fade"))))
    for kind in ("gradient_x", "domain_warp", "blender"):
        extra = dict(id="invalid", type=kind, inputs=dict(source="mix"))
        rejects({**graph, "nodes": graph["nodes"] + [extra]}, "Chunk Blender")
    print("PASS: arithmetic on chunk heights, masks, branched math, borders and preview")


def verify_multi_input_noise(dll):
    graph = load(PRESETS / "22-multiInputNoise.json")
    fields = {f["name"]: f for f in next(n for n in graph["nodes"] if n["type"] == "input")["fields"]}
    assert set(fields) == {"BaseSeed", "DetailSeed", "Blend"}
    assert fields["BaseSeed"]["default"] != fields["DetailSeed"]["default"]

    def sample(output="out"):
        return read(dll, {**graph, "output": output}, 33, [(0, 0)])[2][0]

    base, detail, mixed = sample("base"), sample("detail"), sample()
    assert base != detail and mixed not in (base, detail)
    for name, branch, before, other, unchanged in (("BaseSeed", "base", base, "detail", detail),
                                                   ("DetailSeed", "detail", detail, "base", base)):
        fields[name]["value"] = 73
        assert sample() != mixed and sample(other) == unchanged and sample(branch) != before
        del fields[name]["value"]
    for blend, expected in ((0.0, base), (1.0, detail)):
        fields["Blend"]["value"] = blend
        assert sample() == expected
    del fields["Blend"]["value"]
    assert sample() == mixed
    print("PASS: independent Brownian seeds, blend endpoints and reset")


def verify_scalars(dll):
    positions = [(-1, 0), (0, 0)]
    source = dict(id="input", type="input", fields=[
        dict(name="Seed", type="int", default=42),
        dict(name="Scale", type="float", default=0.05)])
    seed_field, scale_field = source["fields"]
    math = dict(id="mixed", type="scalar_math", params=dict(operation="add", b=3),
                scalars=dict(a=["input", "Seed"]))
    scale = dict(id="scale", type="scalar_math", dtype="float", params=dict(operation="divide", b=2),
                 scalars=dict(a=["input", "Scale"]))
    noise = dict(id="noise", type="noise", params=dict(seed=7),
                 scalars=dict(seed=["mixed", "result"], scale=["scale", "result"]))
    graph = dict(version=1, output="noise", nodes=[noise, scale, math, source])

    def check(seed, frequency=0.025):
        literal = dict(version=1, output="n", nodes=[dict(id="n", type="noise",
                       params=dict(seed=seed, scale=frequency))])
        assert read(dll, graph, 13, positions) == read(dll, literal, 13, positions)
        # The editor displays its own evaluation. Keep it equal to the native one.
        _, bound = resolve_scalars({n["id"]: n for n in graph["nodes"]}, SPECS)
        assert bound["noise"] == dict(seed=seed, scale=frequency)
        assert noise["params"]["seed"] == 7

    check(45)
    seed_field["value"], scale_field["value"] = -17, 0.125
    for op, result in dict(add=-14, subtract=-20, multiply=-51, divide=-5, remainder=-2,
                           shift_left=-136, shift_right=-3, xor=-20, **{"and": 3, "or": -17}).items():
        math["params"]["operation"] = op
        check(result, 0.0625)
    math["params"] = dict(operation="absolute")
    scale["params"] = dict(operation="absolute")
    for seed, frequency in ((-17, -0.125), (0, 0.125), (17, 0.125), (-(2**53 + 1), -0.125)):
        seed_field["value"], scale_field["value"] = seed, frequency
        check(abs(seed), abs(frequency))
    seed_field["value"] = -(2**63)
    rejects(graph, "64-bit")
    scale["params"] = dict(operation="divide", b=2)
    seed_field["value"], scale_field["value"] = 2**53 + 1, 0.125
    math["params"] = dict(operation="multiply", b=3)
    check((2**53 + 1) * 3, 0.0625)
    for op, amount in (("divide", 0), ("shift_right", 64), ("shift_left", -1)):
        math["params"] = dict(operation=op, b=amount)
        rejects(graph)
    math["params"] = dict(operation="add", b=1)
    for wire in (["input", "Scale"], ["input", "Missing"], ["noise", "height"], ["mixed", "result"]):
        math["scalars"]["a"] = wire
        rejects(graph)

    for name, path in graph_files().items():
        nodes = validate_graph(load(path))
        if name == "22-multiInputNoise.json":
            continue
        (field,), = [n["fields"] for n in nodes.values() if n["type"] == "input"]
        assert field["type"] == "int", name
        _, original = resolve_scalars(nodes, SPECS)
        field["value"] = field["default"] + 1
        _, changed = resolve_scalars(nodes, SPECS)
        for key, node in nodes.items():
            if "seed" in SPECS[node["type"]]["params"]:
                assert original[key]["seed"] == node["params"]["seed"], name
                assert changed[key]["seed"] == original[key]["seed"] + 1, name
    print("PASS: scalar types, math, defaults, overrides and single-seed presets")


def verify_export(dll):
    options = dict(dll=dll, resolution=33, chunks_x=3, chunks_y=2, start_x=-2, start_y=-1)
    layered = load(PRESETS / "12-johansen.terrain.json")
    first = sample_height_grid(layered, **options, workers=1)
    assert first == sample_height_grid(layered, **options, workers=4)
    with TemporaryDirectory() as tmp:
        result = export_png(layered, Path(tmp) / "terrain.png", **options, workers=2, ridge=True)
        assert (result["width"], result["height"]) == first[:2] == (97, 65)
        assert result["maximum"] == max(first[2]) and Path(result["ridge_image"]).is_file()
    invalid = load(PRESETS / "14-hydraulic-blended.terrain.json")
    invalid["nodes"][2]["type"] = "gradient_x"
    rejects(invalid, "Chunk Blender")

    def insert(graph, **node):
        graph["version"] = 2
        graph["nodes"].insert(-1, node)
        next(n for n in graph["nodes"] if n["id"] == graph["output"])["inputs"]["source"] = node["id"]

    insert(layered, id="blend", type="blender", inputs=dict(source="detail"))
    stride, mask, data = read(dll, layered, 33, [(0, 0), (1, 0)], True)
    assert (stride, mask) == (2, 1)
    left, right = [array("f", chunk) for chunk in data]
    assert max(abs(a - b) for a, b in zip(left[-66:], right[:66])) <= TOLERANCE
    base = load(PRESETS / "11-base.terrain.json")
    positions = [(-2, 1), (-1, 1), (0, 0)]
    expected = read(dll, base, 3, positions)
    insert(base, id="model", type="model_erosion", inputs=dict(source="base"), params=dict(model="identity.onnx"))
    assert read(dll, base, 3, positions, model_dir=ROOT / "HeightmapGenerator/tests/models") == expected
    print("PASS: threaded preview, PNG, invalid wiring, layered Blender and ONNX identity")


def layered_grid(dll, graph, resolution=127):
    """Stitch a 2 x 2 window as [height, ridge] and check both layers at every seam."""
    chunks = [array("f", chunk) for chunk in read(dll, graph, resolution, SQUARE, True)[2]]
    row, side = 2 * resolution, resolution - 1
    layers = [array("f", [0]) * (2*side + 1)**2 for _ in range(2)]
    for (cx, cy), chunk in zip(SQUARE, chunks):
        if cx:
            assert chunk[:row] == chunks[SQUARE.index((0, cy))][-row:]
        for channel, layer in enumerate(layers):
            if cy:
                assert chunk[channel::row] == chunks[SQUARE.index((cx, 0))][row - 2 + channel::row]
            for x in range(resolution):
                start = cy*side*(2*side + 1) + cx*side + x
                layer[start:start + resolution*(2*side + 1):2*side + 1] = chunk[x*row + channel:(x + 1)*row:2]
    return layers


def compare_variants(dll, name):
    """Largest error over extra settings, negative chunks, 64-bit seeds and parallel reads."""
    cases = {
        "Grenier": [(dict(crest_amplitude=0.8, rounding=0.027, blur_passes=5, kernel_density=1.7,
                          crest_frequency_ratio=1.4), 0.74),
                    (dict(second_level=False, radial_attenuation=False, blur_passes=0), None)],
        "Musgrave": [(dict(distortion=-0.12, octaves=9, lacunarity=2.15, hurst=0.65), None),
                     (dict(distortion=0, octaves=1), None)],
        "Johansen": [(dict(erosion_scale=0.25, strength=0.34, octaves=8), None),
                     (dict(strength=0, octaves=2), None)],
    }
    coords = [(-2, -1), (-1, -1), (-2, 0), (-1, 0)]
    worst = 0.0
    for i, (options, mask) in enumerate(cases[name]):
        options.update(seed=2**40 + 78 + i, amplitude=1.6)

        def variant(mode):
            return build(name, mode, options, source_amplitude=3.1, mask=mask)

        reference = array("f", b"".join(read(dll, variant("original"), 33, coords, True)[2]))
        for mode in ("modular", "stack") if name == "Johansen" else ("modular",):
            graph = variant(mode)
            chunks = read(dll, graph, 33, coords, True)[2]
            with NativeGraph(dll, graph, 33, True) as native, ThreadPoolExecutor(4) as pool:
                assert chunks[::-1] == [bytes(c) for c in pool.map(lambda pos: native.read_chunk(*pos), coords[::-1])]
            actual = array("f", b"".join(chunks))
            assert actual[::2] == array("f", b"".join(read(dll, graph, 33, coords)[2]))
            worst = max(worst, max(abs(a - b) for a, b in zip(actual, reference)))
    assert worst <= TOLERANCE, (name, worst)
    return worst


def chunk_time(dll, graph):
    with NativeGraph(dll, graph, 127, True) as native:
        native.read_chunk(0, 0)
        timings = []
        for pos in SQUARE * 2:
            start = perf_counter()
            native.read_chunk(*pos)
            timings.append((perf_counter() - start) * 1000)
    return round(median(timings), 3)


def verify_reconstruction(dll, name, report):
    graphs = {path.stem: load(path) for path in (RECONSTRUCTIONS / name).glob("*.json")}
    original, rebuilt, errors = (layered_grid(dll, graphs[mode]) for mode in ("original", "modular", "comparison"))
    if "stack" in graphs:
        assert layered_grid(dll, graphs["stack"]) == rebuilt
    # An intentional edit on just one side must produce nonzero errors.
    modified = deepcopy(graphs["comparison"])
    edited = next(n for n in modified["nodes"] if n["id"] == "original")
    edited.pop("scalars")
    edited["params"]["seed"] += 1
    probe = array("f", read(dll, modified, 33, [(0, 0)], True)[2][0])
    assert max(probe[::2]) > 0 and max(probe[1::2]) > 0
    result = dict(variant_max=compare_variants(dll, name))
    for key, a, b, error in zip(("height", "ridge"), original, rebuilt, errors):
        difference = array("f", (abs(x - y) for x, y in zip(a, b)))
        assert max(difference) <= TOLERANCE and difference == error
        result[key] = dict(max_abs=max(difference), mean_abs=sum(difference) / len(difference), bitwise=a == b)
        if report:
            low, high = (min(a), max(a)) if key == "height" else (-1.0, 1.0)
            pixels = bytes(max(0, min(255, round((v - low) * 255 / (high - low)))) for v in a)
            Image.frombytes("L", (253, 253), pixels).save(report / f"{name}-{key}-original.png")
    if report:
        result["median_ms"] = {mode: chunk_time(dll, graphs[mode])
                               for mode in ("original", "modular", "stack") if mode in graphs}
    print(f"PASS: rebuilt {name}, largest error {max(result['height']['max_abs'], result['ridge']['max_abs'])}")
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dll", type=Path, default=default_dll())
    parser.add_argument("--study", action="store_true",
                        help="Also reproduce the full-size terrain from the timing study (about two minutes)")
    parser.add_argument("--skip-hashes", action="store_true",
                        help="For other compilers or platforms, where the last digits may differ")
    parser.add_argument("--report", type=Path, help="Write reconstruction metrics and images to this folder")
    args = parser.parse_args()
    if not __debug__:
        parser.error("Run without -O so assertions are checked")
    os.environ["HG_ONNX_THREADS"] = "1"  # as in Time Capture
    verify_scalars(args.dll)
    verify_multi_input_noise(args.dll)
    verify_math(args.dll)
    verify_export(args.dll)
    if args.report:
        args.report.mkdir(parents=True, exist_ok=True)
    results = {name: verify_reconstruction(args.dll, name, args.report) for name in MODELS}
    if args.report:
        (args.report / "metrics.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    if not args.skip_hashes:
        verify_hashes(args.dll, args.study)

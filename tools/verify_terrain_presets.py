"""Verify the shared preset reader against the original Python graph builder."""
import argparse
from array import array
from copy import deepcopy
from hashlib import sha256
import json
from pathlib import Path
from tempfile import TemporaryDirectory

from terrain_scalars import resolve_scalars
from terrain_graph import (SPECS, DEFAULT_DLL, ROOT, NativeGraph, export_png, sample_height_grid,
                           chunk_nodes, render_chunk_thumbnail,
                           validate_graph)


def read(dll, graph, resolution, coords, ridge=False, reference=False):
    with NativeGraph(dll, graph, resolution, ridge, reference=reference,
                     model_dir=ROOT / "HeightmapGenerator/tests/models") as native:
        assert native.shared != reference, "Rebuild HeightmapGen first"
        return (native.stride, native.layer_mask, [bytes(native.read_chunk(*pos)) for pos in coords])


def verify_math(dll, samples):
    graph = json.loads((samples / "06-erosion-difference.terrain.json").read_text(encoding="utf-8"))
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
    ])
    for key in ("subtract", "difference", "add", "product", "multiply"):
        graph["nodes"].append(dict(id=key, type=key, inputs=dict(first="mag", second="mag")))
    mag = values("mag")
    assert mag == array("f", map(abs, values("removed")))
    assert values("multiply") == values("product") == values("square")
    assert values("add") == array("f", (2 * x for x in mag))
    assert not any(values("difference")) and not any(values("subtract"))
    mix = values("mix")
    assert mix == array("f", (a + (b - a) * m for a, b, m in zip(hydro, blend, values("fade"))))

    for kind in ("gradient_x", "domain_warp", "blender"):
        invalid = deepcopy(graph)
        invalid["nodes"].append(dict(id="invalid", type=kind, inputs=dict(source="mix")))
        try:
            validate_graph(invalid)
        except ValueError as ex:
            assert "Chunk Blender" in str(ex)
        else:
            raise AssertionError(f"Indirect chunk input accepted by {kind}")
    print("PASS: arithmetic on chunk heights, masks, branched math, borders and preview")


def verify_multi_input_noise(dll, graph):
    fields = {f["name"]: f for f in next(n for n in graph["nodes"] if n["type"] == "input")["fields"]}
    assert set(fields) == {"BaseSeed", "DetailSeed", "Blend"}
    assert fields["BaseSeed"]["default"] != fields["DetailSeed"]["default"]

    def sample(output="out"):
        return read(dll, {**graph, "output": output}, 33, [(0, 0)])[2][0]

    base, detail, mixed = sample("base"), sample("detail"), sample()
    assert base != detail and mixed not in (base, detail)
    for name, branch, other, unchanged in (("BaseSeed", "base", "detail", detail),
                                           ("DetailSeed", "detail", "base", base)):
        fields[name]["value"] = 73
        assert sample() != mixed and sample(other) == unchanged
        assert sample(branch) != (base if branch == "base" else detail)
        del fields[name]["value"]
    for blend, expected in ((0.0, base), (1.0, detail)):
        fields["Blend"]["value"] = blend
        assert sample() == expected
    del fields["Blend"]["value"]
    assert sample() == mixed
    print("PASS: independent Brownian seeds, blend endpoints and reset")


def verify_scalars(dll, samples):
    positions = [(-1, 0), (0, 0)]
    source = dict(id="input", type="input", fields=[
        dict(name="Seed", type="int", default=42),
        dict(name="Scale", type="float", default=0.05)])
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
        expected = read(dll, literal, 13, positions)
        assert read(dll, graph, 13, positions) == expected
        assert read(dll, graph, 13, positions, reference=True) == expected
        assert noise["params"]["seed"] == 7

    check(45)
    source["fields"][0]["value"] = -17
    source["fields"][1]["value"] = 0.125
    for op, result in dict(add=-14, subtract=-20, multiply=-51, divide=-5, remainder=-2,
                           shift_left=-136, shift_right=-3, xor=-20, **{"and": 3, "or": -17}).items():
        math["params"]["operation"] = op
        check(result, 0.0625)
    math["params"] = dict(operation="absolute")
    scale["params"] = dict(operation="absolute")
    for seed, freq in ((-17, -0.125), (0, 0.125), (17, 0.125), (-(2**53 + 1), -0.125)):
        source["fields"][0]["value"] = seed
        source["fields"][1]["value"] = freq
        check(abs(seed), abs(freq))
    source["fields"][0]["value"] = -(2**63)
    try:
        validate_graph(graph)
    except ValueError as ex:
        assert "64-bit" in str(ex)
    else:
        raise AssertionError("Accepted overflowing integer absolute value")
    scale["params"] = dict(operation="divide", b=2)
    source["fields"][1]["value"] = 0.125
    math["params"]["b"] = 3
    source["fields"][0]["value"] = 2**53 + 1
    math["params"]["operation"] = "multiply"
    check((2**53 + 1) * 3, 0.0625)
    for op, amount in (("divide", 0), ("shift_right", 64), ("shift_left", -1)):
        math["params"].update(operation=op, b=amount)
        try:
            validate_graph(graph)
        except ValueError:
            pass
        else:
            raise AssertionError(f"Accepted {op} by {amount}")
    math["params"].update(operation="add", b=1)
    for wire in (["input", "Scale"], ["input", "Missing"], ["noise", "height"], ["mixed", "result"]):
        math["scalars"]["a"] = wire
        try:
            validate_graph(graph)
        except ValueError:
            pass
        else:
            raise AssertionError(f"Accepted invalid scalar {wire}")
    for path in [*samples.glob("*.json"), *(ROOT / "tools/examples").rglob("*.json")]:
        saved = json.loads(path.read_bytes())
        nodes = validate_graph(saved)
        if path.name == "22-multiInputNoise.json":
            verify_multi_input_noise(dll, saved)
            continue
        fields, = [n["fields"] for n in nodes.values() if n["type"] == "input"]
        assert len(fields) == 1 and fields[0]["type"] == "int", path
        _, original = resolve_scalars(nodes, SPECS)
        fields[0]["value"] = fields[0]["default"] + 1
        _, changed = resolve_scalars(nodes, SPECS)
        for key, node in nodes.items():
            if "seed" in SPECS[node["type"]]["params"]:
                assert original[key]["seed"] == node["params"]["seed"], path
                assert changed[key]["seed"] == original[key]["seed"] + 1, path
    print("PASS: scalar types, math, defaults, overrides and single-seed presets")


def verify(dll):
    samples = ROOT / "HeightmapVisualizer/Assets/StreamingAssets/Presets"
    verify_scalars(dll, samples)
    verify_math(dll, samples)
    graphs = [path for path in (ROOT / "tools/examples").rglob("*.json")
              if json.loads(path.read_text(encoding="utf-8")).get("version") == 1]
    positions = [(-2, 1), (-1, 1), (0, 0)]
    for path in graphs:
        graph = json.loads(path.read_text(encoding="utf-8"))
        for ridge in (True, False):
            assert read(dll, graph, 23, positions, ridge) == read(dll, graph, 23, positions, ridge, True), path
    print(f"PASS: {len(graphs)} v1 graphs with and without ridge")
    for path in sorted(samples.glob("*.terrain.json")):
        graph = json.loads(path.read_text(encoding="utf-8"))
        e = graph["export"]
        coords = [(e["start_x"] + x, e["start_y"] + y)
                  for y in range(e["chunks_y"]) for x in range(e["chunks_x"])]
        _, _, data = read(dll, graph, e["resolution"], coords, e["ridge"])
        print(path.name, sha256(b"".join(data)).hexdigest())

    blended = json.loads((samples / "14-hydraulic-blended.terrain.json").read_text(encoding="utf-8"))
    options = dict(dll=dll, resolution=33, chunks_x=3, chunks_y=2, start_x=-2, start_y=-1)
    first = sample_height_grid(blended, **options, workers=1)
    assert first == sample_height_grid(blended, **options, workers=4)
    with TemporaryDirectory() as tmp:
        result = export_png(blended, Path(tmp) / "terrain.png", **options, workers=2)
        assert (result["width"], result["height"]) == first[:2] == (97, 65)
        assert result["maximum"] == max(first[2])
    invalid = deepcopy(blended)
    invalid["nodes"][2]["type"] = "gradient_x"
    try:
        validate_graph(invalid)
    except ValueError as ex:
        assert "Chunk Blender" in str(ex)
    else:
        raise AssertionError("A point-sampling operation accepted a chunk stage")
    layered = json.loads((samples / "12-johansen.terrain.json").read_text(encoding="utf-8"))
    layered["version"] = 2
    layered["nodes"].insert(-1, dict(id="blend", type="blender", inputs=dict(source="detail")))
    next(n for n in layered["nodes"] if n["id"] == layered["output"])["inputs"]["source"] = "blend"
    stride, mask, data = read(dll, layered, 33, [(0, 0), (1, 0)], True)
    assert (stride, mask) == (2, 1)
    left, right = [array("f", chunk) for chunk in data]
    assert max(abs(a - b) for a, b in zip(left[-66:], right[:66])) <= 1e-6
    base = json.loads((samples / "11-base.terrain.json").read_text(encoding="utf-8"))
    expected = read(dll, base, 3, positions)
    base["version"] = 2
    base["nodes"].insert(-1, dict(id="model", type="model_erosion",
                                   inputs=dict(source="base"), params=dict(model="identity.onnx")))
    next(n for n in base["nodes"] if n["id"] == base["output"])["inputs"]["source"] = "model"
    assert read(dll, base, 3, positions) == expected
    print("PASS: threaded preview, PNG, invalid wiring, layered Blender and ONNX identity")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dll", type=Path, default=DEFAULT_DLL)
    if not __debug__:
        parser.error("Assertions must be enabled")
    verify(parser.parse_args().dll)

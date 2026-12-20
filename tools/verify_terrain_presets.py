"""Verify the shared preset reader against the original Python graph builder."""
import argparse
from array import array
from copy import deepcopy
from hashlib import sha256
import json
from pathlib import Path
from tempfile import TemporaryDirectory

from terrain_graph import (DEFAULT_DLL, ROOT, NativeGraph, export_png, sample_height_grid,
                           chunk_nodes, render_chunk_thumbnail,
                           validate_graph)


def read(dll, graph, resolution, coords, ridge=False, reference=False):
    with NativeGraph(dll, graph, resolution, ridge, reference=reference,
                     model_dir=ROOT / "HeightmapGenerator/tests/models") as native:
        assert native.shared != reference, "Rebuild HeightmapGen first"
        return (native.stride, native.layer_mask, [bytes(native.read_chunk(*pos)) for pos in coords])


def verify_math(dll, samples):
    graph = json.loads((samples / "05-erosion-difference.terrain.json").read_text(encoding="utf-8"))
    positions = [(-1, -1), (0, -1)]
    def values(node):
        stride, mask, data = read(dll, {**graph, "output": node}, 17, positions, True)
        assert stride == 1 and mask == 0
        return array("f", b"".join(data))

    assert chunk_nodes(graph["nodes"]) == {"hydro", "blend", "removed", "out"}
    base, hydro, blend = map(values, ("base", "hydro", "blend"))
    diff = graph["nodes"][-2]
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


def verify(dll):
    samples = ROOT / "HeightmapVisualizer/Assets/StreamingAssets/Presets"
    verify_math(dll, samples)
    graphs = [path for path in (ROOT / "tools/examples").rglob("*.json")
              if json.loads(path.read_text(encoding="utf-8")).get("version") == 1]
    positions = [(-2, 1), (-1, 1), (0, 0)]
    for path in graphs:
        graph = json.loads(path.read_text(encoding="utf-8"))
        for ridge in (True, False):
            assert read(dll, graph, 23, positions, ridge) == read(dll, graph, 23, positions, ridge, True), path
    print(f"PASS: {len(graphs)} v1 graphs with and without ridge")
    for path in sorted(samples.glob("0?-*.terrain.json")):
        graph = json.loads(path.read_text(encoding="utf-8"))
        e = graph["export"]
        coords = [(e["start_x"] + x, e["start_y"] + y)
                  for y in range(e["chunks_y"]) for x in range(e["chunks_x"])]
        _, _, data = read(dll, graph, e["resolution"], coords, e["ridge"])
        print(path.name, sha256(b"".join(data)).hexdigest())

    blended = json.loads((samples / "04-hydraulic-blended.terrain.json").read_text(encoding="utf-8"))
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
    layered = json.loads((samples / "02-johansen.terrain.json").read_text(encoding="utf-8"))
    layered["version"] = 2
    layered["nodes"].insert(-1, dict(id="blend", type="blender", inputs=dict(source="detail")))
    layered["nodes"][-1]["inputs"]["source"] = "blend"
    stride, mask, data = read(dll, layered, 33, [(0, 0), (1, 0)], True)
    assert (stride, mask) == (2, 1)
    left, right = [array("f", chunk) for chunk in data]
    assert max(abs(a - b) for a, b in zip(left[-66:], right[:66])) <= 1e-6
    base = json.loads((samples / "01-base.terrain.json").read_text(encoding="utf-8"))
    expected = read(dll, base, 3, positions)
    base["version"] = 2
    base["nodes"].insert(-1, dict(id="model", type="model_erosion",
                                   inputs=dict(source="base"), params=dict(model="identity.onnx")))
    base["nodes"][-1]["inputs"]["source"] = "model"
    assert read(dll, base, 3, positions) == expected
    print("PASS: threaded preview, PNG, invalid wiring, layered Blender and ONNX identity")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dll", type=Path, default=DEFAULT_DLL)
    if not __debug__:
        parser.error("Assertions must be enabled")
    verify(parser.parse_args().dll)

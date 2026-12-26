"""Native terrain graph construction and stitched heightmap export.

Run ``py tools/terrain_graph.py --help`` for the headless interface. The graph
editor in terrain_graph_editor.py uses the same JSON format and backend.
"""

from __future__ import annotations

import argparse
from array import array
import ctypes as C
from collections import deque
from concurrent.futures import Future, ThreadPoolExecutor
import json
import math
import os
from pathlib import Path
from typing import Any

from PIL import Image
from terrain_scalars import KINDS, resolve_scalars, seed_graph
from terrain_components import COMPONENTS, OPTIONAL, sockets


ROOT = Path(__file__).resolve().parents[1]
DEFAULT_DLL = ROOT / "HeightmapVisualizer" / "Assets" / "Plugins" / "HeightmapGen.dll"
BUILD_DLL = ROOT / "HeightmapGenerator" / "build" / "Release" / "HeightmapGen.dll"


def default_dll() -> Path:
    """Prefer a fresh Release build over the Unity plugin."""
    return BUILD_DLL if BUILD_DLL.is_file() else DEFAULT_DLL


SPECS: dict[str, dict[str, Any]] = {
    "input": {"title": "Input", "inputs": [], "params": {}},
    "scalar_math": {"title": "Scalar Math", "inputs": [], "params": {"operation": "add", "a": 0, "b": 1}},
    "output": {"title": "Output", "inputs": ["source", "ridge"], "params": {}},
    "world_x": {"title": "World X", "inputs": [], "params": {
        "scale": 1.0, "amplitude": 1.0}},
    "world_y": {"title": "World Y", "inputs": [], "params": {
        "scale": 1.0, "amplitude": 1.0}},
    "noise": {"title": "Seeded noise", "inputs": [], "params": {
        "seed": 42, "scale": 0.025, "amplitude": 1.0, "octaves": 4,
        "lacunarity": 2.0, "persistence": 0.5, "signed": False}},
    "musgrave": {"title": "Musgrave ridges", "inputs": ["warp_x", "warp_y"], "params": {
        "seed": 42, "scale": 0.012, "amplitude": 1.0, "octaves": 6,
        "lacunarity": 2.0, "hurst": 1.0, "offset": 1.0, "gain": 2.0, "distortion": 1.0}},
    "legacy_perlin": {"title": "Legacy Perlin", "inputs": [], "params": {
        "seed": 42, "scale": 0.025, "amplitude": 1.0}},
    "legacy_brownian": {"title": "Legacy Brownian", "inputs": [], "params": {
        "seed": 42, "scale": 0.025, "amplitude": 1.0}},
    "voronoi": {"title": "Voronoi", "inputs": [], "params": {
        "seed": 42, "scale": 0.025, "amplitude": 1.0}},
    "white_noise": {"title": "White noise", "inputs": [], "params": {
        "seed": 42, "scale": 1.0, "amplitude": 1.0}},
    "domain_warp": {"title": "Domain warp", "inputs": ["source", "warp_x", "warp_y"], "params": {
        "strength_x": 16.0, "strength_y": 16.0}},
    "gradient_x": {"title": "Slope X", "inputs": ["source"], "params": {"step": 1}},
    "gradient_y": {"title": "Slope Y", "inputs": ["source"], "params": {"step": 1}},
    "blur": {"title": "Blur", "inputs": ["source"], "params": {"passes": 60}},
    "erosion_filter": {"title": "Johansen erosion", "inputs": ["source"], "params": {
        "seed": 1122, "scale": 0.025, "amplitude": 1.0,
        "erosion_scale": 0.15, "strength": 0.22, "octaves": 5}},
    "grenier": {"title": "Grenier ravines", "inputs": ["source", "slope_x", "slope_y", "amplitude_mask"], "params": {
        "seed": 936, "scale": 0.025, "amplitude": 1.0,
        "frequency": 6.0, "ravine_amplitude": 0.04,
        "second_frequency_ratio": 3.0, "second_amplitude_ratio": 0.3,
        "rounding": 0.1, "crest_amplitude": 0.3, "crest_octaves": 4,
        "second_level": True, "radial_attenuation": True, "blur_passes": 60,
        "kernel_density": 0.4, "crest_frequency_ratio": 0.96}},
    "combine": {"title": "Combine", "inputs": ["first", "second", "mask"], "params": {
        "operation": "mix", "factor": 0.5}},
    "constant": {"title": "Constant value", "inputs": [], "params": {"value": 0.5}},
    "subtract": {"title": "Subtract", "inputs": ["first", "second"], "params": {}},
    "multiply": {"title": "Multiply", "inputs": ["first", "second"], "params": {}},
}

# Chunk stages must not be evaluated through point-sampling nodes.
CHUNK_TYPES = {"hydraulic_erosion", "bp", "model_erosion", "blender"}
CHUNK_MATH = {"subtract", "multiply", "combine", "add", "product", "difference",
              "absolute", "clamp", "power", "smoothstep"}
MODEL_DIR = ROOT / "HeightmapVisualizer" / "Assets" / "StreamingAssets"
SPECS.update({
    "hydraulic_erosion": {"title": "Hydraulic erosion", "inputs": ["source"], "params": {
        "seed": 0, "amplitude": 1.0, "iterations": 10, "erosion_radius": 3,
        "max_droplet_lifetime": 30, "padding": 30, "inertia": 0.05,
        "sediment_capacity_factor": 4.0, "min_sediment_capacity": 0.01,
        "erode_speed": 0.3, "deposit_speed": 0.3, "evaporate_speed": 0.01,
        "gravity": 4.0, "initial_speed": 1.0, "initial_water_volume": 1.0}},
    "model_erosion": {"title": "AI erosion", "inputs": ["source"], "params": {
        "model": "erosion_model.onnx", "amplitude": 1.0}},
    "bp": {"title": "BP generator", "inputs": [], "params": {
        "model": "best_step6126.onnx", "seed": 42, "amplitude": 1.0}},
    "blender": {"title": "Chunk Blender", "inputs": ["source"], "params": {
        "blending_radius": 3, "edge_sampling_radius": 2}},
})

REQUIRED = {
    "hydraulic_erosion": ("source",), "model_erosion": ("source",), "blender": ("source",),
    "output": ("source",),
    "domain_warp": ("source",),
    "gradient_x": ("source",), "gradient_y": ("source",), "blur": ("source",),
    "erosion_filter": ("source",), "grenier": ("source",),
    "combine": ("first", "second"),
    "subtract": ("first", "second"), "multiply": ("first", "second"),
}


SPECS.update(COMPONENTS)
for kind, spec in COMPONENTS.items():
    REQUIRED[kind] = tuple(k for k in spec["inputs"] if k not in OPTIONAL.get(kind, set()))


def example_graph() -> dict[str, Any]:
    """An immediately exportable graph with a warped base and ravines."""
    def node(node_id: str, kind: str, x: int, y: int, *, params=None, inputs=None):
        return {"id": node_id, "type": kind, "x": x, "y": y,
                "params": {**SPECS[kind]["params"], **(params or {})},
                "inputs": inputs or {}}

    return seed_graph({"version": 1, "nodes": [
        node("base", "noise", 60, 90, params={"seed": 42, "scale": 0.012, "octaves": 5}),
        node("warp_x", "noise", 60, 360, params={"seed": 103, "scale": 0.004,
                                                "octaves": 2, "signed": True}),
        node("warp_y", "noise", 60, 630, params={"seed": 257, "scale": 0.004,
                                                "octaves": 2, "signed": True}),
        node("warp", "domain_warp", 370, 200,
             inputs={"source": "base", "warp_x": "warp_x", "warp_y": "warp_y"}),
        node("ravines", "grenier", 680, 200, inputs={"source": "warp"}),
        node("output", "output", 990, 200, inputs={"source": "ravines"}),
    ], "output": "output", "export": {"resolution": 127, "chunks_x": 2,
        "chunks_y": 2, "start_x": 0, "start_y": 0, "workers": 4, "ridge": True}})


def chunk_nodes(nodes: list[dict]) -> set[str]:
    """Propagate chunk-only sampling through math, irrespective of node order."""
    consumers: dict[str, list[dict]] = {}
    chunks = set()
    blended = set()
    pending = []
    for node in nodes:
        for source in node.get("inputs", {}).values():
            consumers.setdefault(source, []).append(node)
        if node["type"] in CHUNK_TYPES:
            pending.append((node["id"], node["type"] == "blender"))
    while pending:
        parent, has_blend = pending.pop()
        if parent in (blended if has_blend else chunks):
            continue
        chunks.add(parent)
        if has_blend:
            blended.add(parent)
        for node in consumers.get(parent, ()):
            kind, links = node["type"], node["inputs"]
            if kind == "blender" and not has_blend:
                continue  # This Blender already has its own queue entry.
            if kind in CHUNK_MATH or (kind == "output" and "ridge" not in links):
                pending.append((node["id"], has_blend))
            elif kind == "blender":
                raise ValueError("Only one Chunk Blender is allowed on each branch")
            else:
                raise ValueError(f"{parent} needs chunk math, Chunk Blender or height-only Output")
    return chunks


def validate_graph(graph: dict[str, Any]) -> dict[str, dict[str, Any]]:
    if graph.get("version") not in (1, 2):
        raise ValueError("Unsupported graph version")
    nodes = graph.get("nodes")
    if not isinstance(nodes, list):
        raise ValueError("Graph nodes must be a list")
    by_id: dict[str, dict[str, Any]] = {}
    for node in nodes:
        if not isinstance(node, dict) or node.get("type") not in SPECS:
            raise ValueError(f"Unknown node type: {node!r}")
        node_id = node.get("id")
        if not isinstance(node_id, str) or not node_id or node_id in by_id:
            raise ValueError(f"Invalid or duplicate node id: {node_id!r}")
        if not isinstance(node.get("params", {}), dict) or not isinstance(node.get("inputs", {}), dict):
            raise ValueError(f"Invalid parameters or connections for {node_id}")
        if node["type"] in CHUNK_TYPES and graph["version"] != 2:
            raise ValueError(f"{node_id} requires graph version 2")
        by_id[node_id] = node
    for node in nodes:
        pins = node.get("ports", {})
        links = node.get("inputs", {})
        if not isinstance(pins, dict) or pins.keys() - links.keys():
            raise ValueError(f"Invalid output sockets on {node['id']}")
        for port, source in links.items():
            if source not in by_id or port not in SPECS[node["type"]]["inputs"]:
                raise ValueError(f"Invalid connection to {node['id']}.{port}")
            parent = by_id[source]["type"]
            names = sockets(parent)
            if not names or (port in pins and pins[port] not in names):
                raise ValueError(f"Invalid socket on {source} feeding {node['id']}.{port}")
    chunk_nodes(graph["nodes"])
    output = graph.get("output")
    resolve_scalars(by_id, SPECS)
    if output not in by_id or by_id[output]["type"] in KINDS:
        raise ValueError("Select a valid output node")
    visited: set[str] = set()
    visiting: set[str] = set()

    def visit(node_id: str) -> None:
        if node_id in visiting:
            raise ValueError(f"Graph cycle at {node_id}")
        if node_id in visited:
            return
        visiting.add(node_id)
        node = by_id[node_id]
        inputs = node.get("inputs", {})
        allowed = set(SPECS[node["type"]]["inputs"])
        if node["type"] == "compose" and not ("base" in inputs or "delta" in inputs):
            raise ValueError("Composition needs input base or delta")
        for port in REQUIRED.get(node["type"], ()):
            if port not in inputs:
                raise ValueError(f"{node_id} needs input '{port}'")
        if node["type"] == "grenier" and (("slope_x" in inputs) != ("slope_y" in inputs)):
            raise ValueError("Grenier needs both slope X and slope Y, or neither")
        for port, source_id in inputs.items():
            if port not in allowed or source_id not in by_id:
                raise ValueError(f"Invalid connection {source_id!r} -> {node_id}.{port}")
            visit(source_id)
        visiting.remove(node_id)
        visited.add(node_id)

    visit(output)
    return by_id


class NativeGraph:
    def __init__(self, dll_path: Path, graph: dict[str, Any], resolution: int, ridge: bool,
                 *, model_dir: Path = MODEL_DIR):
        if resolution < 2 or resolution > 4096:
            raise ValueError("Chunk resolution must be between 2 and 4096")
        validate_graph(graph)
        self.resolution = resolution
        self.ctx = None
        self._dll_dir = None
        dll_path = Path(dll_path).resolve()
        if not dll_path.is_file():
            raise FileNotFoundError(f"DLL not found: {dll_path}")
        if os.name == "nt":
            self._dll_dir = os.add_dll_directory(str(dll_path.parent))
        try:
            self.dll = C.CDLL(str(dll_path))
            if not hasattr(self.dll, "createTerrainPreset"):
                raise ValueError("Rebuild HeightmapGen: this DLL cannot read terrain graphs")
            self._configure_functions()
            self.ctx = self.dll.createContext(0)
            if not self.ctx:
                raise RuntimeError("Could not create native context")
            error = C.create_string_buffer(1024)
            self.output = self.dll.createTerrainPreset(
                self.ctx, json.dumps(graph, allow_nan=False).encode(), str(model_dir.resolve()).encode(),
                resolution, ridge, False, error, len(error))
            if not self.output:
                raise ValueError(error.value.decode(errors="replace"))
            self.stride = self.dll.getOutputStride(self.output)
            self.layer_mask = self.dll.getOutputLayerMask(self.output)
        except Exception:
            self.close()
            raise

    def _configure_functions(self) -> None:
        text, i32, handle = C.c_char_p, C.c_int32, C.c_void_p
        for name, result, *arguments in (
            ("createContext", handle, i32),
            ("destroyContext", None, handle),
            ("createTerrainPreset", handle, handle, text, text, i32, C.c_bool, C.c_bool, text, i32),
            ("readTerrainPresetChunk", C.c_bool, handle, i32, i32, C.POINTER(C.c_float), i32, text, i32),
            ("getOutputStride", i32, handle),
            ("getOutputLayerMask", C.c_uint32, handle),
        ):
            function = getattr(self.dll, name)
            function.restype, function.argtypes = result, arguments

    def close(self) -> None:
        if self.ctx:
            self.dll.destroyContext(self.ctx)
            self.ctx = None
        if self._dll_dir is not None:
            self._dll_dir.close()
            self._dll_dir = None

    def __enter__(self) -> "NativeGraph":
        return self

    def __exit__(self, *_: object) -> None:
        self.close()

    def read_chunk(self, x: int, y: int):
        if not (-2**31 <= x < 2**31 and -2**31 <= y < 2**31):
            raise ValueError("Chunk coordinates exceed int32 range")
        count = self.resolution * self.resolution * self.stride
        values = (C.c_float * count)()
        error = C.create_string_buffer(1024)
        if not self.dll.readTerrainPresetChunk(self.output, x, y, values, count, error, len(error)):
            raise ValueError(f"Chunk ({x}, {y}): {error.value.decode(errors='replace')}")
        return values


def render_chunk_thumbnail(graph: dict, node_id: str, resolution: int, start_x: int,
                           start_y: int, signed: bool = False, dll: Path | None = None) -> Image.Image:
    """Keep the original sampling grid, including fixed ONNX input dimensions."""
    with NativeGraph(dll or default_dll(), {**graph, "output": node_id}, resolution, ridge=False) as native:
        chunk = native.read_chunk(start_x, start_y)
        side = min(160, resolution)
        indices = [round(i * (resolution - 1) / (side - 1)) for i in range(side)]
        values = [chunk[(x * resolution + y) * native.stride] for y in indices for x in indices]
    lo, hi = min(values), max(values)
    if signed:
        extent = max(abs(lo), abs(hi)) or 1.0
        lo, hi = -extent, extent
    scale = 255.0 / (hi - lo) if hi > lo else 0
    return Image.frombytes("L", (side, side), bytes(round((v - lo) * scale) for v in values))


def render_node_preview(graph: dict[str, Any], node_id: str, *,
                        channel: str | None = None, signed: bool = False,
                        dll: Path | None = None, resolution: int = 49,
                        start_x: int = 0, start_y: int = 0) -> Image.Image:
    """Render two by two chunks from any node; display up to three channels.

    Channels are scaled independently for display only. PNG export retains its
    original values and format.
    """
    preview_graph = {**graph, "output": node_id}
    kind = next(n["type"] for n in graph["nodes"] if n["id"] == node_id)
    pins = sockets(kind)
    # Preview the first two scalar sockets together using the native two-layer
    # buffer. A third socket can be read separately without changing export.
    if node_id in chunk_nodes(graph["nodes"]):
        channel = None
    if channel or (kind in COMPONENTS and len(pins) >= 2):
        preview_id = "_preview"
        used = {n["id"] for n in graph["nodes"]}
        while preview_id in used:
            preview_id += "_"
        preview_graph["output"] = preview_id
        preview = (dict(id=preview_id, type="channel", inputs={"source": node_id},
                        ports={"source": channel}) if channel else
                   dict(id=preview_id, type="pack", inputs={"height": node_id, "ridge": node_id},
                        ports={"height": pins[0], "ridge": pins[1]}))
        preview_graph["nodes"] = graph["nodes"] + [preview]
    dll_path = dll or default_dll()
    width = 2 * resolution - 1
    channels: list[list[float]] = []
    with NativeGraph(dll_path, preview_graph, resolution, ridge=True) as native:
        shown = min(native.stride, 3)
        channels = [[0.0] * (width * width) for _ in range(shown)]
        for cy in range(2):
            for cx in range(2):
                chunk = native.read_chunk(start_x + cx, start_y + cy)
                for py in range(resolution):
                    for px in range(resolution):
                        dst_x = cx * (resolution - 1) + px
                        dst_y = cy * (resolution - 1) + py
                        source = (px * resolution + py) * native.stride
                        destination = dst_y * width + dst_x
                        for index in range(shown):
                            channels[index][destination] = float(chunk[source + index])

    byte_channels = []
    for values in channels:
        finite = [value for value in values if math.isfinite(value)]
        lo, hi = (min(finite), max(finite)) if finite else (0.0, 0.0)
        if signed:
            extent = max(abs(lo), abs(hi)) or 1.0
            lo, hi = -extent, extent
        scale = 255.0 / (hi - lo) if hi > lo else 0.0
        byte_channels.append([max(0, min(255, round((value - lo) * scale)))
                              if math.isfinite(value) else 0 for value in values])
    if not channel and len(pins) >= 3 and len(byte_channels) == 2:
        blue = render_node_preview(graph, node_id, channel=pins[2], signed=signed,
                                   dll=dll_path, resolution=resolution, start_x=start_x, start_y=start_y)
        byte_channels.append(blue.tobytes())
    if len(byte_channels) == 1:
        image = Image.new("L", (width, width))
        image.putdata(byte_channels[0])
    else:
        image = Image.new("RGB", (width, width))
        empty = [0] * (width * width)
        image.putdata(list(zip(byte_channels[0], byte_channels[1],
                               byte_channels[2] if len(byte_channels) > 2 else empty)))
    return image


def stitch_layers(graph: dict[str, Any], *, dll: Path | None, resolution: int,
                  chunks_x: int, chunks_y: int, start_x: int, start_y: int, workers: int,
                  ridge: bool, max_samples: int) -> tuple[int, int, list[array]]:
    """Return width, height, and the height and optional ridge samples without repeated borders."""
    if chunks_x < 1 or chunks_y < 1:
        raise ValueError("Chunk counts must be positive")
    if workers < 1 or workers > 32:
        raise ValueError("Workers must be between 1 and 32")
    side = resolution - 1
    width, height = chunks_x * side + 1, chunks_y * side + 1
    if width * height > max_samples:
        raise ValueError(f"Output exceeds {max_samples:,} samples; reduce chunk settings")
    with NativeGraph(dll or default_dll(), graph, resolution, ridge) as native:
        layers = [array("f", [0.0]) * (width * height)
                  for _ in range(2 if ridge and native.layer_mask & 1 else 1)]

        def place(cx: int, cy: int, chunk: Future) -> None:
            values = chunk.result()
            for lx in range(resolution):
                for ly in range(resolution):
                    index = (cy * side + ly) * width + cx * side + lx
                    sample = (lx * resolution + ly) * native.stride
                    for channel, layer in enumerate(layers):
                        value = values[sample + channel]
                        if not math.isfinite(value):
                            raise ValueError(f"Non-finite value in chunk ({cx}, {cy}) at ({lx}, {ly})")
                        layer[index] = value

        # Place chunks in order, so the same one always owns a shared border.
        with ThreadPoolExecutor(workers) as pool:
            pending = deque()
            for cy in range(chunks_y):
                for cx in range(chunks_x):
                    pending.append((cx, cy, pool.submit(native.read_chunk, start_x + cx, start_y + cy)))
                    if len(pending) == 2 * workers:
                        place(*pending.popleft())
            while pending:
                place(*pending.popleft())
    return width, height, layers


def sample_height_grid(graph: dict[str, Any], *, dll: Path | None = None,
                       resolution: int = 129, chunks_x: int = 2, chunks_y: int = 2,
                       start_x: int = 0, start_y: int = 0, workers: int = 4,
                       max_vertices: int = 1_000_000) -> tuple[int, int, array]:
    """Sample the graph at the exact chunk-grid vertices for the 3D viewer."""
    width, height, (heights,) = stitch_layers(
        graph, dll=dll, resolution=resolution, chunks_x=chunks_x, chunks_y=chunks_y,
        start_x=start_x, start_y=start_y, workers=workers, ridge=False, max_samples=max_vertices)
    return width, height, heights


def save_png16(path: Path, width: int, height: int, values: array, low: float, scale: float) -> None:
    pixels = array("H", (max(0, min(65535, round((value - low) * scale))) for value in values))
    Image.frombytes("I;16", (width, height), pixels.tobytes()).save(path)


def export_png(graph: dict[str, Any], path: Path, *, dll: Path | None = None,
               resolution: int = 129, chunks_x: int = 2, chunks_y: int = 2,
               start_x: int = 0, start_y: int = 0, workers: int = 4,
               ridge: bool = False) -> dict[str, Any]:
    """Write a stitched 16-bit PNG, an optional ridge PNG and their JSON metadata."""
    path = Path(path)
    width, height, (heights, *ridges) = stitch_layers(
        graph, dll=dll, resolution=resolution, chunks_x=chunks_x, chunks_y=chunks_y,
        start_x=start_x, start_y=start_y, workers=workers, ridge=ridge, max_samples=100_000_000)
    minimum, maximum = min(heights), max(heights)
    path.parent.mkdir(parents=True, exist_ok=True)
    save_png16(path, width, height, heights, minimum,
               65535.0 / (maximum - minimum) if maximum > minimum else 0.0)
    result = {"image": str(path.resolve()), "width": width, "height": height,
              "minimum": minimum, "maximum": maximum, "chunks_x": chunks_x,
              "chunks_y": chunks_y, "start_x": start_x, "start_y": start_y,
              "chunk_resolution": resolution, "workers": workers,
              "ridge_layer": bool(ridges)}
    if ridges:
        ridge_path = path.with_name(path.stem + "_ridge.png")
        save_png16(ridge_path, width, height, ridges[0], -1.0, 32767.5)
        result["ridge_image"] = str(ridge_path.resolve())
    path.with_suffix(".json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    return result


def main() -> None:
    parser = argparse.ArgumentParser(description="Export a native terrain graph as a stitched 16-bit PNG")
    parser.add_argument("graph", type=Path, help="Graph JSON saved by terrain_graph_editor.py")
    parser.add_argument("output", type=Path, help="Output PNG path")
    parser.add_argument("--dll", type=Path, default=None)
    parser.add_argument("--resolution", type=int, default=None)
    parser.add_argument("--chunks-x", type=int, default=None)
    parser.add_argument("--chunks-y", type=int, default=None)
    parser.add_argument("--start-x", type=int, default=None)
    parser.add_argument("--start-y", type=int, default=None)
    parser.add_argument("--workers", type=int, default=None)
    parser.add_argument("--ridge", action="store_true", help="Write an optional companion ridge PNG")
    args = parser.parse_args()
    if args.graph.resolve() == args.output.with_suffix(".json").resolve():
        parser.error("Choose a PNG name whose metadata will not overwrite the graph")
    graph = json.loads(args.graph.read_text(encoding="utf-8"))
    settings = graph.get("export", {})
    def option(name: str, explicit: Any, default: Any) -> Any:
        return explicit if explicit is not None else settings.get(name, default)
    result = export_png(graph, args.output, dll=args.dll,
                        resolution=option("resolution", args.resolution, 129),
                        chunks_x=option("chunks_x", args.chunks_x, 2),
                        chunks_y=option("chunks_y", args.chunks_y, 2),
                        start_x=option("start_x", args.start_x, 0),
                        start_y=option("start_y", args.start_y, 0),
                        workers=option("workers", args.workers, 4),
                        ridge=args.ridge or settings.get("ridge", False))
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()

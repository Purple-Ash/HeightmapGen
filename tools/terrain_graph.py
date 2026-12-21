"""Native terrain graph construction and stitched heightmap export.

Run ``py tools/terrain_graph.py --help`` for the headless interface. The graph
editor in terrain_graph_editor.py uses the same JSON format and backend.
"""

from __future__ import annotations

import argparse
from array import array
import ctypes as C
from concurrent.futures import ThreadPoolExecutor, as_completed
import json
import math
import os
import struct
from pathlib import Path
from typing import Any

from PIL import Image
from terrain_scalars import KINDS, resolve_scalars, seed_graph
from terrain_components import COMPONENTS, OPTIONAL, sockets


ROOT = Path(__file__).resolve().parents[1]
DEFAULT_DLL = ROOT / "HeightmapVisualizer" / "Assets" / "Plugins" / "HeightmapGen.dll"
BUILD_DLL = ROOT / "HeightmapGenerator" / "build" / "Release" / "HeightmapGen.dll"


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
    "erosion_filter": {"title": "Johansen erosion", "inputs": ["source"], "params": {
        "seed": 1122, "scale": 0.025, "amplitude": 1.0,
        "erosion_scale": 0.15, "strength": 0.22, "octaves": 5}},
    "grenier": {"title": "Grenier ravines", "inputs": ["source", "slope_x", "slope_y", "amplitude_mask"], "params": {
        "seed": 936, "scale": 0.025, "amplitude": 1.0,
        "frequency": 6.0, "ravine_amplitude": 0.12,
        "second_frequency_ratio": 3.0, "second_amplitude_ratio": 0.3,
        "rounding": 0.1, "crest_amplitude": 0.0, "crest_octaves": 4,
        "second_level": True, "radial_attenuation": True}},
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
    "gradient_x": ("source",), "gradient_y": ("source",),
    "erosion_filter": ("source",), "grenier": ("source",),
    "combine": ("first", "second"),
    "subtract": ("first", "second"), "multiply": ("first", "second"),
}


SPECS.update(COMPONENTS)
for kind, spec in COMPONENTS.items():
    REQUIRED[kind] = tuple(k for k in spec["inputs"] if k not in OPTIONAL.get(kind, set()))


class ComponentSettings(C.Structure):
    _fields_ = [("operation", C.c_int32), ("inputs", C.c_void_p * 16),
                ("ports", C.c_int32 * 16), ("parameters", C.c_float * 24)]


class CommonSettings(C.Structure):
    _fields_ = [("seed", C.c_uint64), ("scale", C.c_float),
                ("amplitude", C.c_float), ("resolution", C.c_int32),
                ("cacheable", C.c_bool), ("requestedLayers", C.c_uint32)]


class CoordinateAxisSettings(C.Structure):
    _fields_ = [("axis", C.c_int32)]


class ScalarNoiseSettings(C.Structure):
    _fields_ = [("octaves", C.c_int32), ("lacunarity", C.c_float),
                ("persistence", C.c_float), ("signedOutput", C.c_bool)]


class MusgraveSettings(C.Structure):
    _fields_ = [("octaves", C.c_int32), ("lacunarity", C.c_float),
                ("hurst", C.c_float), ("offset", C.c_float), ("gain", C.c_float),
                ("distortion", C.c_float), ("warpX", C.c_void_p), ("warpY", C.c_void_p)]


class DomainWarpSettings(C.Structure):
    _fields_ = [("source", C.c_void_p), ("warpX", C.c_void_p),
                ("warpY", C.c_void_p), ("strengthX", C.c_float),
                ("strengthY", C.c_float)]


class GradientSettings(C.Structure):
    _fields_ = [("source", C.c_void_p), ("axis", C.c_int32),
                ("step", C.c_int32)]


class CombineSettings(C.Structure):
    _fields_ = [("first", C.c_void_p), ("second", C.c_void_p),
                ("mask", C.c_void_p), ("operation", C.c_int32),
                ("factor", C.c_float)]


class ConstantSettings(C.Structure):
    _fields_ = [("value", C.c_float)]


class SubtractSettings(C.Structure):
    _fields_ = [("first", C.c_void_p), ("second", C.c_void_p)]


class MultiplySettings(C.Structure):
    _fields_ = [("first", C.c_void_p), ("second", C.c_void_p)]


class GrenierSettings(C.Structure):
    _fields_ = [("source", C.c_void_p), ("slopeX", C.c_void_p),
                ("slopeY", C.c_void_p), ("amplitudeMask", C.c_void_p),
                ("frequency", C.c_float), ("amplitude", C.c_float),
                ("secondFrequencyRatio", C.c_float),
                ("secondAmplitudeRatio", C.c_float), ("rounding", C.c_float),
                ("crestAmplitude", C.c_float), ("crestOctaves", C.c_int32),
                ("secondLevel", C.c_bool), ("radialAttenuation", C.c_bool)]


class ErosionFilterSettings(C.Structure):
    _fields_ = [("baseGeneratorImpl", C.c_void_p)] + [
        (name, C.c_float) for name in (
            "erosionScale", "strength", "gullyWeight", "detail",
            "ridgeRounding", "creaseRounding", "inputRounding",
            "octaveRounding", "inputOnset", "gullyOnset",
            "ridgeInputOnset", "ridgeGullyOnset", "assumedSlope",
            "assumedSlopeMix", "cellScale", "normalization")
    ] + [("octaves", C.c_int32)] + [
        (name, C.c_float) for name in (
            "gain", "lacunarity", "valleyAltitude", "peakAltitude",
            "heightOffset", "heightOffsetFade")
    ] + [("outputMode", C.c_int32)]


EROSION_DEFAULTS = dict(
    erosionScale=0.15, strength=0.22, gullyWeight=0.5, detail=1.5,
    ridgeRounding=0.1, creaseRounding=0.0, inputRounding=0.1,
    octaveRounding=2.0, inputOnset=1.25, gullyOnset=1.25,
    ridgeInputOnset=2.8, ridgeGullyOnset=1.5, assumedSlope=0.7,
    assumedSlopeMix=1.0, cellScale=0.7, normalization=0.5, octaves=5,
    gain=0.5, lacunarity=2.0, valleyAltitude=0.2, peakAltitude=0.8,
    heightOffset=0.0, heightOffsetFade=0.0, outputMode=0,
)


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
                 *, model_dir: Path = MODEL_DIR, reference: bool = False):
        if resolution < 2 or resolution > 4096:
            raise ValueError("Chunk resolution must be between 2 and 4096")
        self.nodes = validate_graph(graph)
        self.graph = graph
        self.resolution = resolution
        self.ridge = ridge
        self.handles: dict[str, int] = {}
        self._selected: dict[tuple[str, str], int] = {}
        # A ridge may drive height even when the final export is height-only.
        # Ignore disconnected branches and disabled export layers.
        self._ridge_sources = set()
        pending, seen = [graph["output"]], set()
        while pending:
            key = pending.pop()
            if key in seen:
                continue
            seen.add(key)
            node = self.nodes[key]
            for port, source in node.get("inputs", {}).items():
                if node["type"] == "output" and port == "ridge" and not ridge:
                    continue
                if node.get("ports", {}).get(port) == "ridge":
                    self._ridge_sources.add(source)
                pending.append(source)
        self._dll_dir = None
        dll_path = Path(dll_path).resolve()
        if not dll_path.is_file():
            raise FileNotFoundError(f"DLL not found: {dll_path}")
        if os.name == "nt":
            self._dll_dir = os.add_dll_directory(str(dll_path.parent))
        self.dll = C.CDLL(str(dll_path))
        self._configure_functions()
        self.ctx = self.dll.createContext(0)
        if not self.ctx:
            raise RuntimeError("Could not create native context")
        try:
            self.shared = not reference and hasattr(self.dll, "createTerrainPreset")
            if self.shared:
                error = C.create_string_buffer(1024)
                self.output = self.dll.createTerrainPreset(
                    self.ctx, json.dumps(graph, allow_nan=False).encode(), str(model_dir.resolve()).encode(),
                    resolution, ridge, False, error, len(error))
                if not self.output:
                    raise ValueError(error.value.decode(errors="replace"))
            else:
                if graph["version"] == 2:
                    raise ValueError("Chunk processing requires a rebuilt HeightmapGen DLL")
                _, bindings = resolve_scalars(self.nodes, SPECS)
                self.nodes = {key: {**n, "params": {**n.get("params", {}), **bindings[key]}}
                              for key, n in self.nodes.items()}
                self.output = self._build(graph["output"])
            self.stride = self.dll.getOutputStride(self.output)
            self.layer_mask = self.dll.getOutputLayerMask(self.output)
        except Exception:
            self.close()
            raise

    def _configure_functions(self) -> None:
        d = self.dll
        if hasattr(d, "createTerrainPreset"):
            d.createTerrainPreset.argtypes = [C.c_void_p, C.c_char_p, C.c_char_p, C.c_int32,
                                              C.c_bool, C.c_bool, C.c_char_p, C.c_int32]
            d.createTerrainPreset.restype = C.c_void_p
            d.readTerrainPresetChunk.argtypes = [C.c_void_p, C.c_int32, C.c_int32, C.POINTER(C.c_float),
                                                 C.c_int32, C.c_char_p, C.c_int32]
            d.readTerrainPresetChunk.restype = C.c_bool
        d.createContext.argtypes = [C.c_int32]
        d.createContext.restype = C.c_void_p
        d.destroyContext.argtypes = [C.c_void_p]
        d.getOutputStride.argtypes = [C.c_void_p]
        d.getOutputStride.restype = C.c_int32
        d.getOutputLayerMask.argtypes = [C.c_void_p]
        d.getOutputLayerMask.restype = C.c_uint32
        d.getChunk.argtypes = [C.c_void_p, C.c_int32, C.c_int32, C.POINTER(C.c_float)]
        for name in ("createPerlinGenerator", "createBrownianPerlinGenerator",
                     "createVoronoiGenerator", "createWhiteNoiseGenerator"):
            fn = getattr(d, name)
            fn.argtypes = [C.c_void_p, CommonSettings]
            fn.restype = C.c_void_p
        for name, structure in (
            ("createCoordinateAxisGenerator", CoordinateAxisSettings),
            ("createScalarNoiseGenerator", ScalarNoiseSettings),
            ("createDomainWarpGenerator", DomainWarpSettings),
            ("createGradientGenerator", GradientSettings),
            ("createCombineGenerator", CombineSettings),
            ("createGrenierGenerator", GrenierSettings),
            ("createErosionFilterGenerator", ErosionFilterSettings),
        ):
            fn = getattr(d, name)
            fn.argtypes = [C.c_void_p, CommonSettings, structure]
            fn.restype = C.c_void_p
        for name, structure in (
            ("createTerrainComponent", ComponentSettings),
            ("createMusgraveGenerator", MusgraveSettings),
            ("createConstantGenerator", ConstantSettings),
            ("createSubtractGenerator", SubtractSettings),
            ("createMultiplyGenerator", MultiplySettings),
        ):
            fn = getattr(d, name, None)  # missing from DLLs built before these blocks
            if fn is not None:
                fn.argtypes = [C.c_void_p, CommonSettings, structure]
                fn.restype = C.c_void_p

    def _component(self, kind, common, edges, params):
        factory = getattr(self.dll, "createTerrainComponent", None)
        if factory is None:
            raise ValueError("Terrain components require a rebuilt HeightmapGen DLL")
        spec = COMPONENTS[kind]
        args = ComponentSettings(spec["op"])
        for i, (handle, index) in enumerate(edges):
            args.inputs[i], args.ports[i] = handle, index
        keys = [k for k in spec["params"] if k not in ("seed", "scale", "amplitude")]
        for i, key in enumerate(keys):
            args.parameters[i] = float(params[key])
        handle = factory(self.ctx, common, args)
        if not handle:
            raise ValueError(f"Invalid settings or sockets for {spec['title']}")
        return handle

    def _build(self, node_id: str) -> int:
        if node_id in self.handles:
            return self.handles[node_id]
        node = self.nodes[node_id]
        kind = node["type"]
        p = {**SPECS[kind]["params"], **node.get("params", {})}
        for key, value in p.items():
            if isinstance(value, (int, float)) and not isinstance(value, bool) and not math.isfinite(value):
                raise ValueError(f"{node_id}.{key} must be finite")
        links = node.get("inputs", {})

        pins = node.get("ports", {})

        def edge(port):
            if port not in links:
                return None, 0
            source = links[port]
            names = sockets(self.nodes[source]["type"])
            return self._build(source), names.index(pins.get(port, names[0]))

        def src(port: str) -> int | None:
            handle, index = edge(port)
            if not index:
                return handle
            key = (links[port], pins[port])
            if key not in self._selected:
                scalar = CommonSettings(0, 1, 1, self.resolution, False, 0)
                self._selected[key] = self._component("channel", scalar, [(handle, index)], {})
            return self._selected[key]

        common = CommonSettings(int(p.get("seed", 0)), float(p.get("scale", 1.0)),
                                float(p.get("amplitude", 1.0)), self.resolution,
                                False, int(self.ridge or node_id in self._ridge_sources))
        if kind in COMPONENTS or kind == "output":
            if kind == "output":
                if "ridge" in links and self.ridge:
                    handle = self._component("pack", common, [edge("source"), edge("ridge")], {})
                elif "source" in pins:
                    handle = self._component("channel", common, [edge("source")], {})
                else:
                    handle = src("source")  # version 1 links carry optional layers
            else:
                edges = [edge(port) for port in SPECS[kind]["inputs"]]
                if kind == "surface" and edges[0][1]:
                    edges[0] = (src("source"), 0)
                handle = self._component(kind, common, edges, p)
            self.handles[node_id] = handle
            return handle
        if kind in ("legacy_perlin", "legacy_brownian", "voronoi", "white_noise"):
            factory = getattr(self.dll, {
                "legacy_perlin": "createPerlinGenerator",
                "legacy_brownian": "createBrownianPerlinGenerator",
                "voronoi": "createVoronoiGenerator",
                "white_noise": "createWhiteNoiseGenerator",
            }[kind])
            handle = factory(self.ctx, common)
            if not handle:
                raise ValueError(f"Native generator rejected settings for {node_id} ({kind})")
            self.handles[node_id] = handle
            return handle
        elif kind in ("world_x", "world_y"):
            args = CoordinateAxisSettings(0 if kind == "world_x" else 1)
            factory = self.dll.createCoordinateAxisGenerator
        elif kind == "noise":
            args = ScalarNoiseSettings(int(p["octaves"]), float(p["lacunarity"]),
                                       float(p["persistence"]), bool(p["signed"]))
            factory = self.dll.createScalarNoiseGenerator
        elif kind == "musgrave":
            factory = getattr(self.dll, "createMusgraveGenerator", None)
            if factory is None:
                raise ValueError("Musgrave ridges requires a newer HeightmapGen DLL")
            if not 1 <= int(p["octaves"]) <= 16 or int(p["octaves"]) != p["octaves"]:
                raise ValueError("Musgrave octaves must be an integer from 1 to 16")
            args = MusgraveSettings(int(p["octaves"]), float(p["lacunarity"]),
                                    float(p["hurst"]), float(p["offset"]), float(p["gain"]),
                                    float(p["distortion"]), src("warp_x"), src("warp_y"))
        elif kind == "domain_warp":
            args = DomainWarpSettings(src("source"), src("warp_x"), src("warp_y"),
                                      float(p["strength_x"]), float(p["strength_y"]))
            factory = self.dll.createDomainWarpGenerator
        elif kind in ("gradient_x", "gradient_y"):
            args = GradientSettings(src("source"), 0 if kind == "gradient_x" else 1,
                                    int(p["step"]))
            factory = self.dll.createGradientGenerator
        elif kind == "combine":
            operation = {"add": 0, "multiply": 1, "mix": 2}.get(str(p["operation"]))
            if operation is None:
                raise ValueError("Combine operation must be add, multiply, or mix")
            args = CombineSettings(src("first"), src("second"), src("mask"),
                                   operation, float(p["factor"]))
            factory = self.dll.createCombineGenerator
        elif kind in ("constant", "subtract", "multiply"):
            name = {"constant": "createConstantGenerator",
                    "subtract": "createSubtractGenerator",
                    "multiply": "createMultiplyGenerator"}[kind]
            factory = getattr(self.dll, name, None)
            if factory is None:
                raise ValueError(f"{kind} needs a newer HeightmapGen DLL ({name} not found); rebuild it")
            if kind == "constant":
                args = ConstantSettings(float(p["value"]))
            elif kind == "subtract":
                args = SubtractSettings(src("first"), src("second"))
            else:
                args = MultiplySettings(src("first"), src("second"))
        elif kind == "grenier":
            args = GrenierSettings(src("source"), src("slope_x"), src("slope_y"),
                                   src("amplitude_mask"), float(p["frequency"]),
                                   float(p["ravine_amplitude"]),
                                   float(p["second_frequency_ratio"]),
                                   float(p["second_amplitude_ratio"]),
                                   float(p["rounding"]), float(p["crest_amplitude"]),
                                   int(p["crest_octaves"]), bool(p["second_level"]),
                                   bool(p["radial_attenuation"]))
            factory = self.dll.createGrenierGenerator
        elif kind == "erosion_filter":
            args = ErosionFilterSettings()
            for name, value in EROSION_DEFAULTS.items():
                setattr(args, name, value)
            args.baseGeneratorImpl = src("source")
            args.erosionScale = float(p["erosion_scale"])
            args.strength = float(p["strength"])
            args.octaves = int(p["octaves"])
            factory = self.dll.createErosionFilterGenerator
        else:
            raise ValueError(f"Unsupported node {kind}")
        handle = factory(self.ctx, common, args)
        if not handle:
            raise ValueError(f"Native generator rejected settings for {node_id} ({kind})")
        self.handles[node_id] = handle
        return handle

    def close(self) -> None:
        if getattr(self, "ctx", None):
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
        if self.shared:
            error = C.create_string_buffer(1024)
            if not self.dll.readTerrainPresetChunk(self.output, x, y, values, count, error, len(error)):
                raise ValueError(f"Chunk ({x}, {y}): {error.value.decode(errors='replace')}")
        else:
            self.dll.getChunk(self.output, x, y, values)
        return values


def render_chunk_thumbnail(graph: dict, node_id: str, resolution: int, start_x: int,
                           start_y: int, signed: bool = False, dll: Path | None = None) -> Image.Image:
    """Keep the original sampling grid, including fixed ONNX input dimensions."""
    selected = dll or (BUILD_DLL if BUILD_DLL.is_file() else DEFAULT_DLL)
    with NativeGraph(selected, {**graph, "output": node_id}, resolution, ridge=False) as native:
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
    dll_path = dll or (BUILD_DLL if BUILD_DLL.is_file() else DEFAULT_DLL)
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


def sample_height_grid(graph: dict[str, Any], *, dll: Path | None = None,
                       resolution: int = 129, chunks_x: int = 2, chunks_y: int = 2,
                       start_x: int = 0, start_y: int = 0, workers: int = 4,
                       max_vertices: int = 1_000_000) -> tuple[int, int, array]:
    """Sample the graph at the exact chunk-grid vertices for the 3D viewer."""
    if chunks_x < 1 or chunks_y < 1:
        raise ValueError("Chunk counts must be positive")
    if workers < 1 or workers > 32:
        raise ValueError("Workers must be between 1 and 32")
    if resolution < 2 or resolution > 4096:
        raise ValueError("Chunk resolution must be between 2 and 4096")
    width = chunks_x * (resolution - 1) + 1
    height = chunks_y * (resolution - 1) + 1
    if width * height > max_vertices:
        raise ValueError(f"3D preview exceeds {max_vertices:,} vertices; reduce chunk settings")
    selected_dll = dll or (BUILD_DLL if BUILD_DLL.is_file() else DEFAULT_DLL)
    with NativeGraph(selected_dll, graph, resolution, ridge=False) as native:
        heights = array("f", [0.0]) * (width * height)

        def place_chunk(cx: int, cy: int, values: Any) -> None:
            for lx in range(resolution):
                for ly in range(resolution):
                    destination = ((cy * (resolution - 1) + ly) * width
                                   + cx * (resolution - 1) + lx)
                    source = (lx * resolution + ly) * native.stride
                    value = float(values[source])
                    if not math.isfinite(value):
                        raise ValueError(f"Non-finite height in chunk ({cx}, {cy})")
                    heights[destination] = value

        coordinates = iter((cx, cy) for cy in range(chunks_y) for cx in range(chunks_x))
        if workers == 1:
            for cx, cy in coordinates:
                place_chunk(cx, cy, native.read_chunk(start_x + cx, start_y + cy))
        else:
            with ThreadPoolExecutor(max_workers=workers) as pool:
                pending = {}
                def submit_next() -> bool:
                    try:
                        cx, cy = next(coordinates)
                    except StopIteration:
                        return False
                    pending[pool.submit(native.read_chunk, start_x + cx, start_y + cy)] = (cx, cy)
                    return True
                for _ in range(min(workers * 2, chunks_x * chunks_y)):
                    submit_next()
                while pending:
                    future = next(as_completed(tuple(pending)))
                    cx, cy = pending.pop(future)
                    place_chunk(cx, cy, future.result())
                    submit_next()
    return width, height, heights


def export_png(graph: dict[str, Any], path: Path, *, dll: Path | None = None,
               resolution: int = 129, chunks_x: int = 2, chunks_y: int = 2,
               start_x: int = 0, start_y: int = 0, workers: int = 4,
               ridge: bool = False) -> dict[str, Any]:
    """Stitch chunks without duplicate border pixels into a 16-bit PNG."""
    if chunks_x < 1 or chunks_y < 1:
        raise ValueError("Chunk counts must be positive")
    if workers < 1 or workers > 32:
        raise ValueError("Workers must be between 1 and 32")
    width = chunks_x * (resolution - 1) + 1
    height = chunks_y * (resolution - 1) + 1
    if width * height > 100_000_000:
        raise ValueError("Output exceeds 100 million pixels")
    path = Path(path)
    selected_dll = dll or (BUILD_DLL if BUILD_DLL.is_file() else DEFAULT_DLL)
    with NativeGraph(selected_dll, graph, resolution, ridge) as native:
        heights = array("f", [0.0]) * (width * height)
        ridge_data = (array("f", [0.0]) * (width * height)
                      if ridge and native.layer_mask & 1 else None)
        def place_chunk(cx: int, cy: int, values: Any) -> None:
            for lx in range(resolution):
                for ly in range(resolution):
                    index = ((cy * (resolution - 1) + ly) * width
                             + cx * (resolution - 1) + lx)
                    sample = (lx * resolution + ly) * native.stride
                    value = float(values[sample])
                    if not math.isfinite(value):
                        raise ValueError(f"Non-finite height at chunk ({cx}, {cy}) pixel ({lx}, {ly})")
                    heights[index] = value
                    if ridge_data is not None:
                        ridge_data[index] = float(values[sample + 1])

        coordinates = iter((cx, cy) for cy in range(chunks_y) for cx in range(chunks_x))
        if workers == 1:
            for cx, cy in coordinates:
                place_chunk(cx, cy, native.read_chunk(start_x + cx, start_y + cy))
        else:
            with ThreadPoolExecutor(max_workers=workers) as pool:
                pending = {}
                def submit_next() -> bool:
                    try:
                        cx, cy = next(coordinates)
                    except StopIteration:
                        return False
                    pending[pool.submit(native.read_chunk, start_x + cx, start_y + cy)] = (cx, cy)
                    return True
                for _ in range(min(workers * 2, chunks_x * chunks_y)):
                    submit_next()
                while pending:
                    future = next(as_completed(tuple(pending)))
                    cx, cy = pending.pop(future)
                    place_chunk(cx, cy, future.result())
                    submit_next()
        minimum, maximum = min(heights), max(heights)
        scale = 65535.0 / (maximum - minimum) if maximum > minimum else 0.0
        pixels = bytearray(width * height * 2)
        for index, value in enumerate(heights):
            struct.pack_into("<H", pixels, 2 * index,
                             max(0, min(65535, round((value - minimum) * scale))))
        path.parent.mkdir(parents=True, exist_ok=True)
        Image.frombytes("I;16", (width, height), bytes(pixels)).save(path)
        result = {"image": str(path.resolve()), "width": width, "height": height,
                  "minimum": minimum, "maximum": maximum, "chunks_x": chunks_x,
                  "chunks_y": chunks_y, "start_x": start_x, "start_y": start_y,
                  "chunk_resolution": resolution, "workers": workers,
                  "ridge_layer": ridge_data is not None}
        if ridge_data is not None:
            ridge_path = path.with_name(path.stem + "_ridge.png")
            ridge_pixels = bytearray(width * height * 2)
            for index, value in enumerate(ridge_data):
                if not math.isfinite(value):
                    raise ValueError("Non-finite ridge value")
                struct.pack_into("<H", ridge_pixels, 2 * index,
                                 max(0, min(65535, round((value + 1.0) * 32767.5))))
            Image.frombytes("I;16", (width, height), bytes(ridge_pixels)).save(ridge_path)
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

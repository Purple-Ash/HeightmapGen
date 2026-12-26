"""Generate the editable reference, component and error graphs."""
from __future__ import annotations

import json
from pathlib import Path

from terrain_components import FIELD, STATE, WAVE
from terrain_scalars import seed_graph
from terrain_graph import SPECS, example_graph, validate_graph

ROOT = Path(__file__).parent / "examples" / "reconstructions"
MODELS = {"Musgrave": "musgrave", "Grenier": "grenier", "Johansen": "erosion_filter"}


def pins(node, names):
    return {name: f"{node}.{name}" for name in names.split()}


def build(name, mode, params=None, *, source_amplitude=1.0, mask=None):
    """Expand the same parameter set into the original or its component DAG."""
    kind = MODELS[name]
    p = {**SPECS[kind]["params"], **(params or {})}
    graph = example_graph()
    base = graph["nodes"][0]
    base.pop("scalars", None)
    nodes = graph["nodes"] = []

    def add(key, block, col, row, inputs=None, **options):
        spec = SPECS[block]
        links, ports = {}, {}
        for port, wire in (inputs or {}).items():
            if wire is None:
                continue
            source, _, socket = wire.partition(".")
            links[port] = source
            if socket:
                ports[port] = socket
        assert not options.keys() - spec["params"].keys(), options
        node = dict(id=key, type=block, x=int(50 + col*330), y=int(50 + row*350),
                    inputs=links, params={**spec["params"], **options})
        if ports:
            node["ports"] = ports
        nodes.append(node)
        return key

    if name != "Musgrave":
        base["params"]["amplitude"] = source_amplitude
        nodes.append(base)
    if mask is not None:
        add("mask", "constant", 0, 3, value=mask)
    if mode in ("original", "comparison"):
        inputs = {} if name == "Musgrave" else {"source": "base"}
        if mask is not None:
            inputs["amplitude_mask"] = "mask"
        add("original", kind, 1, 0 if mode == "original" else 6.5, inputs, **p)
    if mode == "original":
        add("output", "output", 2, 0, {"source": "original"})
        return seed_graph(graph)

    seed = p["seed"]
    if name == "Musgrave":
        last = None
        for i in range(p["octaves"]):
            props = dict(octave=i, lacunarity=p["lacunarity"])
            xyz = pins(add(f"coords_{i}", "coordinates", 0, i, scale=p["scale"], **props), "x y z")
            vector = add(f"vector_{i}", "vector_noise", 1, i, xyz, seed=seed)
            warped = add(f"warped_{i}", "displace", 2, i, {**xyz, **pins(vector, "dx dy dz")},
                         distortion=p["distortion"])
            noise = add(f"perlin_{i}", "perlin3", 3, i, pins(warped, "x y z"), seed=seed)
            shape = add(f"ridge_{i}", "ridge_profile", 4, i, {"noise": noise}, offset=p["offset"])
            previous = pins(last, "total weight") if last else {}
            last = add(f"octave_{i}", "ridge_octave", 5 + i*0.36, i,
                       {"signal": shape, **previous}, hurst=p["hurst"], gain=p["gain"], **props)
        col = 6 + p["octaves"]*0.36
        composition = {"base": last, "ridge": "ridge_0.ridge"}
    else:
        add("coords", "coordinates", 0, 1, scale=p["scale"])
        xy = pins("coords", "x y")
        if name == "Grenier":
            add("smooth", "blur", 0, -0.8, {"source": "base"}, passes=p["blur_passes"])
        add("surface", "surface", 1, 0, {"source": "smooth" if name == "Grenier" else "base"},
            scale=p["scale"], johansen_precision=name == "Johansen")
        slopes = pins("surface", "slope_x slope_y")
        if name == "Grenier":
            height = "surface"
            amount = add("amount", "constant", 1, 2, value=p["ravine_amplitude"])
            if mask is not None:
                add("limit", "clamp", 1, 3, {"value": "mask"})
                amount = add("masked", "product", 2, 2, {"first": amount, "second": "limit"})
                # The mask also blends the blurred heights back into the source.
                add("whole", "constant", 1, 4, value=1.0)
                add("rest", "difference", 2, 4, {"first": "whole", "second": "limit"})
                add("source", "surface", 1, 5, {"source": "base"}, scale=p["scale"])
                add("bumps", "product", 3, 5, {"first": "source", "second": "rest"})
                add("smoothed", "product", 3, 4, {"first": "surface", "second": "limit"})
                height = add("blended", "add", 4, 4, {"first": "smoothed", "second": "bumps"})

            def level(index, source, start, row):
                direction = add(f"direction_{index}", "direction", start, row,
                                {"x": source+".slope_x", "y": source+".slope_y"})
                field = add(f"field_{index}", "gabor", start+1, row,
                            dict(xy, dir_x=direction+".x", dir_y=direction+".y"),
                            seed=seed, frequency=p["frequency"], second=index==2,
                            ratio=p["second_frequency_ratio"], kernel_density=p["kernel_density"])
                return add(f"profile_{index}", "profile", start+2, row, pins(field, FIELD),
                           rounding=p["rounding"], radial_attenuation=p["radial_attenuation"])

            first = level(1, "surface", 2, 0)
            crest = add("crest", "crest", 6, 2, dict(xy, phase=first+".phase"),
                        seed=seed, frequency=p["frequency"], crest_octaves=p["crest_octaves"],
                        frequency_ratio=p["crest_frequency_ratio"])
            second = None
            if p["second_level"]:
                add("enhanced", "enhance", 5, 1, dict(slopes, **pins(first, "grad_x grad_y"), amount=amount))
                second = level(2, "enhanced", 6, 0)
            add("detail", "detail", 9, 1, dict(first=first, amount=amount, crest=crest, second=second),
                crest_amplitude=p["crest_amplitude"], second_amplitude_ratio=p["second_amplitude_ratio"])
            composition = dict(base=height, delta="detail", ridge=first+".ridge")
            col = 10
        else:
            add("fade", "altitude_fade", 2, 1, {"height": "surface"})
            last = add("start", "erosion_start", 3, 0, dict(slopes, fade="fade"),
                       strength=p["strength"], erosion_scale=p["erosion_scale"])
            col = 4
            if mode == "stack":
                last = add("stack", "erosion_stack", col, 0, dict(pins(last, STATE), **xy),
                           seed=seed, octaves=p["octaves"])
                col += 1
            else:
                for i in range(p["octaves"]):
                    wave = add(f"wave_{i}", "phacelle", col, 1.65,
                               dict(xy, **pins(last, "slope_x slope_y frequency")), seed=seed)
                    last = add(f"step_{i}", "erosion_step", col+0.65, 0,
                               dict(pins(last, STATE), **pins(wave, WAVE)))
                    col += 1.65
            add("finish", "erosion_end", col, 0,
                dict(pins(last, "delta magnitude target ridge_mask"), initial_fade="fade"))
            composition = dict(base="surface", delta="finish", ridge="finish.ridge")
            col += 1
    add("rebuilt", "compose", col, 1, composition, amplitude=p["amplitude"])
    if mode == "comparison":
        for i, channel in enumerate(("height", "ridge")):
            diff = add(channel+"_diff", "difference", col+1, 2+i,
                       dict(first="original."+channel, second="rebuilt."+channel))
            add(channel+"_error", "absolute", col+2, 2+i, dict(value=diff))
        add("output", "output", col+3, 2, dict(source="height_error", ridge="ridge_error"))
    else:
        add("output", "output", col+1, 1, dict(source="rebuilt.height", ridge="rebuilt.ridge"))
    return seed_graph(graph)


if __name__ == "__main__":
    for name in MODELS:
        directory = ROOT / name
        directory.mkdir(parents=True, exist_ok=True)
        for mode in ("original", "modular", "comparison", "stack"):
            if mode == "stack" and name != "Johansen":
                continue
            graph = build(name, mode)
            validate_graph(graph)
            (directory / (mode + ".json")).write_text(json.dumps(graph, indent=2)+"\n", encoding="utf-8")

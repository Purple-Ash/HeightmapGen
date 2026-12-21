"""Verify saved graphs against raw DLL samples. Run from the repository root."""
import argparse
from array import array
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
import json
from pathlib import Path
from statistics import median
from time import perf_counter

from PIL import Image

from reconstruct_terrain import ROOT, MODELS, build
from terrain_graph import BUILD_DLL, DEFAULT_DLL, NativeGraph

# Windows x64 Release snapshot from the original DLL on fake-erosion (a3237af).
# Four native buffers, y outermost, x innermost. Border samples included.
BASELINE_DLL = "ddc2a58171756730bcbea5844d8f37bdfd92cc77780aa9974322b11f70ae6e10"
BASELINE = {
    "Musgrave": "31317876007ad7f5728935f3f0375f66ea7cd0e950ac75b6f8852ef806bc7b2b",
    "Grenier": "d81c0772c70703f8535c90cb86c65c293a834a092cf7349967c831e95f241def",
    "Johansen": "f25638cdb35ca6d2f682aed7c9d80f8adeb91d3d0a5913f45e2045b2b5081b4c",
}
TOLERANCE = 1e-6
POSITIONS = [(0, 0), (1, 0), (0, 1), (1, 1)]


def read(dll, graph, resolution, coords, *, ridge=True, parallel=False):
    with NativeGraph(dll, graph, resolution, ridge) as native:
        assert native.stride == (2 if ridge else 1)
        def chunk(pos):
            return bytes(native.read_chunk(*pos))
        if parallel:
            with ThreadPoolExecutor(4) as pool:
                return dict(zip(coords, pool.map(chunk, coords)))
        return {pos: chunk(pos) for pos in coords}


def grid(chunks, n):
    # Check seams before dropping shared edges, including the ridge map.
    data = {pos: array("f", raw) for pos, raw in chunks.items()}
    for (x, y), chunk in data.items():
        if (x+1, y) in data:
            assert chunk[-2*n:] == data[x+1, y][:2*n]
        if (x, y+1) in data:
            for c in range(2):
                assert chunk[2*n-2+c::2*n] == data[x, y+1][c::2*n]
    size = 2*n-1
    result = array("f", [0]) * (size*size*2)
    for (cx, cy), chunk in data.items():
        for x in range(n):
            start = 2*((n-1)*(cx+cy*size)+x)
            result[start:start+2*n*size:2*size] = chunk[x*2*n:(x+1)*2*n:2]
            result[start+1:start+1+2*n*size:2*size] = chunk[x*2*n+1:(x+1)*2*n:2]
    return result


def time_chunk(dll, graph):
    with NativeGraph(dll, graph, 127, True) as native:
        native.read_chunk(0, 0)
        timings = []
        for pos in POSITIONS * 2:
            start = perf_counter()
            native.read_chunk(*pos)
            timings.append((perf_counter()-start)*1000)
        return round(median(timings), 3)


def compare_variants(dll, name):
    cases = {
        "Grenier": [(dict(crest_amplitude=0.36, rounding=0.027), 0.74),
                    (dict(second_level=False, radial_attenuation=False), None)],
        "Musgrave": [(dict(distortion=-0.12, octaves=9, lacunarity=2.15, hurst=0.65), None),
                     (dict(distortion=0, octaves=1), None)],
        "Johansen": [(dict(erosion_scale=0.25, strength=0.34, octaves=8), None),
                     (dict(strength=0, octaves=2), None)],
    }
    coords = [(-2, -1), (-1, -1), (-2, 0), (-1, 0)]
    worst = 0.0
    for i, (options, mask) in enumerate(cases[name]):
        options.update(seed=2**40+78+i, amplitude=1.6)
        def variant(mode):
            return build(name, mode, options, source_amplitude=3.1, mask=mask)
        ref = read(dll, variant("original"), 33, coords)
        for mode in (["modular", "stack"] if name == "Johansen" else ["modular"]):
            graph = variant(mode)
            single = read(dll, graph, 33, coords)
            assert single == read(dll, graph, 33, coords[::-1], parallel=True)
            plain = read(dll, graph, 33, coords, ridge=False)
            for pos in coords:
                actual = array("f", single[pos])
                assert actual[::2] == array("f", plain[pos])
                for a, b in zip(actual, array("f", ref[pos])):
                    assert abs(a-b) <= TOLERANCE, (name, mode, pos, a, b)
                    worst = max(worst, abs(a-b))
    return worst


def verify(dll, name, folder, strict):
    graphs = {path.stem: json.loads(path.read_text(encoding="utf-8"))
              for path in (ROOT / name).glob("*.json")}
    chunks = read(dll, graphs["original"], 127, POSITIONS)
    checksum = sha256(b"".join(chunks.values())).hexdigest()
    if strict:
        assert checksum == BASELINE[name], (name, "original changed", checksum)
    original = grid(chunks, 127)
    rebuilt = grid(read(dll, graphs["modular"], 127, POSITIONS), 127)
    differences = grid(read(dll, graphs["comparison"], 127, POSITIONS), 127)
    if name == "Johansen":
        assert grid(read(dll, graphs["stack"], 127, POSITIONS), 127) == rebuilt
    # Ensure an intentional edit on just one side produces nonzero errors.
    modified = graphs["comparison"]
    edited = next(n for n in modified["nodes"] if n["id"] == "original")
    edited.pop("scalars")
    edited["params"]["seed"] += 1
    probe = array("f", read(dll, modified, 33, [(0,0)])[0,0])
    assert max(probe[::2]) > 0 and max(probe[1::2]) > 0
    result = dict(original_sha256=checksum, matches_capture=checksum == BASELINE[name],
                  variant_max=compare_variants(dll, name),
                  median_ms={k:time_chunk(dll, graphs[k]) for k in ("original","modular","stack") if k in graphs})
    for index, key in enumerate(("height", "ridge")):
        a, b = original[index::2], rebuilt[index::2]
        diff = [abs(x-y) for x,y in zip(a,b)]
        assert all(d <= TOLERANCE for d in diff)
        assert array("f", diff) == differences[index::2]
        result[key] = dict(max_abs=max(diff), mean_abs=sum(diff)/len(diff), bitwise=a.tobytes()==b.tobytes())
        if folder:
            lo, hi = (min(a), max(a)) if index == 0 else (-1.0,1.0)
            for title, values, start, end in (("original", a, lo, hi), ("modular", b, lo, hi),
                                               ("error", diff, 0, TOLERANCE)):
                pixels = bytes(max(0,min(255,round((x-start)*255/(end-start)))) for x in values)
                Image.frombytes("L",(253,253),pixels).save(folder / f"{name}-{key}-{title}.png")
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dll", type=Path, default=BUILD_DLL if BUILD_DLL.is_file() else DEFAULT_DLL)
    parser.add_argument("--report", type=Path, help="Write metrics and grayscale comparison images")
    parser.add_argument("--strict", action="store_true", help="Require original Windows Release hashes")
    args = parser.parse_args()
    if not __debug__:
        parser.error("Run without -O so numerical assertions are checked")
    if args.report:
        args.report.mkdir(parents=True, exist_ok=True)
    results = {name:verify(args.dll, name, args.report, args.strict) for name in MODELS}
    data = json.dumps(results, indent=2)
    print(data)
    if args.report:
        (args.report / "metrics.json").write_text(data+"\n", encoding="utf-8")

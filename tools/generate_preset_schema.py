"""Generate the native loader's name/default/socket registry from the editor."""
import argparse
import json
from terrain_graph import ROOT, SPECS, REQUIRED, CHUNK_TYPES, CHUNK_MATH
from terrain_components import sockets

HEADER = "// Node types with their sockets and default parameters. Values of op are TerrainOp indices, or -1.\n"


def schema():
    data = {}
    for kind, spec in SPECS.items():
        data[kind] = dict(inputs=spec["inputs"], required=REQUIRED.get(kind, []),
                          outputs=sockets(kind), params=spec["params"],
                          op=spec.get("op", -1), chunk=kind in CHUNK_TYPES)
        if kind in CHUNK_MATH:
            data[kind]["chunkMath"] = True
    # Keep one node per line and preserve parameter order for the component ABI.
    rows = [json.dumps(k) + ":" + json.dumps(v, separators=(",", ":")) for k, v in data.items()]
    return HEADER + 'R"hg({\n' + ',\n'.join(rows) + '\n})hg"\n'


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    dest = ROOT / "HeightmapGenerator/library/core/TerrainPresetSchema.inc"
    if parser.parse_args().check:
        if dest.read_text(encoding="utf-8") != schema():
            raise SystemExit("Preset schema changed. Run tools/generate_preset_schema.py")
    else:
        dest.write_text(schema(), encoding="utf-8")

"""Graph-wide numbers. These never occupy terrain channels or sample buffers."""
import math
import operator
import re

KINDS = {"input", "scalar_math"}
OPS = {"add": operator.add, "subtract": operator.sub, "multiply": operator.mul,
       "divide": operator.truediv, "absolute": abs, "remainder": operator.mod, "shift_left": operator.lshift,
       "shift_right": operator.rshift, "xor": operator.xor, "and": operator.and_, "or": operator.or_}
FLOAT_OPS = ("add", "subtract", "multiply", "divide", "absolute")
MIN_INT = -(1 << 63)
MAX_INT = (1 << 63) - 1


def number(value, kind):
    if kind == "int" and type(value) is int and MIN_INT <= value <= MAX_INT:
        return value
    if kind == "float" and type(value) in (float, int) and abs(value) <= 3.4028234663852886e38:
        return float(value)
    raise ValueError(f"Expected a finite float or a signed 64-bit int for {kind}, got {value!r}")


def evaluate(op, a, b, kind):
    if op not in (FLOAT_OPS if kind == "float" else OPS):
        raise ValueError(f"Invalid {kind} operation: {op}")
    if op == "absolute":
        if kind == "int" and a == MIN_INT:
            raise ValueError("Absolute value exceeds signed 64-bit range")
        return abs(a)
    if op in ("shift_left", "shift_right") and not 0 <= b < 64:
        raise ValueError("Shift count must be between 0 and 63")
    if op in ("divide", "remainder"):
        if b == 0:
            raise ValueError("Cannot divide by zero")
        if kind == "int":
            quotient = abs(a) // abs(b) * (-1 if (a < 0) != (b < 0) else 1)
            return number(quotient if op == "divide" else a - quotient * b, kind)
    result = OPS[op](a, b)
    if kind == "int":
        return (result - MIN_INT) % (1 << 64) + MIN_INT
    return number(result, kind)


def scalar_params(node, specs):
    if node["type"] == "scalar_math":
        keys = ("a",) if node.get("params", {}).get("operation") == "absolute" else ("a", "b")
        return dict.fromkeys(keys, node.get("dtype", "int"))
    return {key: type(value).__name__ for key, value in specs[node["type"]]["params"].items()
            if type(value) in (int, float)}


def outputs(node):
    if node["type"] == "input":
        return {f["name"]: f["type"] for f in node["fields"]}
    if node["type"] == "scalar_math":
        return {"result": node.get("dtype", "int")}
    return {}


def resolve_scalars(nodes, specs):
    """Return socket values and bound parameters without changing literal fallbacks."""
    values, bindings = {}, {}
    seen_input = False
    for node in nodes.values():
        if not isinstance(node.get("scalars", {}), dict):
            raise ValueError("Invalid scalar links")
        if node["type"] != "input":
            continue
        if seen_input or not isinstance(node.get("fields"), list):
            raise ValueError("Use one Input block with a list of fields")
        seen_input = True
        for field in node["fields"]:
            name = field.get("name") if isinstance(field, dict) else None
            if not isinstance(name, str) or not re.fullmatch(r"[a-zA-Z_][a-zA-Z0-9_]*", name):
                raise ValueError("Use a name such as Seed or Noise_scale")
            key = node["id"], name
            if key in values:
                raise ValueError(f"Duplicate input {name}")
            kind = field.get("type")
            default = number(field.get("default"), kind)
            values[key] = number(field.get("value", default), kind)

    active = set()

    def visit(node):
        nid = node["id"]
        if nid in bindings:
            return
        if nid in active or len(active) >= 128:
            raise ValueError(f"Scalar cycle or excessive depth at {nid}")
        active.add(nid)
        params = scalar_params(node, specs)
        bound = {}
        for param, wire in node.get("scalars", {}).items():
            if (not isinstance(wire, list) or len(wire) != 2 or
                    not all(isinstance(s, str) for s in wire) or wire[0] not in nodes):
                raise ValueError(f"Invalid scalar source for {nid}.{param}")
            parent = nodes[wire[0]]
            kind = outputs(parent).get(wire[1])
            if not kind or params.get(param) != kind:
                raise ValueError(f"{nid}.{param} needs a matching scalar ({params.get(param)})")
            visit(parent)
            value = values[tuple(wire)]
            if kind == "int" and (param != "seed" or node["type"] == "hydraulic_erosion") and node["type"] != "scalar_math":
                if not -(1 << 31) <= value < 1 << 31:
                    raise ValueError(f"{nid}.{param} needs a 32-bit integer")
            bound[param] = value
        if node["type"] == "scalar_math":
            p = {**specs["scalar_math"]["params"], **node.get("params", {}), **bound}
            kind = node.get("dtype", "int")
            a = number(p["a"], kind)
            b = number(p["b"], kind) if "b" in params else None
            values[nid, "result"] = evaluate(p["operation"], a, b, kind)
        bindings[nid] = bound
        active.remove(nid)

    for node in nodes.values():
        visit(node)
    return values, bindings


def seed_graph(graph):
    """Expose one seed, keeping the relative seeds of all original generators."""
    nodes = graph["nodes"]
    seeded = [n for n in nodes if "seed" in n.get("params", {})]
    base = seeded[0]["params"]["seed"]
    x = min(n["x"] for n in nodes) - 315
    left = x - 315 if any(n["params"]["seed"] != base for n in seeded) else x
    y = min(n["y"] for n in nodes)
    sources = {base: ["input", "Seed"]}
    nodes.append(dict(id="input", type="input", x=left, y=y, inputs={}, params={},
                      fields=[dict(name="Seed", type="int", default=base)]))
    for node in seeded:
        seed = node["params"]["seed"]
        if seed not in sources:
            key = f"seed_{len(sources)}"
            nodes.append(dict(id=key, type="scalar_math", x=x, y=y+150*len(sources),
                              inputs={}, dtype="int", params=dict(operation="add", a=0, b=seed-base),
                              scalars=dict(a=sources[base].copy())))
            sources[seed] = [key, "result"]
        node["scalars"] = dict(seed=sources[seed].copy())
    return graph

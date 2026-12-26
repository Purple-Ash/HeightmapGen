# Terrain preset format

A preset is a UTF-8 JSON file that describes terrain as a graph of nodes.
`readTerrainPresetGrid` reads its grid settings and `createTerrainPreset` builds
its generator. Node types, sockets and default parameters are listed in
[TerrainPresetSchema.inc](../HeightmapGenerator/library/core/TerrainPresetSchema.inc).

## Example

```json
{
	"version": 2,
	"nodes": [
		{"id": "in", "type": "input", "fields": [{"name": "Seed", "type": "int", "default": 42}]},
		{"id": "base", "type": "noise", "params": {"scale": 0.02}, "scalars": {"seed": ["in", "Seed"]}},
		{"id": "ravines", "type": "grenier", "params": {"ravine_amplitude": 0.1}, "inputs": {"source": "base"}},
		{"id": "out", "type": "output",
			"inputs": {"source": "ravines", "ridge": "ravines"},
			"ports": {"source": "height", "ridge": "ridge"}}
	],
	"output": "out",
	"export": {"resolution": 129, "chunks_x": 2, "chunks_y": 2, "start_x": 0, "start_y": 0, "ridge": true}
}
```

## Graph

| Field | Meaning |
|---|---|
| `version` | 1 or 2. Chunk nodes (`"chunk":true` in the schema) need version 2. |
| `nodes` | At most 2048 nodes, in any order. Cycles are rejected. |
| `output` | ID of the node that produces the terrain. |
| `export` | Optional grid. Defaults: `resolution` 127, 2 × 2 chunks starting at 0, 0, `ridge` false. |

## Nodes

| Field | Meaning |
|---|---|
| `id` | Unique, not empty. |
| `type` | A node type from the schema. |
| `params` | Parameters that differ from the defaults. Unknown names are rejected. |
| `inputs` | Input socket → ID of the source node. |
| `ports` | Input socket → output socket of that source. The first output is used when omitted. |
| `scalars` | Parameter → `[node ID, output name]` of an `input` or `scalar_math` node. Replaces the value in `params`. |

- `input` has `fields`, each with `name`, `type` (`int` or `float`), `default` and
  optionally `value`, which wins over the default. A graph has at most one.
- `scalar_math` has a `dtype` (`int` or `float`, `int` when omitted). Its output is `result`.

Chunk nodes produce whole chunks, so only `output`, `blender` and the nodes
marked `chunkMath` can read them. A branch can contain one `blender`.

## Things to know

- **Height scale.** `erosion_filter`, `grenier`, `surface` and `hydraulic_erosion`
  divide their source by its `amplitude`, to work on heights of about 0 to 1.
  `domain_warp` and `channel` keep the amplitude of their source. Math nodes such
  as `combine` and `multiply` always count as amplitude 1, so bring heights to about
  0 to 1 before one of these filters reads them.
- **Slopes for `grenier`.** The node blurs its source and follows the slopes of the
  result, so it needs no slope inputs. To replace them, connect `gradient_x` and
  `gradient_y` with `step` 1, and place a `blur` before them: ravines break into pieces
  on rough slopes. The slopes of `surface` are already scaled and distort the second
  ravine level.
- **Size of a blur.** `blur` and the `blur_passes` of `grenier` count passes over
  neighboring world samples, so the blur does not grow with `scale`.
- **Legacy seeds.** `legacy_perlin` and `legacy_brownian` ignore a `seed` in
  `params`, so that old terrain keeps its shape. A seed connected through
  `scalars` works, except 0, which also selects the original noise.
- **`power`.** A negative height with a fractional exponent, or zero with a
  negative exponent, has no finite result, and reading the chunk fails. Place
  `absolute` or `clamp` before it.
- **`bp` and `model_erosion`.** `model` is the name of an `.onnx` file in the model
  directory, not a path. The resolution must match the model's output.

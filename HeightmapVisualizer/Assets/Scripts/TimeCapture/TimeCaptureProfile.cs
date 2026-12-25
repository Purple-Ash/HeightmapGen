#if UNITY_EDITOR
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using static TerrainStudyCapture;

// Benchmark settings. Grid sizes live here and never change the JSON presets.
public sealed class TimeCaptureProfile : ScriptableObject
{
    [Serializable]
    public sealed class Entry
    {
        public string file;
        public bool run = true;
        // Comma-separated sides of square grids, so "1, 4" means 1×1 and 4×4.
        public string grids = DefaultGrids;
        public int repetitions = 10;

        internal int[] Sizes()
        {
            var sizes = (grids ?? "").Split(new[] { ',', ' ', ';' }, StringSplitOptions.RemoveEmptyEntries)
                .Select(s => int.TryParse(s, out int n) ? n : 0).ToArray();
            Check(sizes.Length > 0 && sizes.All(n => n >= 1 && n <= MaxGrid) && sizes.Distinct().Count() == sizes.Length,
                $"{file}: enter different grid sizes from 1 to {MaxGrid}, for example \"1, 2, 4\".");
            return sizes;
        }
    }

    internal const string DefaultGrids = "1, 2, 3, 4";
    internal const int MaxGrid = 64;

    // One grid cell covers about 512 × 512 samples for every preset.
    private const int CellSamples = 512;

    public List<Entry> entries = new List<Entry>();
    public int warmupChunks = 1, orderSeed = 42;
    public string outputFolder = "TimeCaptures";

    internal Entry[] Selected => entries.Where(e => e.run).ToArray();
    internal string RootFolder => Path.GetFullPath(Path.Combine(Application.dataPath, "..", outputFolder));

    // Model Erosion has 128-sample chunks, so 4 × 4 of them fill one grid cell.
    internal static int ChunksPerCell(int resolution) => Math.Max(1, CellSamples / resolution);

    // Reproduces the start of the 1×1 and 4×4 presets. Every larger grid contains the smaller ones.
    internal static int Start(int size, int chunksPerCell) => -((size - 1) / 2) * chunksPerCell;

    internal void Validate()
    {
        Check(!EditorApplication.isPlayingOrWillChangePlaymode, "Stop Play Mode before measuring.");
        var selected = Selected;
        Check(selected.Length > 0, "Select at least one preset.");
        Check(selected.Select(e => e.file).Distinct(StringComparer.OrdinalIgnoreCase).Count() == selected.Length,
            "Remove duplicate presets.");
        foreach (var entry in selected)
        {
            entry.Sizes();
            Check(entry.repetitions >= 1 && entry.repetitions <= 10000, $"{entry.file}: use 1–10,000 repetitions.");
        }
        Check(warmupChunks >= 0 && warmupChunks <= 100, "Use 0–100 warm-up chunks.");
        Check(!string.IsNullOrWhiteSpace(outputFolder), "Select an output folder.");
    }
}
#endif

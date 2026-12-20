using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Security.Cryptography;
using System.Linq;
using System.Runtime.InteropServices;
using System.Threading;

public class TerrainGen
{
    public enum GeneratorType
    {
        HydraulicErosion, Perlin, BrownianNoise, BPGenerator, ModelErosion,
        JohansenErosionFilter, ErosionRidgeMap, GraphPreset, ErosionWithFilter
    }
}

static class NativeSmoke
{
    static HeightmapGenAPI.CommonSettings Settings(bool cache) =>
        new HeightmapGenAPI.CommonSettings { seed = 42, scale = .03f, amplitude = 5, resolution = 24, cacheable = cache };
    static HeightmapGenAPI.HydraulicErosionSettings Erosion()
    {
        var settings = HeightmapGenAPI.HydraulicErosionSettings.Default;
        settings.numIterations = 2;
        return settings;
    }
    static Dictionary<(int, int), float[]> Reference(TerrainGen.GeneratorType type, bool cache)
    {
        var settings = Settings(cache);
        var ctx = HeightmapGenAPI.createContext(0);
        IntPtr baseGen = IntPtr.Zero, gen = IntPtr.Zero;
        try
        {
            if (type == TerrainGen.GeneratorType.Perlin) gen = HeightmapGenAPI.createPerlinGenerator(ctx, settings);
            else if (type == TerrainGen.GeneratorType.BrownianNoise) gen = HeightmapGenAPI.createBrownianPerlinGenerator(ctx, settings);
            else
            {
                var baseSettings = settings; baseSettings.amplitude = 1;
                baseGen = HeightmapGenAPI.createBrownianPerlinGenerator(ctx, baseSettings);
                var erosion = Erosion(); erosion.baseGeneratorImpl = baseGen;
                gen = HeightmapGenAPI.createHydraulicErosionGenerator(ctx, settings, erosion);
            }
            var output = new Dictionary<(int, int), float[]>();
            for (int x = -1; x <= 1; x++) for (int y = -1; y < 1; y++)
            {
                var data = new float[24 * 24];
                HeightmapGenAPI.getChunk(gen, x, y, data);
                output.Add((x, y), data);
            }
            return output;
        }
        finally
        {
            if (gen != IntPtr.Zero) HeightmapGenAPI.destroyGenerator(gen);
            if (baseGen != IntPtr.Zero) HeightmapGenAPI.destroyGenerator(baseGen);
            HeightmapGenAPI.destroyContext(ctx);
        }
    }
    static void Main(string[] args)
    {
        if (args.Length != 1) throw new ArgumentException("Pass the absolute path to the rebuilt native library.");
        NativeLibrary.SetDllImportResolver(typeof(HeightmapGenAPI).Assembly,
            (name, assembly, searchPath) => name == "HeightmapGen" ? NativeLibrary.Load(args[0]) : IntPtr.Zero);
        int cases = 0;
        foreach (var type in new[] {
            TerrainGen.GeneratorType.HydraulicErosion,
            TerrainGen.GeneratorType.Perlin,
            TerrainGen.GeneratorType.BrownianNoise })
        foreach (bool cache in new[] { false, true })
        {
            var expected = Reference(type, cache);
            foreach (int workers in new[] { 0, 1, 3 })
            {
                using var session = new TerrainGenerationSession(type, Settings(cache), Erosion(),
                    default(HeightmapGenAPI.BPGeneratorSettings), default(HeightmapGenAPI.ModelErosionSettings),
                    3, 2, workers);
                var output = new Dictionary<(int, int), float[]>();
                var timeout = Stopwatch.StartNew();
                while (true)
                {
                    if (session.TryTake(out var result)) output.Add((result.X, result.Y), result.Pixels);
                    else if (session.Completion.IsCompleted)
                    {
                        while (session.TryTake(out result)) output.Add((result.X, result.Y), result.Pixels);
                        break;
                    }
                    else Thread.Sleep(1);
                    if (timeout.Elapsed.TotalSeconds > 20) throw new TimeoutException();
                }
                session.Completion.GetAwaiter().GetResult();
                if (output.Count != expected.Count || expected.Any(pair => !output[pair.Key].SequenceEqual(pair.Value)))
                    throw new Exception($"Output differs for {type}, cache={cache}, workers={workers}");
                cases++;
            }
        }
        // Cancel with outstanding requests / a full consumer queue. Disposal is only
        // legal after all native teardown has completed.
        for (int attempt = 0; attempt < 20; attempt++)
        {
            using var session = new TerrainGenerationSession(TerrainGen.GeneratorType.HydraulicErosion,
                Settings(true), Erosion(), default(HeightmapGenAPI.BPGeneratorSettings),
                default(HeightmapGenAPI.ModelErosionSettings), 100, 100, 3);
            Thread.Sleep(attempt % 4);
            session.Cancel();
            if (!session.Completion.Wait(TimeSpan.FromSeconds(20))) throw new TimeoutException("Cancellation did not drain.");
            session.Completion.GetAwaiter().GetResult();
        }
        Console.WriteLine($"PASS: {cases} native/managed output comparisons and 20 cancellation/drain cycles.");
        FilteredErosion();
        InterleavedRidge();
        Presets();
    }

    static void FilteredErosion()
    {
        float[] Generate(TerrainGen.GeneratorType type, int iterations, float strength, bool blend = false)
        {
            var settings = Settings(blend);
            if (type != TerrainGen.GeneratorType.JohansenErosionFilter)
                settings.requestedLayers = HeightmapGenAPI.RidgeMapLayer;
            var filter = HeightmapGenAPI.ErosionFilterSettings.Default;
            filter.strength = strength;
            var erosion = Erosion();
            erosion.numIterations = iterations;
            erosion.padding = 5;
            var blender = new HeightmapGenAPI.BlenderSettings { blendingRadius = 3, edgeSamplingRadius = 2 };
            using var session = new TerrainGenerationSession(type, settings, erosion, default, default,
                blend, blender, filter, 2, 1, blend ? 2 : 0);
            var chunks = new Dictionary<int, float[]>();
            var clock = Stopwatch.StartNew();
            while (chunks.Count < 2)
            {
                if (session.TryTake(out var item))
                {
                    if (item.Stride != 1 || item.LayerMask != 0 || !item.Pixels.All(float.IsFinite))
                        throw new Exception("Expected finite, height-only erosion output");
                    chunks.Add(item.X, item.Pixels);
                }
                else if (session.Completion.IsFaulted) session.Completion.GetAwaiter().GetResult();
                else Thread.Sleep(1);
                if (clock.Elapsed.TotalSeconds > 20) throw new TimeoutException("Filtered erosion stalled");
            }
            session.Completion.GetAwaiter().GetResult();
            if (blend)
            {
                int n = settings.resolution;
                for (int i = 0; i < n; i++)
                    if (Math.Abs(chunks[-1][(n - 1) * n + i] - chunks[0][i]) > 1e-6f)
                        throw new Exception("Blended erosion seam");
            }
            return chunks[-1].Concat(chunks[0]).ToArray();
        }

        const TerrainGen.GeneratorType combined = TerrainGen.GeneratorType.ErosionWithFilter;
        var hydraulic = Generate(TerrainGen.GeneratorType.HydraulicErosion, 2, 0);
        var filtered = Generate(TerrainGen.GeneratorType.JohansenErosionFilter, 0, .37f);
        var both = Generate(combined, 2, .37f);
        if (!Generate(combined, 2, 0).SequenceEqual(hydraulic))
            throw new Exception("Zero filter strength changed hydraulic erosion");
        if (!Generate(combined, 0, .37f).SequenceEqual(filtered))
            throw new Exception("Zero hydraulic iterations changed the Johansen filter");
        if (both.SequenceEqual(hydraulic) || both.SequenceEqual(filtered) ||
            both.SequenceEqual(Generate(combined, 2, .1f)) || both.SequenceEqual(Generate(combined, 1, .37f)))
            throw new Exception("Combined erosion did not respect both sets of controls");
        Generate(combined, 2, .37f, true);
        Console.WriteLine("PASS: ErosionWithFilter without presets, individual controls, threaded blending and seam.");
    }

    static void Presets()
    {
        string streaming = Path.GetFullPath("HeightmapVisualizer/Assets/StreamingAssets");
        foreach (var file in new[] { "01-base.terrain.json", "02-johansen.terrain.json",
                                    "03-grenier.terrain.json", "04-hydraulic-blended.terrain.json",
                                    "05-erosion-difference.terrain.json" })
        {
            var preset = new TerrainPreset(file, streaming);
            var grid = preset.Window;
            string reference = null;
            foreach (var (cache, workers) in new[] { (false, 0), (true, 0), (true, 1), (true, 3) })
            {
                var settings = Settings(cache);
                settings.resolution = grid.Resolution;
                using var session = new TerrainGenerationSession(TerrainGen.GeneratorType.GraphPreset,
                    settings, default, default, default, false, default, default,
                    grid.Width, grid.Height, workers, preset);
                var output = new Dictionary<(int, int), float[]>();
                var clock = Stopwatch.StartNew();
                while (true)
                {
                    if (session.TryTake(out var item)) output.Add((item.X, item.Y), item.Pixels);
                    else if (session.Completion.IsCompleted)
                    {
                        while (session.TryTake(out item)) output.Add((item.X, item.Y), item.Pixels);
                        break;
                    }
                    else Thread.Sleep(1);
                    if (clock.Elapsed.TotalSeconds > 60) throw new TimeoutException("Preset stalled");
                }
                session.Completion.GetAwaiter().GetResult();
                using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
                for (int y = grid.StartY; y < grid.StartY + grid.Height; y++)
                for (int x = grid.StartX; x < grid.StartX + grid.Width; x++)
                    hash.AppendData(MemoryMarshal.AsBytes(output[(x, y)].AsSpan()));
                string value = Convert.ToHexString(hash.GetHashAndReset()).ToLowerInvariant();
                reference ??= value;
                if (value != reference) throw new Exception($"Preset mismatch for {file} ({cache}/{workers})");
            }
            Console.WriteLine($"PASS: {Path.GetFileName(file)}: {reference}");
        }
    }

    static void InterleavedRidge()
    {
        if (Marshal.SizeOf<HeightmapGenAPI.CommonSettings>() != 32 ||
            Marshal.OffsetOf<HeightmapGenAPI.CommonSettings>("requestedLayers").ToInt32() != 24)
            throw new Exception("CommonSettings ABI layout mismatch");
        var settings = Settings(false);
        settings.resolution = 17;
        settings.requestedLayers = HeightmapGenAPI.RidgeMapLayer;
        IntPtr ctx = HeightmapGenAPI.createContext(0);
        IntPtr source = IntPtr.Zero, filter = IntPtr.Zero, blender = IntPtr.Zero;
        try
        {
            source = HeightmapGenAPI.createBrownianPerlinGenerator(ctx, settings);
            var erosion = HeightmapGenAPI.ErosionFilterSettings.Default;
            erosion.baseGeneratorImpl = source;
            filter = HeightmapGenAPI.createErosionFilterGenerator(ctx, settings, erosion);
            var blending = new HeightmapGenAPI.BlenderSettings
            {
                baseGeneratorImpl = filter, blendingRadius = 2, edgeSamplingRadius = 2
            };
            blender = HeightmapGenAPI.createBlenderGenerator(ctx, settings, blending);
            if (source == IntPtr.Zero || filter == IntPtr.Zero || blender == IntPtr.Zero ||
                HeightmapGenAPI.getOutputStride(source) != 1 ||
                HeightmapGenAPI.getOutputStride(filter) != 2 ||
                HeightmapGenAPI.getOutputStride(blender) != 2 ||
                HeightmapGenAPI.getOutputLayerMask(blender) != HeightmapGenAPI.RidgeMapLayer)
                throw new Exception("Native output layer queries failed");
            var pixels = new float[17 * 17 * 2];
            var point = new float[2];
            HeightmapGenAPI.getChunk(filter, -1, 0, pixels);
            HeightmapGenAPI.getPointData(filter, -13, 5, point);
            if (point[0] != pixels[(3 * 17 + 5) * 2] ||
                point[1] != pixels[(3 * 17 + 5) * 2 + 1] ||
                !pixels.Where((_, index) => index % 2 == 1).Any(value => Math.Abs(value) > 0.001f))
                throw new Exception("Interleaved native pixel data mismatch");
            HeightmapGenAPI.getChunk(blender, -1, 0, pixels);
            if (pixels.Any(value => !float.IsFinite(value)))
                throw new Exception("Blender produced non-finite interleaved pixels");
        }
        finally
        {
            if (blender != IntPtr.Zero) HeightmapGenAPI.destroyGenerator(blender);
            if (filter != IntPtr.Zero) HeightmapGenAPI.destroyGenerator(filter);
            if (source != IntPtr.Zero) HeightmapGenAPI.destroyGenerator(source);
            HeightmapGenAPI.destroyContext(ctx);
        }
        Console.WriteLine("PASS: native interleaved ridge layer and Blender ABI.");
    }
}

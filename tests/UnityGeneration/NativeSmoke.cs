using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Runtime.InteropServices;
using System.Threading;

public class TerrainGen
{
    public enum GeneratorType
    {
        HydraulicErosion, Perlin, BrownianNoise, BPGenerator, ModelErosion,
        ErosionFilter, ErosionRidgeMap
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
        InterleavedRidge();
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

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Tasks;

internal sealed class TerrainGenerationSession : IDisposable
{
    internal readonly struct Result
    {
        public readonly int X;
        public readonly int Y;

        // Interleaved pixels: [height, optional layers...] for each grid point.
        public readonly float[] Pixels;
        public readonly int Stride;
        public readonly uint LayerMask;

        public Result(int x, int y, float[] pixels, int stride, uint layerMask)
        {
            Pixels = pixels;
            Stride = stride;
            LayerMask = layerMask;
            X = x;
            Y = y;
        }
    }

    private const long BufferBudgetBytes = 64L * 1024 * 1024;
    private readonly CancellationTokenSource cancellation = new CancellationTokenSource();
    private readonly BlockingCollection<Result> results;
    public Task Completion { get; }

    public static Task<HeightmapGenAPI.GeneratorRequirements> QueryModelRequirementsAsync(string modelPath)
    {
        return Task.Run(() =>
        {
            IntPtr context = HeightmapGenAPI.createContext(0);
            if (context == IntPtr.Zero)
            {
                throw new InvalidOperationException("Failed to create a context to query ONNX model requirements.");
            }

            try
            {
                if (!HeightmapGenAPI.queryModelRequirements(context, modelPath, out var requirements))
                {
                    throw new InvalidOperationException($"Could not read ONNX model requirements: {modelPath}");
                }
                if (requirements.resolution < 1)
                {
                    throw new InvalidOperationException($"ONNX model does not report a fixed output resolution: {modelPath}");
                }
                return requirements;
            }
            finally
            {
                HeightmapGenAPI.destroyContext(context);
            }
        });
    }

    public TerrainGenerationSession(TerrainGen.GeneratorType type, HeightmapGenAPI.CommonSettings settings,
        HeightmapGenAPI.HydraulicErosionSettings erosion, HeightmapGenAPI.BPGeneratorSettings bp,
        HeightmapGenAPI.ModelErosionSettings modelErosion, int width, int height, int workerCount)
        : this(type, settings, erosion, bp, modelErosion, false,
            new HeightmapGenAPI.BlenderSettings(), width, height, workerCount)
    {
    }

    public TerrainGenerationSession(TerrainGen.GeneratorType type, HeightmapGenAPI.CommonSettings settings,
        HeightmapGenAPI.HydraulicErosionSettings erosion, HeightmapGenAPI.BPGeneratorSettings bp,
        HeightmapGenAPI.ModelErosionSettings modelErosion, bool useBlender,
        HeightmapGenAPI.BlenderSettings blender,
        int width, int height, int workerCount)
        : this(type, settings, erosion, bp, modelErosion, useBlender, blender,
            HeightmapGenAPI.ErosionFilterSettings.Default, width, height, workerCount)
    {
    }

    public TerrainGenerationSession(TerrainGen.GeneratorType type, HeightmapGenAPI.CommonSettings settings,
        HeightmapGenAPI.HydraulicErosionSettings erosion, HeightmapGenAPI.BPGeneratorSettings bp,
        HeightmapGenAPI.ModelErosionSettings modelErosion, bool useBlender,
        HeightmapGenAPI.BlenderSettings blender, HeightmapGenAPI.ErosionFilterSettings filter,
        int width, int height, int workerCount, TerrainPreset preset = null)
    {
        if (type == TerrainGen.GeneratorType.GraphPreset)
        {
            if (preset == null || useBlender || preset.Window.Resolution != settings.resolution ||
                preset.Window.Width != width || preset.Window.Height != height)
                throw new ArgumentException("Preset must own the sampling grid and blending.");
        }
        else if (preset != null) throw new ArgumentException("Unexpected preset.");
        if (settings.resolution < 1 || width < 0 || height < 0)
        {
            throw new ArgumentOutOfRangeException(nameof(settings), "Invalid terrain dimensions");
        }

        if (workerCount < 0 || workerCount > 64)
        {
            throw new ArgumentOutOfRangeException(nameof(settings), "Invalid worker count");
        }

        int samples = checked(settings.resolution * settings.resolution);
        int count = checked(width * height);

        if (type == TerrainGen.GeneratorType.HydraulicErosion ||
            type == TerrainGen.GeneratorType.ErosionWithFilter)
        {
            if (erosion.erosionRadius < 1 || erosion.padding < 0 || erosion.numIterations < 0)
            {
                throw new ArgumentOutOfRangeException(nameof(erosion));
            }
        }
        if (useBlender &&
            (blender.blendingRadius < 1 || blender.blendingRadius > settings.resolution / 2 ||
             blender.edgeSamplingRadius < 1 || blender.edgeSamplingRadius > settings.resolution))
        {
            throw new ArgumentOutOfRangeException(nameof(blender));
        }

        // Account for both queued managed results and cached native outputs
        // A single large chunk may exceed this budget
        // meshes/erosion scratch space are separate
        int bufferSlots = (int)Math.Max(1L, BufferBudgetBytes / (2L * sizeof(float) * samples));
        int window = Math.Max(1, Math.Min(Math.Min(count, Math.Max(1, workerCount)), bufferSlots));
        int nativeWorkers = settings.cacheable ? Math.Min(workerCount, window) : 0;
        results = new BlockingCollection<Result>(window);
        Completion = Task.Run(() => Generate(type, settings, erosion, bp, modelErosion, useBlender, blender, filter,
            width, height, count, samples, window, nativeWorkers, preset));
    }

    public bool TryTake(out Result result) => results.TryTake(out result);
    public void Cancel() => cancellation.Cancel();

    private void Generate(TerrainGen.GeneratorType type, HeightmapGenAPI.CommonSettings settings,
        HeightmapGenAPI.HydraulicErosionSettings erosion, HeightmapGenAPI.BPGeneratorSettings bp,
        HeightmapGenAPI.ModelErosionSettings modelErosion, bool useBlender,
        HeightmapGenAPI.BlenderSettings blender, HeightmapGenAPI.ErosionFilterSettings filter,
        int width, int height,
        int count, int samples, int window, int workers, TerrainPreset preset)
    {
        int startX = preset?.Window.StartX ?? -(width / 2);
        int startY = preset?.Window.StartY ?? -(height / 2);
        IntPtr context = IntPtr.Zero;
        IntPtr generator = IntPtr.Zero;
        IntPtr blenderBaseGenerator = IntPtr.Zero;
        IntPtr filterGenerator = IntPtr.Zero;
        IntPtr baseGenerator = IntPtr.Zero;
        CancellationToken token = cancellation.Token;
        try
        {
            token.ThrowIfCancellationRequested();
            if (count == 0) return;
            context = HeightmapGenAPI.createContext(workers);
            if (context == IntPtr.Zero) throw new InvalidOperationException("Failed to create HeightmapGen context.");

            switch (type)
            {
                case TerrainGen.GeneratorType.GraphPreset:
                    generator = preset.Create(context, settings.cacheable);
                    break;
                case TerrainGen.GeneratorType.Perlin:
                    generator = HeightmapGenAPI.createPerlinGenerator(context, settings);
                    break;
                case TerrainGen.GeneratorType.BrownianNoise:
                    generator = HeightmapGenAPI.createBrownianPerlinGenerator(context, settings);
                    break;
                case TerrainGen.GeneratorType.BPGenerator:
                    generator = HeightmapGenAPI.createBPGenerator(context, settings, bp);
                    break;
                case TerrainGen.GeneratorType.ModelErosion:
                    var modelBaseSettings = settings;
                    modelBaseSettings.amplitude = 1f;
                    baseGenerator = HeightmapGenAPI.createBrownianPerlinGenerator(context, modelBaseSettings);
                    if (baseGenerator == IntPtr.Zero) throw new InvalidOperationException("Failed to create model erosion base generator.");
                    modelErosion.baseGeneratorImpl = baseGenerator;
                    generator = HeightmapGenAPI.createModelErosionGenerator(context, settings, modelErosion);
                    break;
                case TerrainGen.GeneratorType.HydraulicErosion:
                case TerrainGen.GeneratorType.ErosionWithFilter:
                case TerrainGen.GeneratorType.JohansenErosionFilter:
                case TerrainGen.GeneratorType.ErosionRidgeMap:
                    var baseSettings = settings;
                    baseSettings.amplitude = 1f;
                    baseSettings.cacheable = false;
                    baseSettings.requestedLayers = 0;
                    baseGenerator = HeightmapGenAPI.createBrownianPerlinGenerator(context, baseSettings);
                    if (baseGenerator == IntPtr.Zero) throw new InvalidOperationException("Failed to create erosion base generator.");

                    if (type != TerrainGen.GeneratorType.HydraulicErosion)
                    {
                        // Only the final stage scales height. With no droplets, use the filter output directly.
                        bool combined = type == TerrainGen.GeneratorType.ErosionWithFilter;
                        bool runDroplets = combined && erosion.numIterations > 0;
                        if (combined) settings.requestedLayers = 0;
                        filter.baseGeneratorImpl = baseGenerator;
                        filter.outputMode = type == TerrainGen.GeneratorType.ErosionRidgeMap ? 1 : 0;
                        IntPtr filtered = HeightmapGenAPI.createErosionFilterGenerator(context,
                            runDroplets ? baseSettings : settings, filter);
                        if (filtered == IntPtr.Zero) throw new InvalidOperationException("Failed to create Johansen erosion filter.");
                        if (!runDroplets)
                        {
                            generator = filtered;
                            break;
                        }
                        filterGenerator = filtered;
                    }

                    erosion.baseGeneratorImpl = filterGenerator != IntPtr.Zero ? filterGenerator : baseGenerator;
                    generator = HeightmapGenAPI.createHydraulicErosionGenerator(context, settings, erosion);
                    break;
                default:
                    throw new ArgumentOutOfRangeException(nameof(type));
            }
            if (generator == IntPtr.Zero) throw new InvalidOperationException("Failed to create terrain generator.");

            if (useBlender)
            {
                blender.baseGeneratorImpl = generator;
                IntPtr selectedGenerator = generator;
                IntPtr blenderGenerator = HeightmapGenAPI.createBlenderGenerator(context, settings, blender);
                if (blenderGenerator == IntPtr.Zero) throw new InvalidOperationException("Failed to create Blender generator.");
                blenderBaseGenerator = selectedGenerator;
                generator = blenderGenerator;
            }

            int stride = HeightmapGenAPI.getOutputStride(generator);
            uint layerMask = HeightmapGenAPI.getOutputLayerMask(generator);
            if (stride < 1 || stride > 32)
                throw new InvalidOperationException($"Invalid native terrain output stride: {stride}.");
            int values = checked(samples * stride);
            int budgetSlots = (int)Math.Max(1L, BufferBudgetBytes / (2L * sizeof(float) * values));
            window = Math.Min(window, budgetSlots);

            void ReadChunk(int x, int y, float[] data)
            {
                if (preset != null) TerrainPreset.Read(generator, x, y, data);
                else HeightmapGenAPI.getChunk(generator, x, y, data);
            }

            if (!settings.cacheable || workers == 0)
            {
                for (int index = 0; index < count; index++)
                {
                    token.ThrowIfCancellationRequested();
                    int x = index / height + startX;
                    int y = index % height + startY;
                    float[] data = new float[values];
                    ReadChunk(x, y, data);
                    if (settings.cacheable) HeightmapGenAPI.cleanChunkFromCache(generator, x, y);
                    results.Add(new Result(x, y, data, stride, layerMask), token);
                }
                return;
            }

            var pending = new List<int>(window);
            int next = 0;
            while (next < count || pending.Count > 0)
            {
                token.ThrowIfCancellationRequested();
                while (next < count && pending.Count < window)
                {
                    token.ThrowIfCancellationRequested();
                    int index = next++;
                    HeightmapGenAPI.requestChunk(generator, index / height + startX, index % height + startY);
                    pending.Add(index);
                }

                bool received = false;
                for (int i = 0; i < pending.Count; i++)
                {
                    token.ThrowIfCancellationRequested();
                    int index = pending[i];
                    int x = index / height + startX;
                    int y = index % height + startY;
                    if (!HeightmapGenAPI.probeChunk(generator, x, y, null)) continue;
                    float[] data = new float[values];

                    ReadChunk(x, y, data);
                    HeightmapGenAPI.cleanChunkFromCache(generator, x, y);
                    pending.RemoveAt(i);
                    results.Add(new Result(x, y, data, stride, layerMask), token);
                    received = true;
                    break;
                }
                if (!received) token.WaitHandle.WaitOne(1);
            }
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested)
        {
            // Restart discards this run, draining still happens below
        }
        finally
        {
            try
            {
                DestroyPair(generator, blenderBaseGenerator);
            }
            finally
            {
                try
                {
                    DestroyPair(filterGenerator, baseGenerator);
                }
                finally
                {
                    try
                    {
                        if (context != IntPtr.Zero) HeightmapGenAPI.destroyContext(context);
                    }
                    finally
                    {
                        if (token.IsCancellationRequested)
                        {
                            while (results.TryTake(out _)) { }
                        }

                        results.CompleteAdding();
                    }
                }
            }
        }
    }

    // A native generator can still sample its input while outstanding work drains.
    private static void DestroyPair(IntPtr output, IntPtr input)
    {
        try
        {
            if (output != IntPtr.Zero) HeightmapGenAPI.destroyGenerator(output);
        }
        finally
        {
            if (input != IntPtr.Zero) HeightmapGenAPI.destroyGenerator(input);
        }
    }

    public void Dispose()
    {
        if (!Completion.IsCompleted) throw new InvalidOperationException("Wait for native cleanup before disposing a terrain session.");
        results.Dispose();
        cancellation.Dispose();
    }
}

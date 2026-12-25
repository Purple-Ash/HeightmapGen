#if UNITY_EDITOR
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using System.Threading.Tasks;
using UnityEditor;
using UnityEngine;
using static TerrainStudyCapture;
using Stopwatch = System.Diagnostics.Stopwatch;

// Measures native generation time on one thread. No meshes, images or changes to presets.
public static class TerrainTimeCapture
{
    private const string OnnxThreads = "HG_ONNX_THREADS";

    [Serializable]
    private sealed class Environment
    {
        public string cpu = SystemInfo.processorType, os = SystemInfo.operatingSystem, unity = Application.unityVersion;
        public int logicalProcessors = SystemInfo.processorCount, cpuFrequencyMHz = SystemInfo.processorFrequency,
            memoryMB = SystemInfo.systemMemorySize;
        public string power = SystemInfo.batteryStatus.ToString(), startedUtc = DateTime.UtcNow.ToString("o"), finishedUtc;
        public string pluginSha256;
        public int generatorThreads = 1, onnxThreads = 1, plannedRuns, completedRuns;
        public bool batchMode = Application.isBatchMode;
    }

    private sealed class Source
    {
        public TimeCaptureProfile.Entry Entry;
        public TerrainPreset Preset;
        public string GraphHash;
        public int ChunksPerCell;
        public double SecondsPerSourceChunk;

        // An N × N blended window also needs the ring of chunks around it.
        public double SourceChunks(int chunks) =>
            Preset.Window.BlendRadius != 0 ? (chunks + 2.0) * (chunks + 2.0) : (double)chunks * chunks;
    }

    private struct Job
    {
        public Source Source;
        public int Size, Repetition;
        public double SourceChunks => Source.SourceChunks(Size * Source.ChunksPerCell);
    }

    private struct Result
    {
        public double Setup, Generation;
        public string Hash;
    }

    // -executeMethod TerrainTimeCapture.RunBatch -timeProfile Assets/Prefabs/Time-Profile-FarAway.asset
    public static void RunBatch()
    {
        Check(Application.isBatchMode, "Use Tools → Terrain → Time Capture in the Editor.");
        var args = System.Environment.GetCommandLineArgs();
        int index = Array.IndexOf(args, "-timeProfile");
        Check(index >= 0 && index + 1 < args.Length, "Add -timeProfile <asset path>.");
        var profile = AssetDatabase.LoadAssetAtPath<TimeCaptureProfile>(args[index + 1]);
        Check(profile, "Time profile not found: " + args[index + 1]);
        Run(profile, null);
    }

    private static string CheckPlugin()
    {
        byte[] dll = File.ReadAllBytes(Path.Combine(Application.dataPath, "Plugins", "HeightmapGen.dll"));
        string text = Encoding.ASCII.GetString(dll);
        Check(text.IndexOf("VCRUNTIME140D", StringComparison.OrdinalIgnoreCase) < 0,
            "HeightmapGen.dll is a Debug build. Copy the Release DLL to Unity before measuring.");
        Check(text.IndexOf(OnnxThreads, StringComparison.Ordinal) >= 0,
            "HeightmapGen.dll cannot limit the networks to one thread. Rebuild it, close Unity and copy the new Release DLL.");
        return Digest(dll);
    }

    private static string Csv(string s) => "\"" + s.Replace("\"", "\"\"") + "\"";

    // Runs on one worker so the editor can show progress. The native context has no workers of its own.
    private static void Time(Stopwatch timer, Action work, Action poll)
    {
        void Measure()
        {
            timer.Start();
            try { work(); }
            finally { timer.Stop(); }
        }

        poll();
        if (Application.isBatchMode) { Measure(); return; }
        var task = Task.Run(Measure);
        try
        {
            while (!((IAsyncResult)task).AsyncWaitHandle.WaitOne(250)) poll();
        }
        finally
        {
            if (!task.IsCompleted)
                EditorUtility.DisplayProgressBar("Cancelling", "Waiting for the current chunk to finish…", 1);
            task.GetAwaiter().GetResult();
        }
    }

    // A fresh context per run keeps Blender's cached neighbours from leaking into the next measurement.
    private static Result Measure(Source source, int startX, int startZ, int chunksX, int chunksZ,
        Action<int> progress, Action<int, int, double> chunkDone)
    {
        var setup = new Stopwatch();
        var generation = new Stopwatch();
        var ctx = IntPtr.Zero;
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        try
        {
            var output = IntPtr.Zero;
            Time(setup, () => {
                ctx = HeightmapGenAPI.createContext(0);
                Check(ctx != IntPtr.Zero, "Could not create generator context.");
                output = source.Preset.Create(ctx, false);
            }, () => progress(0));
            int n = source.Preset.Window.Resolution, done = 0;
            var pixels = new float[checked(n * n * HeightmapGenAPI.getOutputStride(output))];
            // Same order as Research Capture, so the hash matches its .chunks.f32 file.
            for (int z = startZ; z < startZ + chunksZ; z++)
            for (int x = startX; x < startX + chunksX; x++)
            {
                int cx = x, cz = z, index = done;
                double before = generation.Elapsed.TotalSeconds;
                Time(generation, () => TerrainPreset.Read(output, cx, cz, pixels), () => progress(index));
                chunkDone?.Invoke(x, z, generation.Elapsed.TotalSeconds - before);
                hash.AppendData(Floats(pixels));
                done++;
            }
        }
        finally { if (ctx != IntPtr.Zero) HeightmapGenAPI.destroyContext(ctx); }
        return new Result {
            Setup = setup.Elapsed.TotalSeconds, Generation = generation.Elapsed.TotalSeconds,
            Hash = BitConverter.ToString(hash.GetHashAndReset()).Replace("-", "").ToLowerInvariant()
        };
    }

    private static List<Job> Plan(IEnumerable<Source> sources, int seed)
    {
        var jobs = new List<Job>();
        foreach (var source in sources)
        foreach (int size in source.Entry.Sizes())
            for (int r = 1; r <= source.Entry.repetitions; r++)
                jobs.Add(new Job { Source = source, Size = size, Repetition = r });
        // Random order spreads heating and background load over all presets.
        var random = new System.Random(seed);
        for (int i = jobs.Count - 1; i > 0; i--)
        {
            int j = random.Next(i + 1);
            (jobs[i], jobs[j]) = (jobs[j], jobs[i]);
        }
        return jobs;
    }

    private static string Duration(double seconds)
    {
        var t = TimeSpan.FromSeconds(seconds);
        return t.TotalHours >= 1 ? $"{(int)t.TotalHours} h {t.Minutes} min" : t.TotalMinutes >= 1
            ? $"{t.Minutes} min {t.Seconds} s" : $"{t.Seconds} s";
    }

    private static void Show(string message, double fraction)
    {
        if (!Application.isBatchMode && EditorUtility.DisplayCancelableProgressBar(
                "Time capture", message, (float)fraction)) throw new OperationCanceledException();
    }

    // Rows are flushed after every run, so cancelling keeps everything measured so far.
    internal static void Run(TimeCaptureProfile p, Action<string> folderCreated)
    {
        p.Validate();
        var environment = new Environment { pluginSha256 = CheckPlugin() };
        string previousThreads = System.Environment.GetEnvironmentVariable(OnnxThreads);
        string folder = null;
        void SaveEnvironment() => File.WriteAllText(Path.Combine(folder, "environment.json"),
            JsonUtility.ToJson(environment, true));
        try
        {
            System.Environment.SetEnvironmentVariable(OnnxThreads, "1");
            var sources = p.Selected.Select(entry => {
                var preset = new TerrainPreset(entry.file, Application.streamingAssetsPath);
                return new Source {
                    Entry = entry, Preset = preset, GraphHash = Digest(Encoding.UTF8.GetBytes(preset.Json)),
                    ChunksPerCell = TimeCaptureProfile.ChunksPerCell(preset.Window.Resolution)
                };
            }).ToArray();
            var jobs = Plan(sources, p.orderSeed);

            folder = Path.Combine(p.RootFolder, DateTime.UtcNow.ToString("yyyyMMdd-HHmmss") + "-" +
                Guid.NewGuid().ToString("N").Substring(0, 8));
            Directory.CreateDirectory(folder);
            folderCreated?.Invoke(folder);
            File.WriteAllText(Path.Combine(folder, "profile.json"), EditorJsonUtility.ToJson(p, true));
            environment.plannedRuns = jobs.Count;
            SaveEnvironment();

            // Warm-up chunks are not recorded. They also provide the first estimate of the remaining time.
            if (p.warmupChunks > 0)
                foreach (var source in sources)
                {
                    var warm = Measure(source, 0, 0, p.warmupChunks, 1,
                        i => Show($"Warm-up · {source.Entry.file} · chunk {i + 1}/{p.warmupChunks}", 0), null);
                    double work = source.Preset.Window.BlendRadius != 0 ? 3.0 * (p.warmupChunks + 2) : p.warmupChunks;
                    source.SecondsPerSourceChunk = warm.Generation / work;
                }

            var hashes = new Dictionary<(string, int), string>();
            var encoding = new UTF8Encoding(false);
            using var times = new StreamWriter(Path.Combine(folder, "times.csv"), false, encoding);
            using var chunkTimes = new StreamWriter(Path.Combine(folder, "chunk_times.csv"), false, encoding);
            times.WriteLine("run,started_utc,preset,grid,repetition,setup_seconds,generation_seconds,seconds_per_chunk," +
                "ns_per_sample,chunks_x,chunks_z,chunk_resolution,start_x,start_z,samples,blended,generator_threads," +
                "onnx_threads,cpu,graph_sha256,chunks_sha256");
            chunkTimes.WriteLine("run,preset,grid,repetition,chunk_x,chunk_z,seconds");
            for (int i = 0; i < jobs.Count; i++)
            {
                var job = jobs[i];
                var source = job.Source;
                int run = i + 1, count = job.Size * source.ChunksPerCell;
                int start = TimeCaptureProfile.Start(job.Size, source.ChunksPerCell);
                double left = jobs.Skip(i).Sum(j => j.SourceChunks * j.Source.SecondsPerSourceChunk);
                bool known = jobs.Skip(i).All(j => j.Source.SecondsPerSourceChunk > 0);
                string name = Csv(source.Entry.file), started = DateTime.UtcNow.ToString("o");
                string label = $"Run {run}/{jobs.Count} · {source.Entry.file} · {job.Size}×{job.Size}";
                var clock = Stopwatch.StartNew();
                var chunks = new StringBuilder();
                var result = Measure(source, start, start, count, count, c => Show(
                        $"{label} · chunk {c + 1}/{count * count}" +
                        (known ? $" · about {Duration(Math.Max(0, left - clock.Elapsed.TotalSeconds))} left" : ""),
                        (double)i / jobs.Count),
                    (x, z, seconds) => chunks.AppendLine(FormattableString.Invariant(
                        $"{run},{name},{job.Size},{job.Repetition},{x},{z},{seconds:F7}")));

                int resolution = source.Preset.Window.Resolution;
                long samples = (long)count * count * resolution * resolution;
                times.WriteLine(FormattableString.Invariant($"{run},{started},{name},{job.Size},{job.Repetition},") +
                    FormattableString.Invariant($"{result.Setup:F7},{result.Generation:F7},{result.Generation / ((double)count * count):F7},") +
                    FormattableString.Invariant($"{result.Generation * 1e9 / samples:F3},{count},{count},{resolution},{start},{start},{samples},") +
                    FormattableString.Invariant($"{(source.Preset.Window.BlendRadius != 0 ? 1 : 0)},1,1,{Csv(environment.cpu)},{source.GraphHash},{result.Hash}"));
                times.Flush();
                chunkTimes.Write(chunks);
                chunkTimes.Flush();
                source.SecondsPerSourceChunk = result.Generation / job.SourceChunks;
                environment.completedRuns = run;
                SaveEnvironment();

                var key = (source.Entry.file, job.Size);
                if (!hashes.TryGetValue(key, out string expected)) hashes[key] = result.Hash;
                else if (expected != result.Hash)
                    Debug.LogWarning($"{source.Entry.file} {job.Size}×{job.Size} produced different heights in repetition {job.Repetition}.");
            }
            Debug.Log($"Time capture complete • {jobs.Count} runs in {folder}");
        }
        finally
        {
            System.Environment.SetEnvironmentVariable(OnnxThreads, previousThreads);
            if (folder != null)
            {
                environment.finishedUtc = DateTime.UtcNow.ToString("o");
                SaveEnvironment();
            }
            if (!Application.isBatchMode) EditorUtility.ClearProgressBar();
        }
    }
}
#endif

#if UNITY_EDITOR
using System;
using System.IO;
using System.Text;
using System.Threading.Tasks;
using Stopwatch = System.Diagnostics.Stopwatch;
using UnityEditor;
using UnityEngine;
using static TerrainStudyCapture;

// One immutable recipe per source. Only one native context and mesh are live during generation.
internal sealed class ResearchTerrain
{
    [Serializable] internal sealed class Info
    {
        public string file, graphSha256, heightSha256;
        public int resolution, chunksX, chunksZ, startX, startZ, width, depth, stride;
        public float spacingX, spacingZ, heightUnits, heightScale, maxHeightSeam;
        public double generationSeconds;
        public Vector3 boundsMin, boundsMax;
        public bool ridgeAvailable, ridgeEnabled;
        public int blendRadius, edgeSamplingRadius;
    }

    private readonly TerrainPreset preset;
    private readonly Vector2 footprint;
    public readonly Info Data;
    internal string Graph => preset.Json;

    public ResearchTerrain(string file, Vector2 size, float heightUnits, TerrainPreset.Overrides inputs = null)
    {
        preset = new TerrainPreset(file, Application.streamingAssetsPath, inputs);
        var g = preset.Window;
        int w = checked(g.Width * (g.Resolution - 1) + 1);
        int h = checked(g.Height * (g.Resolution - 1) + 1);
        Check((long)w * h <= 4194304, $"{file} exceeds the 4,194,304 vertex capture limit.");
        footprint = size;
        Data = new Info {
            file = file, graphSha256 = Digest(Encoding.UTF8.GetBytes(preset.Json)),
            resolution = g.Resolution, chunksX = g.Width, chunksZ = g.Height,
            startX = g.StartX, startZ = g.StartY, width = w, depth = h,
            spacingX = size.x / (w - 1), spacingZ = size.y / (h - 1),
            heightUnits = heightUnits, heightScale = heightUnits * ResearchCaptureProfile.WorldScale,
            blendRadius = g.BlendRadius, edgeSamplingRadius = g.SamplingRadius
        };
    }

    // Compile every selected graph before the first image, including native ONNX shape checks.
    public void Preflight()
    {
        var ctx = HeightmapGenAPI.createContext(0);
        Check(ctx != IntPtr.Zero, "Could not create generator context.");
        try
        {
            var output = preset.Create(ctx, false);
            Data.stride = HeightmapGenAPI.getOutputStride(output);
            Data.ridgeAvailable = (HeightmapGenAPI.getOutputLayerMask(output) & HeightmapGenAPI.RidgeMapLayer) != 0;
            Check(Data.stride == (Data.ridgeAvailable ? 2 : 1), "Unsupported terrain layers.");
        }
        catch (Exception ex) { throw new InvalidDataException(Data.file + " — " + ex.Message, ex); }
        finally { HeightmapGenAPI.destroyContext(ctx); }
    }

    // A Blender request can evaluate nine hydraulic maps. Keep pumping the progress
    // dialog and never release the native context while a read is in flight.
    private static void Read(IntPtr output, int x, int z, float[] pixels, Stopwatch generation, Action poll)
    {
        // Reads are serial. Start inside the worker so scheduling and progress polling
        // cannot add time between chunks. The native call includes downstream tile dependencies.
        void GenerateChunk()
        {
            generation.Start();
            try { TerrainPreset.Read(output, x, z, pixels); }
            finally { generation.Stop(); }
        }

        poll();
        if (Application.isBatchMode)
        {
            GenerateChunk();
            return;
        }
        var read = Task.Run(GenerateChunk);
        try
        {
            while (!((IAsyncResult)read).AsyncWaitHandle.WaitOne(150)) poll();
        }
        finally
        {
            if (!read.IsCompleted)
                EditorUtility.DisplayProgressBar("Cancelling", "Waiting for the current native chunk to finish…", 1);
            read.GetAwaiter().GetResult();
        }
    }

    public void Build(Mesh mesh, bool ridges, string archive, Action<int, int> progress)
    {
        var d = Data;
        int n = d.resolution, side = n - 1;
        d.ridgeEnabled = ridges && d.ridgeAvailable;
        var heights = new float[d.width * d.depth];
        var uv = new Vector2[heights.Length];
        var ridge = new Vector2[heights.Length];
        var pixels = new float[n * n * d.stride];
        string stem = archive == null ? null : Path.Combine(archive, Path.GetFileNameWithoutExtension(d.file));
        if (stem != null) File.WriteAllText(stem + ".json", preset.Json);
        using var chunks = stem == null ? null : File.Create(stem + ".chunks.f32");
        var generation = new Stopwatch();
        var ctx = HeightmapGenAPI.createContext(0);
        Check(ctx != IntPtr.Zero, "Could not create generator context.");
        try
        {
            var output = preset.Create(ctx, false);
            for (int z = 0; z < d.chunksZ; z++)
            for (int x = 0; x < d.chunksX; x++)
            {
                int index = z * d.chunksX + x;
                Read(output, d.startX + x, d.startZ + z, pixels, generation, () => progress(index, d.chunksX * d.chunksZ));
                if (chunks != null) chunks.Write(Floats(pixels), 0, pixels.Length * sizeof(float));
                for (int i = 0; i < n; i++)
                for (int j = 0; j < n; j++)
                {
                    int src = (i * n + j) * d.stride;
                    int col = x * side + i, row = z * side + j;
                    int dst = row * d.width + col;
                    float value = pixels[src], r = d.ridgeAvailable ? pixels[src + 1] : 0;
                    if (!float.IsFinite(value * d.heightScale) || !float.IsFinite(r))
                        throw new InvalidDataException($"Non-finite terrain at {d.file} ({col}, {row}).");
                    // First tile in Z-major, then X order owns the border. No hidden blending.
                    if ((x > 0 && i == 0) || (z > 0 && j == 0))
                    {
                        d.maxHeightSeam = Mathf.Max(d.maxHeightSeam, Mathf.Abs(value - heights[dst]));
                        continue;
                    }
                    heights[dst] = value;
                    uv[dst] = new Vector2((float)col / (d.width - 1), (float)row / (d.depth - 1));
                    if (d.ridgeEnabled) ridge[dst] = new Vector2(r, 0);
                }
            }
        }
        finally { HeightmapGenAPI.destroyContext(ctx); }

        d.generationSeconds = generation.Elapsed.TotalSeconds;
        var raw = Floats(heights);
        d.heightSha256 = Digest(raw);
        if (stem != null) File.WriteAllBytes(stem + ".f32", raw);
        SetGeometry(mesh, heights, d.width, d.spacingX, d.spacingZ, d.heightScale);
        mesh.uv = uv;
        mesh.uv2 = ridge;
        d.boundsMin = mesh.bounds.min;
        d.boundsMax = mesh.bounds.max;
        var size = mesh.bounds.size;
        Check(Mathf.Approximately(size.x, footprint.x) && Mathf.Approximately(size.z, footprint.y) &&
              mesh.bounds.center.x == 0 && mesh.bounds.center.z == 0, d.file + " has incorrect world bounds.");
        if (d.maxHeightSeam > 1e-6f)
            Debug.LogWarning($"{d.file} maximum raw height seam {d.maxHeightSeam:G5}. Check the preview.");
    }
}
#endif

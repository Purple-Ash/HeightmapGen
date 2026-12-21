#if UNITY_EDITOR
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using static TerrainStudyCapture;
using Object = UnityEngine.Object;

public static class TerrainResearchCapture
{
    [Serializable] private sealed class Cameras
    {
        public ResearchCaptureProfile.Pose[] poses;
    }

    [Serializable] private sealed class AssetInfo
    {
        public string name, path, hash;
    }

    [Serializable] private sealed class Metadata
    {
        public string unity = Application.unityVersion, gpu = SystemInfo.graphicsDeviceName,
            driver = SystemInfo.graphicsDeviceVersion, colorSpace = QualitySettings.activeColorSpace.ToString(),
            quality = QualitySettings.names[QualitySettings.GetQualityLevel()];
        public int imageCount;
        public Vector2 footprint;
        public string pluginSha256;
        public AssetInfo[] visualizations, models;
        public ResearchTerrain.Info[] sources;
    }

    // Batch entry points only open SampleScene in a dedicated editor process.
    public static void RenderDefault() => Batch(false);
    public static void RenderPilot() => Batch(true);

    private static void Batch(bool pilot)
    {
        Check(Application.isBatchMode, "Use Tools → Terrain → Research Capture in the Editor.");
        EditorSceneManager.OpenScene("Assets/Scenes/SampleScene.unity");
        var p = ResearchCaptureProfile.Defaults();
        try
        {
            if (pilot) { p.positions = 1; p.width = 640; p.height = 360; }
            Run(p);
        }
        finally { Object.DestroyImmediate(p); }
    }

    private static string Csv(string s) => "\"" + s.Replace("\"", "\"\"") + "\"";

    internal static StreamWriter OpenGenerationReport(string archive)
    {
        var report = new StreamWriter(Path.Combine(archive, "generation_times.csv"), false, new UTF8Encoding(false));
        report.WriteLine("generator,generation_seconds,chunks_x,chunks_z,chunk_resolution,samples_x,samples_z,graph_sha256,height_sha256");
        return report;
    }

    internal static void RecordGeneration(StreamWriter report, ResearchTerrain.Info d)
    {
        report.WriteLine(FormattableString.Invariant(
            $"{Csv(d.file)},{d.generationSeconds:F7},{d.chunksX},{d.chunksZ},{d.resolution},{d.width},{d.depth},{d.graphSha256},{d.heightSha256}"));
        report.Flush();
    }

    private static string Label(string s) =>
        new string(s.Select(c => char.IsLetterOrDigit(c) || c == '-' ? c : '_').ToArray());

    internal static string ImageStem(string file, string visualization)
    {
        string method = Path.GetFileNameWithoutExtension(file);
        if (method.EndsWith(".terrain", StringComparison.OrdinalIgnoreCase))
            method = method.Substring(0, method.Length - ".terrain".Length);
        // The numeric prefix sorts the preset menu. Only the camera number belongs in the image name.
        int dash = method.IndexOf('-');
        if (dash > 0 && dash + 1 < method.Length && method.Take(dash).All(char.IsDigit))
            method = method.Substring(dash + 1);
        return Label(method) + "-" + Label(visualization);
    }

    private static void CheckNames(ResearchCaptureProfile p)
    {
        var stems = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (string file in p.generators)
        foreach (var style in p.visualizations)
        {
            string stem = ImageStem(file, style.DisplayName);
            Check(stems.Add(stem), $"Duplicate image name {stem}-01.png. Rename a preset or visualization, or disable descriptive filenames.");
        }
    }

    private static void Progress(string message, float fraction)
    {
        if (!Application.isBatchMode && EditorUtility.DisplayCancelableProgressBar(
                "Research capture", message, fraction)) throw new OperationCanceledException();
    }

    private static void Snapshot(ResearchCaptureProfile p, ResearchCaptureProfile.Pose[] poses,
        ResearchTerrain[] terrains, Metadata metadata, string archive)
    {
        File.WriteAllText(Path.Combine(archive, "profile.json"), EditorJsonUtility.ToJson(p, true));
        File.WriteAllText(Path.Combine(archive, "cameras.json"), JsonUtility.ToJson(new Cameras { poses = poses }, true));
        metadata.pluginSha256 = Digest(File.ReadAllBytes(Path.Combine(Application.dataPath, "Plugins", "HeightmapGen.dll")));
        metadata.visualizations = p.visualizations.Select(v => {
            var path = AssetDatabase.GetAssetPath(v);
            return new AssetInfo { name = v.DisplayName, path = path, hash = AssetDatabase.GetAssetDependencyHash(path).ToString() };
        }).ToArray();
        metadata.models = Directory.GetFiles(Application.streamingAssetsPath, "*.onnx")
            .Where(file => terrains.Any(t => t.Graph.IndexOf(Path.GetFileName(file), StringComparison.OrdinalIgnoreCase) >= 0))
            .Select(file => new AssetInfo { name = Path.GetFileName(file), path = "StreamingAssets/" + Path.GetFileName(file),
                hash = Digest(File.ReadAllBytes(file)) }).ToArray();
    }

    // Preview uses the exact same camera, geometry and material path, without writing a run.
    internal static string Run(ResearchCaptureProfile p, Action<int, byte[], ResearchTerrain.Info> preview = null)
    {
        p.Validate();
        if (p.descriptiveNames && preview == null) CheckNames(p);
        var poses = p.CameraPoses();
        var size = p.Footprint();
        var terrains = p.generators.Select(file => new ResearchTerrain(file, size, p.HeightUnitsFor(file), p.inputs)).ToArray();
        var material = AssetDatabase.LoadAssetAtPath<Material>("Assets/Materials/GroundVisualisation.mat");
        Check(material && material.shader.isSupported, "Missing default terrain material.");
        int total = p.Count, done = 0;
        string folder = null, archive = null, images = null;
        bool asyncCompilation = ShaderUtil.allowAsyncCompilation;
        try
        {
            ShaderUtil.allowAsyncCompilation = false;
            foreach (var terrain in terrains)
            {
                Progress("Validating " + terrain.Data.file, 0);
                terrain.Preflight();
            }
            using var view = new View(p.width, p.height, p.fieldOfView, p.sunPitch, p.sunYaw, p.sunIntensity);
            view.Renderer.sharedMaterial = material;
            view.Camera.farClipPlane = Mathf.Max(1000, p.distance + size.magnitude * 2);
            var meta = new Metadata { footprint = size, imageCount = total, sources = terrains.Select(t => t.Data).ToArray() };
            if (preview == null)
            {
                folder = Path.Combine(p.RootFolder, DateTime.UtcNow.ToString("yyyyMMdd-HHmmss") + "-" +
                    Guid.NewGuid().ToString("N").Substring(0, 8));
                archive = Directory.CreateDirectory(Path.Combine(folder, "private")).FullName;
                images = Directory.CreateDirectory(Path.Combine(folder, "incomplete")).FullName;
                Snapshot(p, poses, terrains, meta, archive);
            }
            using var csv = archive == null ? null : new StreamWriter(Path.Combine(archive, "mapping.csv"), false, new UTF8Encoding(false));
            using var timings = archive == null ? null : OpenGenerationReport(archive);
            csv?.WriteLine("file,generator,visualization,pose,elevation,azimuth,camera_seed,spacing_x,spacing_z,height_scale,height_sha256,png_sha256,height_units");
            foreach (var terrain in terrains)
            {
                var d = terrain.Data;
                Debug.Log($"Research capture • {d.file} • {d.width} × {d.depth} • {size.x} × {size.y} world units • {d.heightUnits} height units");
                terrain.Build(view.Mesh, p.useRidges, archive, (i, n) =>
                    Progress($"{d.file} · chunk {i + 1}/{n}", (done + (float)i / n) / total));
                if (timings != null) RecordGeneration(timings, d);
                var context = new TerrainVisualizationContext(view.Mesh, view.Renderer, view.Renderer.transform,
                    d.heightScale, d.ridgeEnabled);
                foreach (var style in p.visualizations)
                {
                    string stem = ImageStem(d.file, style.DisplayName);
                    try
                    {
                        Progress($"{d.file} · {style.DisplayName}", (done + 1f) / total);
                        style.Apply(context);
                        var applied = view.Renderer.sharedMaterial;
                        Check(applied && applied.shader.isSupported && !ShaderUtil.ShaderHasError(applied.shader),
                            "Missing or unsupported shader for " + style.DisplayName);
                        for (int i = 0; i < poses.Length; i++)
                        {
                            var pose = poses[i];
                            Progress($"{done + 1}/{total} · {d.file} · {style.DisplayName} · camera {i + 1}", (done + 1f) / total);
                            view.Camera.transform.SetPositionAndRotation(pose.position, pose.rotation);
                            byte[] png = view.RenderPng();
                            done++;
                            if (preview != null) { preview(i, png, d); continue; }
                            string name = p.descriptiveNames ? $"{stem}-{i + 1:D2}.png" : Guid.NewGuid().ToString("N") + ".png";
                            using (var output = new FileStream(Path.Combine(images, name), FileMode.CreateNew))
                                output.Write(png, 0, png.Length);
                            csv.WriteLine(FormattableString.Invariant(
                                $"{name},{Csv(d.file)},{Csv(style.DisplayName)},{i + 1},{pose.elevation:R},{pose.azimuth:R},{p.cameraSeed},{d.spacingX:R},{d.spacingZ:R},{d.heightScale:R},{d.heightSha256},{Digest(png)},{d.heightUnits:R}"));
                        }
                    }
                    finally
                    {
                        try { style.Release(context); }
                        finally { context.Reset(); }
                    }
                }
                csv?.Flush();
                if (archive != null)
                    File.WriteAllText(Path.Combine(archive, "metadata.json"), JsonUtility.ToJson(meta, true));
            }
            Check(done == total, "Image count mismatch.");
            if (preview == null)
            {
                Directory.Move(images, Path.Combine(folder, "images"));
                Debug.Log($"Research capture complete • {done} PNGs in {folder}");
            }
            return folder;
        }
        finally
        {
            ShaderUtil.allowAsyncCompilation = asyncCompilation;
            if (!Application.isBatchMode) EditorUtility.ClearProgressBar();
        }
    }
}
#endif

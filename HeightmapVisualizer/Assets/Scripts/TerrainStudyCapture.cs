#if UNITY_EDITOR
using System;
using System.Collections.Generic;
using System.IO;
using System.Security.Cryptography;
using System.Text;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using UnityEngine.SceneManagement;
using Object = UnityEngine.Object;

// Kept in the same assembly as TerrainPreset so all three consumers use the
// same loader. The editor-only capture path never edits the user's scene.
public static class TerrainStudyCapture
{
    [Serializable]
    private sealed class Profile
    {
        public string[] presets = Array.Empty<string>();
        public int width = 1920, height = 1080, contextChunks = 0;
        public float spacing = 1, heightUnits = 55, pitch = 38, yaw = 30, distance = 75;
        public float targetHeight = 23, fieldOfView = 36, sunPitch = 36, sunYaw = 125, sunIntensity = 1.45f;
        public float hazeDensity = 0.0014f, brightness = 0.91f;
    }

    internal static string Digest(byte[] bytes)
    {
        using var sha = SHA256.Create();
        return BitConverter.ToString(sha.ComputeHash(bytes)).Replace("-", "").ToLowerInvariant();
    }

    internal static byte[] Floats(float[] data)
    {
        var bytes = new byte[checked(data.Length * sizeof(float))];
        Buffer.BlockCopy(data, 0, bytes, 0, bytes.Length);
        return bytes;
    }

    private static GameObject InScene(Scene scene, string name)
    {
        var obj = new GameObject(name) { hideFlags = HideFlags.HideAndDontSave };
        SceneManager.MoveGameObjectToScene(obj, scene);
        return obj;
    }

    internal static void Check(bool valid, string message)
    {
        if (!valid) throw new InvalidDataException(message);
    }

    private static TerrainPreset.Grid Expand(TerrainPreset.Grid grid, int margin)
    {
        Check(margin >= 0 && margin <= 128, "Invalid contextChunks");
        grid.Width += margin * 2;
        grid.Height += margin * 2;
        grid.StartX -= margin;
        grid.StartY -= margin;
        return grid;
    }

    private static float[] Stitch(TerrainPreset preset, int margin)
    {
        var grid = Expand(preset.Window, margin);
        int n = grid.Resolution, side = n - 1, w = grid.Width * side + 1;
        var heights = new float[checked(w * (grid.Height * side + 1))];
        var context = HeightmapGenAPI.createContext(0);
        Check(context != IntPtr.Zero, "Could not create generator context");
        try
        {
            var output = preset.Create(context, false);
            int stride = HeightmapGenAPI.getOutputStride(output);
            Check(stride == 1 || stride == 2, "Unexpected terrain layers");
            var pixels = new float[checked(n * n * stride)];
            for (int y = 0; y < grid.Height; y++)
            for (int x = 0; x < grid.Width; x++)
            {
                TerrainPreset.Read(output, grid.StartX + x, grid.StartY + y, pixels);
                for (int i = 0; i < n; i++)
                for (int j = 0; j < n; j++)
                {
                    int dst = (y * side + j) * w + x * side + i;
                    float value = pixels[(i * n + j) * stride];
                    if ((x > 0 && i == 0) || (y > 0 && j == 0))
                    {
                        if (Math.Abs(heights[dst] - value) > 1e-6f)
                            throw new InvalidDataException($"Height seam at chunk ({x}, {y}). Check the blending policy.");
                    }
                    else heights[dst] = value;
                }
            }
        }
        finally { HeightmapGenAPI.destroyContext(context); }
        return heights;
    }

    internal static void SetGeometry(Mesh mesh, float[] heights, int w, float spacingX, float spacingZ, float heightUnits)
    {
        int h = heights.Length / w;
        var positions = new Vector3[heights.Length];
        var triangles = new int[6 * (w - 1) * (h - 1)];
        int t = 0;
        for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
        {
            int v = y * w + x;
            positions[v] = new Vector3((x - (w - 1) * 0.5f) * spacingX, heights[v] * heightUnits,
                                       (y - (h - 1) * 0.5f) * spacingZ);
            if (x + 1 >= w || y + 1 >= h) continue;
            triangles[t++] = v;
            triangles[t++] = v + w;
            triangles[t++] = v + 1;
            triangles[t++] = v + 1;
            triangles[t++] = v + w;
            triangles[t++] = v + w + 1;
        }
        mesh.Clear();
        mesh.vertices = positions;
        mesh.triangles = triangles;
        mesh.RecalculateNormals();
    }

    private static void SetSurface(Mesh mesh, float[] heights, int w, Profile p)
    {
        SetGeometry(mesh, heights, w, p.spacing, p.spacing, p.heightUnits);
        var positions = mesh.vertices;
        var normals = mesh.normals;
        var colors = new Color[positions.Length];
        for (int v = 0; v < positions.Length; v++)
        {
            float altitude = positions[v].y;
            float rock = Mathf.SmoothStep(0, 1, Mathf.InverseLerp(0.10f, 0.44f, 1 - normals[v].y));
            var ground = Color.Lerp(new Color(0.115f, 0.156f, 0.078f), new Color(0.42f, 0.32f, 0.16f),
                Mathf.InverseLerp(12, 35, altitude));
            colors[v] = Color.Lerp(ground, new Color(0.34f, 0.31f, 0.27f), rock);
        }
        mesh.colors = colors;
    }

    // Both batch modes render through the same off-screen URP camera.
    internal sealed class View : IDisposable
    {
        private readonly Scene scene = EditorSceneManager.NewPreviewScene();
        private readonly RenderTexture target;
        private readonly Texture2D readback;
        private readonly UniversalRenderPipeline.SingleCameraRequest request;
        public readonly Mesh Mesh;
        public readonly MeshRenderer Renderer;
        public readonly Camera Camera;

        public View(int width, int height, float fov, float sunPitch, float sunYaw, float sunIntensity)
        {
            try
            {
                target = new RenderTexture(width, height, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
                readback = new Texture2D(width, height, TextureFormat.RGB24, false);
                Mesh = new Mesh { indexFormat = IndexFormat.UInt32 };
                Camera = InScene(scene, "Study camera").AddComponent<Camera>();
                Camera.enabled = false;
                Camera.scene = scene;
                Camera.allowHDR = Camera.allowMSAA = Camera.allowDynamicResolution = false;
                Camera.clearFlags = CameraClearFlags.SolidColor;
                Camera.backgroundColor = new Color(0.62f, 0.74f, 0.85f);
                Camera.fieldOfView = fov;
                Camera.aspect = (float)width / height;
                var sun = InScene(scene, "Sun").AddComponent<Light>();
                sun.type = LightType.Directional;
                sun.shadows = LightShadows.Soft;
                sun.intensity = sunIntensity;
                sun.transform.rotation = Quaternion.Euler(sunPitch, sunYaw, 0);
                var terrain = InScene(scene, "Terrain");
                terrain.AddComponent<MeshFilter>().sharedMesh = Mesh;
                Renderer = terrain.AddComponent<MeshRenderer>();
                request = new UniversalRenderPipeline.SingleCameraRequest { destination = target };
                Check(RenderPipeline.SupportsRenderRequest(Camera, request), "Select the PC URP renderer for study capture");
            }
            catch { Dispose(); throw; }
        }

        public byte[] RenderPng()
        {
            var previous = RenderTexture.active;
            try
            {
                for (int pass = 0; pass < 2; pass++) RenderPipeline.SubmitRenderRequest(Camera, request);
                RenderTexture.active = target;
                readback.ReadPixels(new Rect(0, 0, target.width, target.height), 0, 0, false);
            }
            finally { RenderTexture.active = previous; }
            var pixels = readback.GetPixels32();
            for (int pixel = 1; pixel < pixels.Length; pixel += 101)
                if (!pixels[pixel].Equals(pixels[0])) return readback.EncodeToPNG();
            throw new InvalidDataException("Empty study view. Check camera and shader.");
        }

        public void Dispose()
        {
            EditorSceneManager.ClosePreviewScene(scene);
            Object.DestroyImmediate(Mesh);
            Object.DestroyImmediate(readback);
            Object.DestroyImmediate(target);
        }
    }

    [MenuItem("Tools/Terrain/Render study batch")]
    public static void Render()
    {
        Check(!EditorApplication.isPlayingOrWillChangePlaymode, "Stop Play Mode before capture");
        string assets = Application.streamingAssetsPath;
        string config = File.ReadAllText(Path.Combine(assets, "TerrainStudy.json"));
        var p = JsonUtility.FromJson<Profile>(config);
        Check(p?.presets != null && p.presets.Length > 0 && p.width > 0 && p.height > 0 &&
              p.width <= 8192 && p.height <= 8192 && p.fieldOfView > 0 && p.fieldOfView < 179 &&
              p.spacing > 0 && p.distance > 0 && p.heightUnits > 0, "Invalid TerrainStudy.json profile");
        var presets = Array.ConvertAll(p.presets, file => new TerrainPreset(file, assets));
        var grid = Expand(presets[0].Window, p.contextChunks);
        int w = grid.Width * (grid.Resolution - 1) + 1;
        Check((long)w * (grid.Height * (grid.Resolution - 1) + 1) <= 4194304,
            "Study mesh exceeds 4,194,304 samples. Reduce the common window.");
        foreach (var preset in presets)
        {
            var g = Expand(preset.Window, p.contextChunks);
            Check(g.BlendRadius >= 0, "A study graph must use consistent Blender settings on all blended branches.");
            Check(g.Resolution == grid.Resolution && g.Width == grid.Width && g.Height == grid.Height &&
                  g.BlendRadius == grid.BlendRadius && g.SamplingRadius == grid.SamplingRadius,
                  "All study presets must use the same grid dimensions, resolution and blending.");
        }
        const string materialPath = "Assets/Materials/TerrainAtmosphere.mat";
        var source = AssetDatabase.LoadAssetAtPath<Material>(materialPath);
        Check(source && source.shader.isSupported, "TerrainAtmosphere is unavailable");
        string folder = Path.GetFullPath(Path.Combine(Application.dataPath, "..", "StudyCaptures",
            DateTime.UtcNow.ToString("yyyyMMdd-HHmmss") + "-" + Guid.NewGuid().ToString("N").Substring(0, 6)));
        string archive = Path.Combine(folder, "private");
        Directory.CreateDirectory(archive);
        File.WriteAllText(Path.Combine(archive, "TerrainStudy.json"), config);
        var report = new StringBuilder("id,index,graph_sha256,height_sha256,png_sha256\n");
        var unique = new HashSet<string>();
        using var view = new View(p.width, p.height, p.fieldOfView, p.sunPitch, p.sunYaw, p.sunIntensity);
        try
        {
            var camera = view.Camera;
            camera.transform.rotation = Quaternion.Euler(p.pitch, p.yaw, 0);
            camera.transform.position = Vector3.up * p.targetHeight - camera.transform.forward * p.distance;
            var renderer = view.Renderer;
            renderer.sharedMaterial = source;
            var properties = new MaterialPropertyBlock();
            properties.SetFloat("_DistanceFogDensity", p.hazeDensity);
            properties.SetFloat("_GroundFogOpacity", 0.08f);
            properties.SetFloat("_Saturation", 1.05f);
            properties.SetFloat("_Brightness", p.brightness);
            renderer.SetPropertyBlock(properties);
            File.WriteAllLines(Path.Combine(archive, "renderer.txt"), new[] {
                Application.unityVersion, SystemInfo.graphicsDeviceName, SystemInfo.graphicsDeviceVersion,
                QualitySettings.names[QualitySettings.GetQualityLevel()], QualitySettings.activeColorSpace.ToString(),
                AssetDatabase.GetAssetDependencyHash(materialPath).ToString(),
                Digest(File.ReadAllBytes(Path.Combine(Application.dataPath, "Plugins", "HeightmapGen.dll")))
            });
            for (int i = 0; i < presets.Length; i++)
            {
                if (!Application.isBatchMode && EditorUtility.DisplayCancelableProgressBar("Generating study images",
                    p.presets[i], (float)i / presets.Length)) throw new OperationCanceledException();
                string id = Guid.NewGuid().ToString("N").Substring(0, 12);
                float[] heights = Stitch(presets[i], p.contextChunks);
                byte[] raw = Floats(heights);
                string hash = Digest(raw);
                Check(unique.Add(hash), "Duplicate height field for " + p.presets[i]);
                SetSurface(view.Mesh, heights, w, p);
                byte[] png = view.RenderPng();
                byte[] json = Encoding.UTF8.GetBytes(presets[i].Json);
                File.WriteAllBytes(Path.Combine(archive, id + ".json"), json);
                File.WriteAllBytes(Path.Combine(archive, id + ".f32"), raw);
                File.WriteAllBytes(Path.Combine(archive, id + ".png"), png);
                report.AppendLine($"{id},{i},{Digest(json)},{hash},{Digest(png)}");
            }
            File.WriteAllText(Path.Combine(archive, "mapping.csv"), report.ToString());
            string images = Path.Combine(folder, "images");
            Directory.CreateDirectory(images);
            foreach (var file in Directory.GetFiles(archive, "*.png"))
                File.Move(file, Path.Combine(images, Path.GetFileName(file)));
            Debug.Log("Terrain study images saved to " + images);
        }
        finally
        {
            if (!Application.isBatchMode) EditorUtility.ClearProgressBar();
        }
    }
}
#endif

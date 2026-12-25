#if UNITY_EDITOR
using System;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using System.Threading.Tasks;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using UnityEngine.SceneManagement;
using Object = UnityEngine.Object;
using Stopwatch = System.Diagnostics.Stopwatch;

// Shared by Research Capture and Time Capture. Rendering uses a separate
// preview scene and never edits the user's scene.
public static class CaptureUtilities
{
    internal static string Hex(byte[] bytes) => BitConverter.ToString(bytes).Replace("-", "").ToLowerInvariant();

    internal static string Digest(byte[] bytes)
    {
        using var sha = SHA256.Create();
        return Hex(sha.ComputeHash(bytes));
    }

    internal static string Digest(string text) => Digest(Encoding.UTF8.GetBytes(text));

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

    internal static string[] PresetFiles()
    {
        string path = Path.Combine(Application.streamingAssetsPath, "Presets");
        return Directory.Exists(path) ? Directory.GetFiles(path, "*.json").Select(Path.GetFileName)
            .OrderBy(f => f, StringComparer.OrdinalIgnoreCase).ToArray() : Array.Empty<string>();
    }

    // Relative output folders start at the Unity project root.
    internal static string ProjectPath(string folder) => Path.GetFullPath(Path.Combine(Application.dataPath, "..", folder));

    internal static string CreateRunFolder(string root) => Directory.CreateDirectory(Path.Combine(root,
        DateTime.UtcNow.ToString("yyyyMMdd-HHmmss") + "-" + Guid.NewGuid().ToString("N").Substring(0, 8))).FullName;

    internal static string Csv(string s) => "\"" + s.Replace("\"", "\"\"") + "\"";

    internal static StreamWriter CreateCsv(string folder, string name, string header)
    {
        var file = new StreamWriter(Path.Combine(folder, name), false, new UTF8Encoding(false));
        file.WriteLine(header);
        return file;
    }

    internal static void ShowProgress(string title, string message, double fraction)
    {
        if (!Application.isBatchMode && EditorUtility.DisplayCancelableProgressBar(title, message, (float)fraction))
            throw new OperationCanceledException();
    }

    // Runs native work on one worker so the editor can show progress. The timer starts inside
    // the worker, so scheduling and polling are not measured. Never returns while work is running,
    // because the caller may release the native context.
    internal static void RunTimed(Stopwatch timer, Action work, Action poll)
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

    // Takes ownership of the copy. Returns null if another kind of asset is in the way.
    internal static T SaveProfile<T>(T copy, string path, string kind) where T : ScriptableObject
    {
        var existing = AssetDatabase.LoadMainAssetAtPath(path);
        var asset = existing as T;
        if (!existing)
        {
            AssetDatabase.CreateAsset(copy, path);
            asset = copy;
        }
        else
        {
            if (asset)
            {
                Undo.RecordObject(asset, $"Update {kind} profile");
                EditorUtility.CopySerialized(copy, asset);
                asset.name = Path.GetFileNameWithoutExtension(path);
                EditorUtility.SetDirty(asset);
            }
            Object.DestroyImmediate(copy);
        }
        if (asset) AssetDatabase.SaveAssetIfDirty(asset);
        return asset;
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

    // Off-screen URP camera used by Research Capture.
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
}
#endif

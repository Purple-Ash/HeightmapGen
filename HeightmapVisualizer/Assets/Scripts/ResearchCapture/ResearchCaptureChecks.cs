#if UNITY_EDITOR
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using static CaptureUtilities;
using Object = UnityEngine.Object;

// Run with -batchmode -quit -executeMethod ResearchCaptureChecks.Run and graphics enabled.
// tools/verify_terrain.py covers the generated heights.
internal static class ResearchCaptureChecks
{
    public static void Run()
    {
        Check(Application.isBatchMode, "Checks require an isolated batch editor.");
        var scene = EditorSceneManager.OpenScene("Assets/Scenes/SampleScene.unity");
        var p = ResearchCaptureProfile.Defaults();
        Check(p.Count == 196, "Expected seven default sources, seven visualizations and four cameras.");
        Check(TerrainResearchCapture.ImageStem("01-erosion.json", "Erosion Landscape") == "erosion-Erosion_Landscape" &&
              TerrainResearchCapture.ImageStem("base.terrain.json", "Slopes") == "base-Slopes", "Unexpected image name.");
        CheckCameras(Reload(p));
        CheckHeights(Reload(p));
        foreach (string file in p.generators)
        {
            var d = new ResearchTerrain(file, p.Footprint(), p.HeightUnitsFor(file)).Data;
            Check(new Vector2(d.spacingX * (d.width - 1), d.spacingZ * (d.depth - 1)).Equals(p.Footprint()) &&
                  d.startX == -d.chunksX / 4 && d.startZ == -d.chunksZ / 4, "Sources cover different areas: " + file);
        }
        foreach (string guid in AssetDatabase.FindAssets("t:ResearchCaptureProfile"))
            CheckSeeds(AssetDatabase.LoadAssetAtPath<ResearchCaptureProfile>(AssetDatabase.GUIDToAssetPath(guid)));
        CheckRendering(Reload(p));
        Check(!scene.isDirty, "Research preview dirtied SampleScene.");
        Debug.Log("PASS research capture • cameras, heights, dimensions, seeds and repeatable rendering");
    }

    private static ResearchCaptureProfile Reload(ResearchCaptureProfile p)
    {
        var copy = ScriptableObject.CreateInstance<ResearchCaptureProfile>();
        EditorJsonUtility.FromJsonOverwrite(EditorJsonUtility.ToJson(p), copy);
        return copy;
    }

    private static void Rejects(Action action, string message)
    {
        try { action(); }
        catch (InvalidDataException) { return; }
        throw new Exception(message);
    }

    private static void CheckCameras(ResearchCaptureProfile p)
    {
        var classic = p.CameraPoses();
        Check(classic.SequenceEqual(Reload(p).CameraPoses()), "Saving a profile changed its cameras.");
        Check(classic.All(c => c.elevation >= p.elevation.x && c.elevation <= p.elevation.y), "Camera outside its range.");
        p.cameraMode = ResearchCaptureProfile.CameraMode.RightAngles;
        var views = p.CameraPoses();
        Check(views.Select(v => v.azimuth).SequenceEqual(new[] { 0f, 90f, 180f, 270f }) &&
              views.Select(v => v.elevation).SequenceEqual(classic.Select(c => c.elevation)),
            "Right Angles must turn by 90° and keep the seeded elevations.");
        foreach (var v in classic.Concat(views))
            Check(Vector3.Distance(v.position + v.rotation * Vector3.forward * p.distance, Vector3.up * p.targetHeight) < 1e-4f,
                "Camera misses the common target.");
        p.cameraSeed++;
        Check(!views.SequenceEqual(p.CameraPoses()), "Camera seed has no effect.");
        p.elevation = new Vector2(70, 5);
        Rejects(() => p.CameraPoses(), "Invalid camera range accepted.");
    }

    private static void CheckHeights(ResearchCaptureProfile p)
    {
        string first = p.generators[0], second = p.generators[1];
        p.SetHeightUnits(first, 32.5f);
        p.heightUnits = 50;
        p = Reload(p);
        Check(p.HeightUnitsFor(first) == 32.5f && p.HeightUnitsFor(second) == 50, "Generator heights changed after saving.");
        p.SetHeightUnits(first, null);
        Check(p.HeightUnitsFor(first) == 50, "Reset did not restore the default height.");
        p.SetHeightUnits(second, 0);
        Rejects(p.Validate, "Invalid height accepted.");
    }

    private static void CheckSeeds(ResearchCaptureProfile asset)
    {
        var p = Object.Instantiate(asset);
        foreach (string file in p.generators)
        {
            var seed = TerrainPreset.Inputs(file, Application.streamingAssetsPath).Single(i => i.Name == "Seed");
            string Graph() => new TerrainPreset(file, Application.streamingAssetsPath, Reload(p).inputs).Json;
            p.inputs.Set(file, seed, "9007199254740993");
            Check(Graph().Contains("9007199254740993"), $"{asset.name} lost a 64-bit seed for {file}.");
            p.inputs.Set(file, seed, null);
            Check(!Graph().Contains("9007199254740993"), $"Reset failed for {file}.");
        }
    }

    private static void CheckRendering(ResearchCaptureProfile p)
    {
        p.generators = new List<string> { "11-base.terrain.json" };
        (p.positions, p.width, p.height) = (2, 256, 144);
        var images = new Dictionary<(string, int), string>();
        for (int pass = 0; pass < 2; pass++, p.visualizations.Reverse())
        {
            int frame = 0;
            var times = new HashSet<double>();
            TerrainResearchCapture.Run(p, (camera, png, info) =>
            {
                times.Add(info.generationSeconds);
                var key = (p.visualizations[frame++ / p.CameraCount].DisplayName, camera);
                if (!images.TryAdd(key, Digest(png)))
                    Check(images[key] == Digest(png), "Render changed after reversing visualization order " + key);
            });
            Check(frame == p.Count && times.Count == 1 && times.Single() > 0,
                "Every image of a terrain must share one generation time.");
        }
    }
}
#endif

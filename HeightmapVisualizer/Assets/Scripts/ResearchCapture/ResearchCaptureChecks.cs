#if UNITY_EDITOR
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using static TerrainStudyCapture;
using Object = UnityEngine.Object;

// Run with -batchmode -quit -executeMethod ResearchCaptureChecks.Run and graphics enabled.
internal static class ResearchCaptureChecks
{
    public static void Run()
    {
        Check(Application.isBatchMode, "Checks require an isolated batch editor.");
        var scene = EditorSceneManager.OpenScene("Assets/Scenes/SampleScene.unity");
        var p = ResearchCaptureProfile.Defaults();
        var copy = ScriptableObject.CreateInstance<ResearchCaptureProfile>();
        try
        {
            Check(p.Count == 196, "Expected seven default sources, seven visualizations and four cameras.");
            Check(p.distance == 100 && p.descriptiveNames, "Unexpected camera or filename defaults.");
            Check(TerrainResearchCapture.ImageStem("01-erosion.json", "Erosion Landscape") == "erosion-Erosion_Landscape" &&
                  TerrainResearchCapture.ImageStem("07-BPGenerator.json", "Semi-Realistic") == "BPGenerator-Semi-Realistic" &&
                  TerrainResearchCapture.ImageStem("base.terrain.json", "Slopes") == "base-Slopes",
                  "Unexpected method or visualization name.");
            EditorJsonUtility.FromJsonOverwrite(EditorJsonUtility.ToJson(p), copy);
            var poses = p.CameraPoses();
            Check(copy.visualizations.SequenceEqual(p.visualizations) && poses.SequenceEqual(copy.CameraPoses()),
                "Profile round trip changed poses or visualization references.");
            foreach (var pose in poses)
            {
                Check(pose.elevation >= 30 && pose.elevation <= 60 && pose.azimuth >= 0 && pose.azimuth < 360,
                    "Default camera outside angle bounds.");
                var target = pose.position + pose.rotation * Vector3.forward * p.distance;
                Check(Vector3.Distance(target, Vector3.up * p.targetHeight) < 1e-4f, "Camera misses the common target.");
            }
            copy.cameraSeed++;
            Check(!poses.SequenceEqual(copy.CameraPoses()), "Camera seed has no effect.");
            CheckCameraModes(copy);
            copy.elevation = new Vector2(70, 5);
            try { copy.CameraPoses(); throw new Exception("Invalid camera range accepted."); }
            catch (InvalidDataException) { }
            var size = p.Footprint();
            Check(Mathf.Approximately(size.x, 204.4f) && size.x == size.y, "SampleScene graph scale changed.");
            foreach (string file in p.generators.Concat(new[] { "09-BPGenerator-blended.json", "10-Model-Erosion-noise.json" }))
            {
                var d = new ResearchTerrain(file, size, p.HeightUnitsFor(file)).Data;
                bool erosionModel = file.Contains("Model-Erosion");
                int chunks = erosionModel ? 16 : 4;
                Check(d.resolution == (erosionModel ? 128 : 512) && d.chunksX == chunks && d.chunksZ == chunks &&
                      d.startX == -chunks / 4 && d.startZ == -chunks / 4,
                      $"Expected an expanded grid centered on the original samples in {file}.");
                var span = new Vector2(d.spacingX * (d.width - 1), d.spacingZ * (d.depth - 1));
                Check(span.Equals(size) && d.heightScale == 4.5f,
                    $"Unexpected world dimensions for {file} • {span:G9} vs {size:G9}, height {d.heightScale:G9}");
            }
            CheckHeights(p, copy);
            CheckSingleChunkInputs();
            CheckMultiInputNoise();
            const string sample = "11-base.terrain.json";
            var input = TerrainPreset.Inputs(sample, Application.streamingAssetsPath).Single();
            p.inputs.Set(sample, input, "9007199254740993");
            EditorJsonUtility.FromJsonOverwrite(EditorJsonUtility.ToJson(p), copy);
            Check(copy.inputs.Get(sample, input) == "9007199254740993" &&
                copy.inputs.Get("01-erosion.json", input) == null, "Seed lost or applied to another graph.");
            var changed = new ResearchTerrain(sample, size, 45, copy.inputs);
            Check(changed.Graph.Contains("9007199254740993"), "Archive missing the effective seed.");
            copy.inputs.Set(sample, input, null);
            Check(new ResearchTerrain(sample, size, 45, copy.inputs).Data.graphSha256 != changed.Data.graphSha256,
                "Reset did not restore the preset.");
            p.inputs.Set(sample, input, null);
            CheckModel("07-BPGenerator.json", "best_step6126.onnx", true);
            CheckModel("08-Model-Erosion.json", "erosion_model.onnx", false);

            p.generators = new List<string> { "11-base.terrain.json" };
            p.positions = 2;
            p.width = 256;
            p.height = 144;
            var expected = new Dictionary<(string, int), string>();
            for (int pass = 0; pass < 2; pass++)
            {
                int frame = 0;
                double? firstTiming = null;
                TerrainResearchCapture.Run(p, (index, png, info) =>
                {
                    firstTiming ??= info.generationSeconds;
                    Check(info.generationSeconds > 0 && info.generationSeconds == firstTiming.Value,
                        "A terrain must keep one generation time across all visualizations and camera poses.");
                    var key = (p.visualizations[frame++ / p.CameraCount].DisplayName, index);
                    string hash = Digest(png);
                    if (pass == 0) expected.Add(key, hash);
                    else Check(expected[key] == hash, "Render changed after reversing visualization order " + key);
                });
                Check(frame == p.Count, "Incomplete preview.");
                p.visualizations.Reverse();
            }
            Check(!scene.isDirty, "Research preview dirtied SampleScene.");
            Debug.Log("PASS research capture • model parity, camera replay, dimensions and reversed visualization order");
        }
        finally { Object.DestroyImmediate(p); Object.DestroyImmediate(copy); }
    }

    private static void CheckMultiInputNoise()
    {
        const string file = "22-multiInputNoise.json";
        var fields = TerrainPreset.Inputs(file, Application.streamingAssetsPath);
        var overrides = new TerrainPreset.Overrides();
        overrides.Set(file, fields.Single(f => f.Name == "BaseSeed"), "22");
        overrides.Set(file, fields.Single(f => f.Name == "DetailSeed"), "71");
        overrides.Set(file, fields.Single(f => f.Name == "Blend"), "0.75");
        var graph = new TerrainPreset(file, Application.streamingAssetsPath, overrides);
        var loaded = Newtonsoft.Json.Linq.JObject.Parse(graph.Json)["nodes"].Single(n => (string)n["type"] == "input")["fields"];
        Check((long)loaded.Single(f => (string)f["name"] == "BaseSeed")["value"] == 22 &&
              (long)loaded.Single(f => (string)f["name"] == "DetailSeed")["value"] == 71 &&
              (double)loaded.Single(f => (string)f["name"] == "Blend")["value"] == 0.75,
            "Multi-input noise lost a seed or the blend factor.");
    }

    private static void CheckSingleChunkInputs()
    {
        var seen = new HashSet<string>();
        foreach (string name in new[] { "SingleChunk", "SingleChunk-BP" })
        {
            var asset = AssetDatabase.LoadAssetAtPath<ResearchCaptureProfile>(
                $"Assets/Prefabs/Research-Profile-{name}.asset");
            Check(asset != null, "Missing capture profile " + name);
            var profile = Object.Instantiate(asset);
            var inspector = Editor.CreateEditor(profile);
            var copy = ScriptableObject.CreateInstance<ResearchCaptureProfile>();
            try
            {
                Check(inspector is ResearchProfileInputEditor, "Missing profile input editor");
                foreach (string file in profile.generators)
                {
                    var input = TerrainPreset.Inputs(file, Application.streamingAssetsPath).Single();
                    Check(input.Name == "Seed" && input.Type == "int", "Missing Seed on " + file);
                    profile.inputs.Set(file, input, "8675309");
                    seen.Add(file);
                }
                EditorJsonUtility.FromJsonOverwrite(EditorJsonUtility.ToJson(profile), copy);
                foreach (string file in copy.generators)
                {
                    var input = TerrainPreset.Inputs(file, Application.streamingAssetsPath).Single();
                    var changed = new TerrainPreset(file, Application.streamingAssetsPath, copy.inputs);
                    Check(changed.Json.Contains("8675309"), "Seed override lost on " + file);
                    copy.inputs.Set(file, input, null);
                    var reset = new TerrainPreset(file, Application.streamingAssetsPath, copy.inputs);
                    Check(!reset.Json.Contains("8675309"), "Reset failed on " + file);
                }
            }
            finally
            {
                Object.DestroyImmediate(inspector);
                Object.DestroyImmediate(copy);
                Object.DestroyImmediate(profile);
            }
        }
        Check(seen.Count == 7, "Expected seven single-chunk generators across the two profiles.");
    }

    private static void CheckCameraModes(ResearchCaptureProfile p)
    {
        Check(p.cameraMode == ResearchCaptureProfile.CameraMode.Classic, "Expected Classic by default.");
        var classic = p.CameraPoses();
        p.positions = 2;
        p.azimuth = new Vector2(15, 15);
        p.cameraMode = ResearchCaptureProfile.CameraMode.RightAngles;
        var views = p.CameraPoses();
        Check(views.Length == 4 && p.Count == 4 * p.generators.Count * p.visualizations.Count,
            "Right Angles must always use four views.");
        for (int i = 0; i < views.Length; i++)
        {
            var view = views[i];
            Check(view.azimuth == i * 90 && view.elevation == classic[i].elevation &&
                  view.rotation == Quaternion.Euler(classic[i].elevation, i * 90, 0),
                "Right Angles changed the seeded elevation or used the wrong heading.");
            var target = view.position + view.rotation * Vector3.forward * p.distance;
            Check(Vector3.Distance(target, Vector3.up * p.targetHeight) < 1e-4f, "Right Angles missed the target.");
        }
        string json = EditorJsonUtility.ToJson(p);
        p.cameraMode = ResearchCaptureProfile.CameraMode.Classic;
        EditorJsonUtility.FromJsonOverwrite(json, p);
        Check(views.SequenceEqual(p.CameraPoses()), "Right Angles failed to round trip.");
        p.cameraMode = ResearchCaptureProfile.CameraMode.Classic;
        Check(p.CameraCount == 2 && p.CameraPoses().All(v => v.azimuth == 15), "Classic settings lost.");
    }

    private static void CheckHeights(ResearchCaptureProfile p, ResearchCaptureProfile copy)
    {
        const string graph = "01-erosion.json", bp = "07-BPGenerator.json", model = "08-Model-Erosion.json";
        p.SetHeightUnits(graph, 32.5f);
        p.SetHeightUnits(bp, 80);
        EditorJsonUtility.FromJsonOverwrite(EditorJsonUtility.ToJson(p), copy);
        copy.generators.Reverse();
        copy.heightUnits = 50;
        Check(copy.HeightUnitsFor(graph) == 32.5f && copy.HeightUnitsFor(bp) == 80 && copy.HeightUnitsFor(model) == 50,
            "Generator heights changed after saving or reordering.");
        copy.SetHeightUnits(bp, null);
        Check(copy.HeightUnitsFor(bp) == 50 && !copy.HasCustomHeight(bp), "Reset did not restore the default.");
        copy.SetHeightUnits(model, 0);
        try { copy.Validate(); throw new Exception("Invalid height accepted."); }
        catch (InvalidDataException ex) when (ex.Message.Contains(model)) { }
        copy.generators.Remove(model);
        copy.Validate();
        Check(p.CameraPoses().SequenceEqual(copy.CameraPoses()) && p.Footprint().Equals(copy.Footprint()),
            "Changing vertical scale changed the horizontal footprint or cameras.");
    }

    private static void CheckModel(string graph, string model, bool bp)
    {
        var ctx = HeightmapGenAPI.createContext(0);
        Check(ctx != IntPtr.Zero, "Could not create native context.");
        try
        {
            var preset = new TerrainPreset(graph, Application.streamingAssetsPath);
            var settings = new HeightmapGenAPI.CommonSettings {
                resolution = preset.Window.Resolution, scale = 0.002f, seed = 0, amplitude = 1
            };
            string path = Path.Combine(Application.streamingAssetsPath, model);
            var direct = bp
                ? HeightmapGenAPI.createBPGenerator(ctx, settings, new HeightmapGenAPI.BPGeneratorSettings { modelPath = path })
                : HeightmapGenAPI.createModelErosionGenerator(ctx, settings, new HeightmapGenAPI.ModelErosionSettings {
                    modelPath = path, baseGeneratorImpl = HeightmapGenAPI.createBrownianPerlinGenerator(ctx, settings)
                });
            Check(direct != IntPtr.Zero, "Missing model " + model);
            if (bp)
                direct = HeightmapGenAPI.createBlenderGenerator(ctx, settings, new HeightmapGenAPI.BlenderSettings {
                    blendingRadius = 3, edgeSamplingRadius = 2, baseGeneratorImpl = direct
                });
            var expected = new float[settings.resolution * settings.resolution];
            var actual = new float[expected.Length];
            TerrainPreset.Read(direct, 1, 0, expected);
            TerrainPreset.Read(preset.Create(ctx, false), 1, 0, actual);
            Check(expected.SequenceEqual(actual), graph + " differs from the built-in generator.");
            var overrides = new TerrainPreset.Overrides();
            overrides.Set(graph, TerrainPreset.Inputs(graph, Application.streamingAssetsPath).Single(), "73");
            var changed = new TerrainPreset(graph, Application.streamingAssetsPath, overrides);
            TerrainPreset.Read(changed.Create(ctx, false), 1, 0, actual);
            Check(!expected.SequenceEqual(actual), graph + " ignored its input seed.");
        }
        finally { HeightmapGenAPI.destroyContext(ctx); }
    }
}
#endif

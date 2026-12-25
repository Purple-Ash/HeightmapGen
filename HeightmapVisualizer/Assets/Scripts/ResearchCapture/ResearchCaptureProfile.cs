#if UNITY_EDITOR
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using static TerrainStudyCapture;

public sealed class ResearchCaptureProfile : ScriptableObject
{
    public List<string> generators = new List<string> {
        "01-erosion.json", "02-erosion_smooth.json", "03-musgrave-original.json",
        "04-Johansen-original.json", "05-Grenier-original.json", "07-BPGenerator.json", "08-Model-Erosion.json"
    };
    public List<TerrainVisualization> visualizations = new List<TerrainVisualization>();
    public string referenceGraph = "01-erosion.json";
    public float sampleSpacing = 1, heightUnits = 45;
    [Serializable]
    private sealed class GeneratorHeight
    {
        public string file;
        public float units;
    }

    // Keep overrides independent of selection and order, including when previewing just one source.
    [SerializeField] private List<GeneratorHeight> generatorHeights = new List<GeneratorHeight>();
    [SerializeField] internal TerrainPreset.Overrides inputs = new TerrainPreset.Overrides();
    public bool useRidges = true;
    public enum CameraMode { Classic = 0, RightAngles = 1 }
    public CameraMode cameraMode = CameraMode.Classic;
    public int positions = 4, cameraSeed = 42;
    public Vector2 elevation = new Vector2(30, 60), azimuth = new Vector2(0, 360);
    public float distance = 100, targetHeight = 2.25f, fieldOfView = 30;
    public float sunPitch = 35, sunYaw = 125, sunIntensity = 1.45f;
    public int width = 1920, height = 1080;
    public string outputFolder = "StudyCaptures";
    public bool descriptiveNames = true;
    internal int CameraCount => cameraMode == CameraMode.RightAngles ? 4 : positions;
    internal int Count => checked(generators.Count * visualizations.Count * CameraCount);

    // GraphPreset uses the same conversion on all three axes. Keep raw height differences.
    internal const float WorldScale = 0.1f;

    private GeneratorHeight FindHeight(string file) =>
        generatorHeights.Find(h => string.Equals(h.file, file, StringComparison.OrdinalIgnoreCase));

    internal bool HasCustomHeight(string file) => FindHeight(file) != null;
    internal float HeightUnitsFor(string file) => FindHeight(file)?.units ?? heightUnits;

    internal void SetHeightUnits(string file, float? units)
    {
        var entry = FindHeight(file);
        if (!units.HasValue) generatorHeights.Remove(entry);
        else if (entry == null) generatorHeights.Add(new GeneratorHeight { file = file, units = units.Value });
        else entry.units = units.Value;
    }

    internal Vector2 Footprint()
    {
        var grid = new TerrainPreset(referenceGraph, Application.streamingAssetsPath, inputs).Window;
        return new Vector2(grid.Width, grid.Height) * (grid.Resolution - 1) * (sampleSpacing * WorldScale);
    }

    internal static TerrainVisualization[] AvailableStyles()
    {
        var controller = FindFirstObjectByType<TerrainVisualizationController>();
        return controller == null ? Array.Empty<TerrainVisualization>() :
            controller.Visualizations.Where(v => v != null).Distinct().ToArray();
    }

    internal static ResearchCaptureProfile Defaults()
    {
        var p = CreateInstance<ResearchCaptureProfile>();
        p.visualizations.AddRange(AvailableStyles());
        return p;
    }

    [Serializable]
    internal struct Pose
    {
        public float elevation, azimuth;
        public Vector3 position;
        public Quaternion rotation;
    }

    internal Pose[] CameraPoses()
    {
        Check(CameraCount > 0 && CameraCount <= 10000, "Choose between 1 and 10,000 camera positions.");
        Check(elevation.x >= 0 && elevation.y <= 90 && elevation.x <= elevation.y,
            "Elevation must be an ordered range within 0–90 degrees.");
        if (cameraMode == CameraMode.Classic)
            Check(azimuth.x >= 0 && azimuth.y <= 360 && azimuth.x <= azimuth.y,
                "Azimuth must be an ordered range within 0–360 degrees.");
        Check(distance > 0 && float.IsFinite(distance) && float.IsFinite(targetHeight) &&
            fieldOfView > 0 && fieldOfView < 179, "Invalid distance, target height or field of view.");
        var rng = new System.Random(cameraSeed);
        float Draw(Vector2 range) => (float)(range.x + rng.NextDouble() * (range.y - range.x));
        var poses = new Pose[CameraCount];
        for (int i = 0; i < poses.Length; i++)
        {
            float pitch = Draw(elevation), yaw = Draw(azimuth);
            // Keep both draws so each seeded elevation matches the corresponding Classic view.
            if (cameraMode == CameraMode.RightAngles) yaw = i * 90f;
            var rotation = Quaternion.Euler(pitch, yaw, 0);
            poses[i] = new Pose {
                elevation = pitch, azimuth = yaw, rotation = rotation,
                position = Vector3.up * targetHeight - rotation * Vector3.forward * distance
            };
        }
        return poses;
    }

    internal void Validate()
    {
        Check(!EditorApplication.isPlayingOrWillChangePlaymode, "Stop Play Mode before capture.");
        Check(generators.Count > 0 && visualizations.Count > 0,
            "Select at least one generator and visualization. Open SampleScene to load the visualization list.");
        Check(generators.Distinct(StringComparer.OrdinalIgnoreCase).Count() == generators.Count &&
              visualizations.Distinct().Count() == visualizations.Count, "Remove duplicate selections.");
        Check(visualizations.All(v => v && PrefabUtility.IsPartOfPrefabAsset(v)),
            "Choose visualization prefab assets. A selection is missing or is a scene instance.");
        Check(sampleSpacing > 0 && float.IsFinite(sampleSpacing) && heightUnits > 0 && float.IsFinite(heightUnits),
            "Sample spacing and default height units must be finite and positive.");
        foreach (var file in generators)
        {
            float units = HeightUnitsFor(file);
            Check(units * WorldScale > 0 && float.IsFinite(units), $"{file} needs finite, positive height units.");
        }
        Check(sunIntensity >= 0 && float.IsFinite(sunIntensity) && float.IsFinite(sunPitch) && float.IsFinite(sunYaw),
            "Invalid lighting.");
        int max = Mathf.Min(8192, SystemInfo.maxTextureSize);
        Check(width >= 16 && height >= 16 && width <= max && height <= max, $"Use 16–{max} pixels per axis.");
        Check(!string.IsNullOrWhiteSpace(outputFolder), "Select an output folder.");
    }

    internal string RootFolder => Path.GetFullPath(Path.Combine(Application.dataPath, "..", outputFolder));
}
#endif

#if UNITY_EDITOR
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

public sealed class ResearchCaptureWindow : EditorWindow
{
    [SerializeField] private ResearchCaptureProfile settings;
    [SerializeField] private ResearchCaptureProfile saved;
    private Vector2 scroll;
    private string[] files;
    private readonly Dictionary<string, List<TerrainPreset.Input>> graphInputs = new();
    private readonly Dictionary<string, string> inputErrors = new();
    private TerrainVisualization[] styles;
    private int previewSource, previewStyle;
    private bool showLighting, showSources = true, showStyles = true;
    private string result, message, dimensions;
    private MessageType level;
    private readonly List<Texture2D> previews = new List<Texture2D>();

    [MenuItem("Tools/Terrain/Research Capture")]
    public static void Open()
    {
        var window = GetWindow<ResearchCaptureWindow>("Research Capture");
        window.minSize = new Vector2(410, 460);
    }

    private void OnEnable()
    {
        if (!settings) settings = ResearchCaptureProfile.Defaults();
        RefreshSources();
        EditorApplication.projectChanged += RefreshSources;
        EditorApplication.hierarchyChanged += RefreshSources;
    }

    private void OnDisable()
    {
        EditorApplication.projectChanged -= RefreshSources;
        EditorApplication.hierarchyChanged -= RefreshSources;
        ClearPreviews();
    }

    private void OnDestroy()
    {
        if (settings && !EditorUtility.IsPersistent(settings)) DestroyImmediate(settings);
    }

    private void ClearPreviews()
    {
        dimensions = null;
        foreach (var t in previews) DestroyImmediate(t);
        previews.Clear();
    }

    private void RefreshSources()
    {
        dimensions = null;
        string path = Path.Combine(Application.streamingAssetsPath, "Presets");
        files = Directory.Exists(path) ? Directory.GetFiles(path, "*.json").Select(Path.GetFileName)
            .OrderBy(f => f, StringComparer.OrdinalIgnoreCase).ToArray() : Array.Empty<string>();
        graphInputs.Clear();
        inputErrors.Clear();
        foreach (string file in files)
        {
            try { graphInputs[file] = TerrainPreset.Inputs(file, Application.streamingAssetsPath); }
            catch (Exception ex) { inputErrors[file] = ex.Message; }
        }
        styles = ResearchCaptureProfile.AvailableStyles();
        Repaint();
    }

    private void Load(ResearchCaptureProfile asset)
    {
        ClearPreviews();
        DestroyImmediate(settings);
        saved = asset;
        settings = asset ? Instantiate(asset) : ResearchCaptureProfile.Defaults();
        previewSource = previewStyle = 0;
        message = null;
    }

    private void Save()
    {
        string path = EditorUtility.SaveFilePanelInProject("Save research profile",
            saved ? saved.name : "Research Profile", "asset", "Choose a profile path in Assets.");
        if (string.IsNullOrEmpty(path)) return;
        var existing = AssetDatabase.LoadMainAssetAtPath(path);
        if (existing && !(existing is ResearchCaptureProfile))
        {
            EditorUtility.DisplayDialog("Cannot save profile", "Choose a new file or a research profile.", "OK");
            return;
        }
        if (existing)
        {
            saved = (ResearchCaptureProfile)existing;
            Undo.RecordObject(saved, "Update research profile");
            EditorUtility.CopySerialized(settings, saved);
            saved.name = Path.GetFileNameWithoutExtension(path);
            EditorUtility.SetDirty(saved);
        }
        else
        {
            saved = Instantiate(settings);
            AssetDatabase.CreateAsset(saved, path);
        }
        AssetDatabase.SaveAssetIfDirty(saved);
    }

    private void OpenRun()
    {
        string path = EditorUtility.OpenFilePanel("Select the run's private/profile.json", "", "json");
        if (string.IsNullOrEmpty(path)) return;
        var copy = CreateInstance<ResearchCaptureProfile>();
        try
        {
            string json = File.ReadAllText(path);
            if (!json.Contains("\"generators\"") || !json.Contains("\"visualizations\""))
                throw new InvalidDataException("Choose a research profile.json file.");
            EditorJsonUtility.FromJsonOverwrite(json, copy);
            Load(copy);
            saved = null;
        }
        catch (Exception ex) { EditorUtility.DisplayDialog("Cannot load profile", ex.Message, "OK"); }
        finally { DestroyImmediate(copy); }
    }

    private static bool ChoiceHeader<T>(string title, ref bool expanded, List<T> selected, T[] available)
    {
        using (new EditorGUILayout.HorizontalScope())
        {
            expanded = EditorGUILayout.Foldout(expanded, $"{title} ({selected.Count})", true, EditorStyles.foldoutHeader);
            if (GUILayout.Button("All", EditorStyles.miniButtonLeft, GUILayout.Width(45)))
            {
                selected.Clear();
                selected.AddRange(available);
                GUI.changed = true;
            }
            if (GUILayout.Button("None", EditorStyles.miniButtonRight, GUILayout.Width(45)))
            {
                selected.Clear();
                GUI.changed = true;
            }
        }
        return expanded;
    }

    private static void Toggle<T>(T item, string label, List<T> selected, T[] available)
    {
        bool current = selected.Contains(item);
        if (!available.Contains(item)) label += "   (outside current list)";
        bool next = EditorGUILayout.ToggleLeft(new GUIContent(label, label), current, GUILayout.MinWidth(0));
        if (current && !next) selected.Remove(item);
        if (!current && next) selected.Add(item);
    }

    private void DrawGenerators()
    {
        var p = settings;
        if (!ChoiceHeader("Generators", ref showSources, p.generators, files)) return;
        const int fieldWidth = 145, resetWidth = 48;
        using (new EditorGUILayout.HorizontalScope())
        {
            EditorGUILayout.LabelField(new GUIContent("Default height units",
                "Use the same Height Units as the interactive graph viewer. Edit a row to override the default."), EditorStyles.boldLabel);
            p.heightUnits = EditorGUILayout.FloatField(p.heightUnits, GUILayout.Width(fieldWidth));
            GUILayout.Space(resetWidth + 2);
        }
        foreach (var file in files.Union(p.generators).ToArray())
        {
            Toggle(file, file, p.generators, files);
            if (!p.generators.Contains(file)) continue;
            DrawScale(file, fieldWidth, resetWidth);
            if (inputErrors.TryGetValue(file, out string error))
                EditorGUILayout.HelpBox(error, MessageType.Warning);
            if (graphInputs.TryGetValue(file, out var fields))
                GraphInputInspector.DrawInputs(file, fields, p.inputs);
            GUILayout.Space(4);
        }
    }

    private void DrawScale(string file, int fieldWidth, int resetWidth)
    {
        var p = settings;
        using (new EditorGUILayout.HorizontalScope())
        {
            GUILayout.Space(16);
            EditorGUILayout.LabelField(new GUIContent("Scale (height units)",
                "Vertical scale for this generator. Reset to follow the default height units."), GUILayout.MinWidth(45));
            EditorGUI.BeginChangeCheck();
            float units = EditorGUILayout.FloatField(p.HeightUnitsFor(file), GUILayout.Width(fieldWidth));
            if (EditorGUI.EndChangeCheck()) p.SetHeightUnits(file, units);
            using (new EditorGUI.DisabledScope(!p.HasCustomHeight(file)))
            {
                if (GUILayout.Button(new GUIContent("Reset", "Follow the default height units again."),
                    EditorStyles.miniButton, GUILayout.Width(resetWidth)))
                {
                    p.SetHeightUnits(file, null);
                    GUI.changed = true;
                }
            }
        }
    }

    private static Vector2 Range(string name, Vector2 value)
    {
        using var row = new EditorGUILayout.HorizontalScope();
        EditorGUILayout.PrefixLabel(name);
        value.x = EditorGUILayout.FloatField(value.x);
        GUILayout.Label("to", GUILayout.Width(17));
        value.y = EditorGUILayout.FloatField(value.y);
        return value;
    }

    private static string StyleName(TerrainVisualization v) => v ? v.DisplayName : "(missing prefab)";

    private void CheckSizes()
    {
        try
        {
            var size = settings.Footprint();
            var lines = settings.generators.Select(file =>
            {
                var d = new ResearchTerrain(file, size, settings.HeightUnitsFor(file), settings.inputs).Data;
                return $"{file}    {d.chunksX}×{d.chunksZ} tiles · {d.width}×{d.depth} samples · {d.spacingX:G6} / {d.spacingZ:G6} · height ×{d.heightScale:G6}";
            });
            dimensions = $"All terrains · {size.x:G6} × {size.y:G6} world units\n" + string.Join("\n", lines);
        }
        catch (Exception ex) { dimensions = ex.Message; }
    }

    private void DrawSettings()
    {
        var p = settings;
        DrawGenerators();
        EditorGUILayout.Space();
        if (ChoiceHeader("Visualizations", ref showStyles, p.visualizations, styles))
            foreach (var style in styles.Union(p.visualizations).ToArray())
                Toggle(style, StyleName(style), p.visualizations, styles);
        if (styles.Length == 0)
            EditorGUILayout.HelpBox("Open SampleScene to populate the visualization list, or load a saved profile.", MessageType.Info);
        EditorGUILayout.Space();
        EditorGUILayout.LabelField("Shared cameras", EditorStyles.boldLabel);
        p.cameraMode = (ResearchCaptureProfile.CameraMode)EditorGUILayout.EnumPopup("Camera mode", p.cameraMode);
        bool rightAngles = p.cameraMode == ResearchCaptureProfile.CameraMode.RightAngles;
        if (rightAngles) EditorGUILayout.LabelField("Positions", p.CameraCount.ToString());
        else p.positions = EditorGUILayout.IntField("Positions", p.positions);
        p.elevation = Range("Elevation (°)", p.elevation);
        if (rightAngles) EditorGUILayout.LabelField("Azimuth (°)", "0°, 90°, 180°, 270°");
        else p.azimuth = Range("Azimuth (°)", p.azimuth);
        using (new EditorGUILayout.HorizontalScope())
        {
            p.cameraSeed = EditorGUILayout.IntField("Camera seed", p.cameraSeed);
            if (GUILayout.Button("Randomize", GUILayout.Width(92)))
            {
                p.cameraSeed = Guid.NewGuid().GetHashCode() & int.MaxValue;
                GUI.changed = true;
            }
        }
        p.distance = EditorGUILayout.FloatField("Distance", p.distance);
        p.targetHeight = EditorGUILayout.FloatField("Target height", p.targetHeight);
        p.fieldOfView = EditorGUILayout.FloatField("Vertical FOV (°)", p.fieldOfView);
        EditorGUILayout.Space();
        EditorGUILayout.LabelField("World dimensions", EditorStyles.boldLabel);
        int index = EditorGUILayout.Popup("Match graph", Array.IndexOf(files, p.referenceGraph), files);
        if (index >= 0 && index < files.Length) p.referenceGraph = files[index];
        p.sampleSpacing = EditorGUILayout.FloatField("Graph sample spacing", p.sampleSpacing);
        p.useRidges = EditorGUILayout.Toggle("Use available ridges", p.useRidges);
        if (GUILayout.Button("Check dimensions and X / Z spacing")) CheckSizes();
        if (dimensions != null) EditorGUILayout.HelpBox(dimensions, MessageType.None);
        showLighting = EditorGUILayout.Foldout(showLighting, "Lighting", true);
        if (showLighting)
        {
            p.sunPitch = EditorGUILayout.FloatField("Sun pitch (°)", p.sunPitch);
            p.sunYaw = EditorGUILayout.FloatField("Sun yaw (°)", p.sunYaw);
            p.sunIntensity = EditorGUILayout.FloatField("Sun intensity", p.sunIntensity);
        }

        EditorGUILayout.Space();
        EditorGUILayout.LabelField("PNG output", EditorStyles.boldLabel);
        using (new EditorGUILayout.HorizontalScope())
        {
            EditorGUILayout.PrefixLabel("Width × height");
            p.width = EditorGUILayout.IntField(p.width);
            p.height = EditorGUILayout.IntField(p.height);
        }
        p.descriptiveNames = EditorGUILayout.Toggle("Descriptive filenames", p.descriptiveNames);
        if (p.descriptiveNames && p.generators.Count > 0 && p.visualizations.Count > 0)
        {
            string stem = TerrainResearchCapture.ImageStem(p.generators[0], StyleName(p.visualizations[0]));
            EditorGUILayout.LabelField("First filename", stem + "-01.png", EditorStyles.miniLabel);
        }
        using (new EditorGUILayout.HorizontalScope())
        {
            p.outputFolder = EditorGUILayout.TextField("Folder", p.outputFolder);
            if (GUILayout.Button("Browse", GUILayout.Width(70)))
            {
                string dir = EditorUtility.OpenFolderPanel("Research captures", Application.dataPath + "/..", "");
                if (!string.IsNullOrEmpty(dir)) p.outputFolder = dir;
            }
        }
        if (p.generators.Count == 0 || p.visualizations.Count == 0) return;
        EditorGUILayout.Space();
        EditorGUILayout.LabelField("Camera preview", EditorStyles.boldLabel);
        previewSource = EditorGUILayout.Popup("Generator", Mathf.Clamp(previewSource, 0, p.generators.Count - 1), p.generators.ToArray());
        previewStyle = EditorGUILayout.Popup("Visualization", Mathf.Clamp(previewStyle, 0, p.visualizations.Count - 1),
            p.visualizations.Select(StyleName).ToArray());
    }

    private void Preview()
    {
        var p = Instantiate(settings);
        try
        {
            p.generators = new List<string> { settings.generators[previewSource] };
            p.visualizations = new List<TerrainVisualization> { settings.visualizations[previewStyle] };
            p.positions = Math.Min(16, p.CameraCount);
            float scale = Mathf.Min(1, 640f / Mathf.Max(p.width, p.height));
            p.width = Mathf.RoundToInt(p.width * scale);
            p.height = Mathf.RoundToInt(p.height * scale);
            TerrainResearchCapture.Run(p, (_, png, info) =>
            {
                var t = new Texture2D(2, 2) { hideFlags = HideFlags.HideAndDontSave };
                previews.Add(t);
                t.LoadImage(png, true);
                level = info.maxHeightSeam > 1e-6f ? MessageType.Warning : MessageType.Info;
                message = $"World size {info.boundsMax.x * 2:G6} × {info.boundsMax.z * 2:G6} · {info.heightUnits:G6} height units · " +
                    $"maximum raw height seam {info.maxHeightSeam:G5}.";
            });
        }
        finally { DestroyImmediate(p); }
    }

    private void Execute(bool preview)
    {
        ClearPreviews();
        try
        {
            if (preview) Preview();
            else
            {
                result = TerrainResearchCapture.Run(settings);
                message = $"Saved {settings.Count} images to {result}";
                level = MessageType.Info;
            }
        }
        catch (OperationCanceledException)
        {
            message = "Cancelled. Partial images remain in the incomplete folder.";
            level = MessageType.Warning;
        }
        catch (Exception ex)
        {
            Debug.LogException(ex);
            message = ex.Message;
            level = MessageType.Error;
        }
    }

    private void OnGUI()
    {
        using (new EditorGUILayout.HorizontalScope(EditorStyles.toolbar))
        {
            var profile = (ResearchCaptureProfile)EditorGUILayout.ObjectField(saved, typeof(ResearchCaptureProfile), false);
            if (profile != saved) Load(profile);
            using (new EditorGUI.DisabledScope(!saved))
                if (GUILayout.Button("Reload", EditorStyles.toolbarButton)) Load(saved);
            if (GUILayout.Button("Open run…", EditorStyles.toolbarButton)) OpenRun();
            if (GUILayout.Button("Save profile…", EditorStyles.toolbarButton)) Save();
            if (GUILayout.Button("Defaults", EditorStyles.toolbarButton)) Load(null);
        }
        using (var panel = new EditorGUILayout.ScrollViewScope(scroll))
        {
            scroll = panel.scrollPosition;
            EditorGUI.BeginChangeCheck();
            DrawSettings();
            if (EditorGUI.EndChangeCheck()) { ClearPreviews(); message = null; }
            if (previews.Count > 0)
            {
                var poses = settings.CameraPoses();
                for (int i = 0; i < previews.Count; i++)
                {
                    EditorGUILayout.LabelField($"View {i + 1}   ·   elevation {poses[i].elevation:F2}°   ·   azimuth {poses[i].azimuth:F2}°");
                    var rect = GUILayoutUtility.GetAspectRect((float)previews[i].width / previews[i].height);
                    GUI.DrawTexture(rect, previews[i], ScaleMode.ScaleToFit);
                }
            }
        }
        if (message != null) EditorGUILayout.HelpBox(message, level);
        int cameras = settings.CameraCount;
        using (new EditorGUI.DisabledScope(EditorApplication.isPlayingOrWillChangePlaymode || cameras < 1 ||
            cameras > 10000 || settings.generators.Count == 0 || settings.visualizations.Count == 0))
        using (new EditorGUILayout.HorizontalScope())
        {
            if (GUILayout.Button(cameras > 16 ? "Preview first 16" : "Preview cameras", GUILayout.Height(30))) Execute(true);
            long count = (long)settings.generators.Count * settings.visualizations.Count * cameras;
            if (GUILayout.Button($"Generate {Math.Max(0, count)} PNGs", GUILayout.Height(30))) Execute(false);
        }
        if (result != null && GUILayout.Button("Show last run")) EditorUtility.RevealInFinder(result);
    }
}
#endif

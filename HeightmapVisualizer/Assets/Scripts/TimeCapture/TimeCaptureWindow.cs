#if UNITY_EDITOR
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Newtonsoft.Json.Linq;
using UnityEditor;
using UnityEngine;

public sealed class TimeCaptureWindow : CaptureWindow<TimeCaptureProfile>
{
    [SerializeField] private string allGrids = TimeCaptureProfile.DefaultGrids;
    [SerializeField] private int allRepetitions = 10;
    private readonly Dictionary<string, int> resolutions = new();

    protected override string Kind => "time";
    protected override string DefaultFileName => "Time-Profile";
    protected override void AfterLoad() => Refresh();
    // Store only the selected presets.
    protected override void BeforeSave(TimeCaptureProfile copy) => copy.entries.RemoveAll(e => !e.run);

    [MenuItem("Tools/Terrain/Time Capture")]
    public static void Open()
    {
        var window = GetWindow<TimeCaptureWindow>("Time Capture");
        window.minSize = new Vector2(460, 420);
    }

    private void OnEnable()
    {
        if (!settings) settings = CreateDefaults();
        Refresh();
        EditorApplication.projectChanged += Refresh;
    }

    private void OnDisable() => EditorApplication.projectChanged -= Refresh;

    // List every preset. New files start unticked, so opening a profile never adds work to it.
    private void Refresh()
    {
        resolutions.Clear();
        foreach (string name in CaptureUtilities.PresetFiles())
        {
            string path = TerrainPreset.FilePath(name, Application.streamingAssetsPath);
            try { resolutions[name] = (int?)JObject.Parse(File.ReadAllText(path))["export"]?["resolution"] ?? 127; }
            catch (Exception ex) { Debug.LogWarning($"{name}: {ex.Message}"); }
            if (!settings.entries.Exists(e => string.Equals(e.file, name, StringComparison.OrdinalIgnoreCase)))
                settings.entries.Add(new TimeCaptureProfile.Entry { file = name, run = false });
        }
        settings.entries = settings.entries.OrderBy(e => e.file, StringComparer.OrdinalIgnoreCase).ToList();
        Repaint();
    }

    private void Execute()
    {
        result = null;
        Attempt(() =>
        {
            TerrainTimeCapture.Run(settings, folder => result = folder);
            (message, level) = ("Finished. Results are in times.csv and chunk_times.csv.", MessageType.Info);
        }, "Cancelled. Completed runs were saved.");
        GUIUtility.ExitGUI();
    }

    private string Summary()
    {
        try
        {
            long runs = 0, chunks = 0;
            foreach (var entry in settings.Selected)
            {
                if (!resolutions.TryGetValue(entry.file, out int resolution)) return entry.file + " is missing.";
                int perCell = TimeCaptureProfile.ChunksPerCell(resolution);
                var sizes = entry.Sizes();
                runs += (long)sizes.Length * entry.repetitions;
                chunks += sizes.Sum(n => (long)n * n) * perCell * perCell * entry.repetitions;
            }
            return $"{runs:N0} runs, {chunks:N0} chunks. Blended presets also generate the neighbouring chunks.";
        }
        catch (InvalidDataException ex) { return ex.Message; }
    }

    private void OnGUI()
    {
        DrawToolbar();
        using (var view = new EditorGUILayout.ScrollViewScope(scroll))
        {
            scroll = view.scrollPosition;
            EditorGUILayout.HelpBox("Grids are square: \"1, 4\" measures 1×1 and 4×4. One cell covers about 512 × 512 " +
                "samples, so Model Erosion uses 4 × 4 of its 128-sample chunks per cell. Everything runs on one thread.",
                MessageType.None);
            using (new EditorGUILayout.HorizontalScope())
            {
                GUILayout.Label("Preset", EditorStyles.boldLabel);
                GUILayout.Label("Grids", EditorStyles.boldLabel, GUILayout.Width(130));
                GUILayout.Label("Repetitions", EditorStyles.boldLabel, GUILayout.Width(80));
            }
            foreach (var entry in settings.entries)
                using (new EditorGUILayout.HorizontalScope())
                {
                    string label = resolutions.ContainsKey(entry.file) ? entry.file : entry.file + " (missing)";
                    entry.run = EditorGUILayout.ToggleLeft(label, entry.run, GUILayout.MinWidth(180));
                    using (new EditorGUI.DisabledScope(!entry.run))
                    {
                        entry.grids = EditorGUILayout.TextField(entry.grids, GUILayout.Width(130));
                        entry.repetitions = EditorGUILayout.IntField(entry.repetitions, GUILayout.Width(80));
                    }
                }
            EditorGUILayout.Space();
            using (new EditorGUILayout.HorizontalScope())
            {
                if (GUILayout.Button("Apply to all selected"))
                {
                    GUI.FocusControl(null);
                    foreach (var entry in settings.Selected)
                        (entry.grids, entry.repetitions) = (allGrids, allRepetitions);
                }
                allGrids = EditorGUILayout.TextField(allGrids, GUILayout.Width(130));
                allRepetitions = EditorGUILayout.IntField(allRepetitions, GUILayout.Width(80));
            }
            EditorGUILayout.Space();
            settings.warmupChunks = EditorGUILayout.IntField(
                new GUIContent("Warm-up chunks", "Generated once per preset before measuring. Not recorded."), settings.warmupChunks);
            settings.orderSeed = EditorGUILayout.IntField(
                new GUIContent("Order seed", "Shuffles the order of runs. Does not change the terrain."), settings.orderSeed);
            settings.outputFolder = EditorGUILayout.TextField("Output folder", settings.outputFolder);
        }
        EditorGUILayout.LabelField(Summary(), EditorStyles.wordWrappedLabel);
        if (SystemInfo.batteryStatus == BatteryStatus.Discharging)
            EditorGUILayout.HelpBox("Running on battery. Plug in the computer for comparable times.", MessageType.Warning);
        if (message != null) EditorGUILayout.HelpBox(message, level);
        if (result != null && GUILayout.Button("Show results")) EditorUtility.RevealInFinder(result);
        using (new EditorGUI.DisabledScope(EditorApplication.isPlayingOrWillChangePlaymode || settings.Selected.Length == 0))
            if (GUILayout.Button("Measure", GUILayout.Height(30))) Execute();
    }
}
#endif

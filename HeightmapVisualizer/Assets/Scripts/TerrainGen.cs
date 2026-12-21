using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Threading.Tasks;
using Stopwatch = System.Diagnostics.Stopwatch;
using UnityEngine;
using UnityEngine.InputSystem;

public class TerrainGen : MonoBehaviour
{
    public enum GeneratorType
    {
        HydraulicErosion,
        Perlin,
        BrownianNoise,
        BPGenerator,
        ModelErosion,
        JohansenErosionFilter,
        ErosionRidgeMap,
        GraphPreset,
        ErosionWithFilter
    }

    [AttributeUsage(AttributeTargets.Field)]
    public sealed class GeneratorSpecificAttribute : Attribute
    {
        public GeneratorType[] Generators { get; }

        public GeneratorSpecificAttribute(params GeneratorType[] generators)
        {
            Generators = generators;
        }
    }

    [AttributeUsage(AttributeTargets.Field)]
    public sealed class VisibleWhenAttribute : Attribute
    {
        public string FieldName { get; }
        public bool Value { get; }

        public VisibleWhenAttribute(string fieldName, bool value)
        {
            FieldName = fieldName;
            Value = value;
        }
    }

    [Header("Terrain Common Settings")]
    [SerializeField] private GameObject chunkObject;
    [SerializeField] private Vector2Int chunkCount = new Vector2Int(1, 1);
    [Min(1)][SerializeField] private int resolution = 16;
    [Min(0.0001f)][SerializeField] private float scale = 2.0f;
    [SerializeField] private float amplitude = 5.0f;
    [SerializeField] private ulong seed = 0;
    [SerializeField] private bool cacheable = true;
    [Tooltip("Request the ridge-map layer when the selected generator supports it. Other generators still output height only.")]
    [SerializeField] private bool outputRidgeMapLayer = true;
    [Tooltip("Use an available ridge-map layer in terrain visualizations. Missing ridge maps are treated as zero.")]
    [SerializeField] private bool visualizeRidgeMapLayer = true;
    [SerializeField] private GeneratorType generatorType = GeneratorType.HydraulicErosion;

    [Header("Generation Scheduling")]
    [Range(0, 64)][SerializeField] private int workerAmount = 3;

    // Graph units are shared between sample spacing and height. The controlled
    // study camera has its own independent world-space profile.
    private const float PresetWorldScale = 0.1f;
    private readonly List<(Chunk chunk, TerrainGenerationSession.Result data)> displayedPreset = new();
    private int displayedResolution;
    private float displayedSpacing;
    private float PresetHeight => heightUnits * PresetWorldScale;

#if UNITY_5_3_OR_NEWER
    [SerializeField, HideInInspector]
#endif
    internal TerrainPreset.Overrides GraphInputs = new TerrainPreset.Overrides();

    [Header("Graph preset")]
    [GeneratorSpecific(GeneratorType.GraphPreset)]
    [Tooltip("Filename in StreamingAssets/Presets or an absolute graph JSON path. Apply reloads from disk.")]
    [SerializeField] private string presetFile = "01-erosion.json";
    [GeneratorSpecific(GeneratorType.GraphPreset)]
    [Min(0.0001f)][SerializeField] private float sampleSpacing = 1f;
    [GeneratorSpecific(GeneratorType.GraphPreset)]
    [Min(0.0001f)][SerializeField] private float heightUnits = 45f;

    [Header("BP Generator Settings")]
    [Tooltip("ONNX model path, either absolute or relative to StreamingAssets. Resolution must match the model output.")]
    [GeneratorSpecific(GeneratorType.BPGenerator)]
    [SerializeField] private string bpModelPath = "best_step6126.onnx";

    [Header("Model Erosion Settings")]
    [Tooltip("ONNX model path, either absolute or relative to StreamingAssets. Resolution must match the model output.")]
    [GeneratorSpecific(GeneratorType.ModelErosion)]
    [SerializeField] private string erosionModelPath = "erosion_model.onnx";

    [Header("Blender")]
    [Tooltip("Blend chunk edges using the selected generator as the source.")]
    [SerializeField] private bool useBlender;
    [Header("Blender Settings")]
    [VisibleWhen(nameof(useBlender), true)]
    [Min(1)][SerializeField] private int blendingRadius = 3;
    [VisibleWhen(nameof(useBlender), true)]
    [Min(1)][SerializeField] private int edgeSamplingRadius = 2;

    [Header("Hydraulic Erosion Settings")]
    [GeneratorSpecific(GeneratorType.HydraulicErosion, GeneratorType.ErosionWithFilter)]
    [SerializeField] private int erosionSeed;
    [GeneratorSpecific(GeneratorType.HydraulicErosion, GeneratorType.ErosionWithFilter)]
    [Min(0)][SerializeField] private int erosionIterations = 10;
    [GeneratorSpecific(GeneratorType.HydraulicErosion, GeneratorType.ErosionWithFilter)]
    [Min(1)][SerializeField] private int erosionRadius = 3;
    [GeneratorSpecific(GeneratorType.HydraulicErosion, GeneratorType.ErosionWithFilter)]
    [Min(1)][SerializeField] private int maxDropletLifetime = 30;
    [GeneratorSpecific(GeneratorType.HydraulicErosion, GeneratorType.ErosionWithFilter)]
    [Min(0)][SerializeField] private int padding = 30;
    [GeneratorSpecific(GeneratorType.HydraulicErosion, GeneratorType.ErosionWithFilter)]
    [Range(0.0f, 1.0f)][SerializeField] private float inertia = 0.05f;
    [GeneratorSpecific(GeneratorType.HydraulicErosion, GeneratorType.ErosionWithFilter)]
    [Min(0.0f)][SerializeField] private float sedimentCapacityFactor = 4.0f;
    [GeneratorSpecific(GeneratorType.HydraulicErosion, GeneratorType.ErosionWithFilter)]
    [Min(0.0f)][SerializeField] private float minSedimentCapacity = 0.01f;
    [GeneratorSpecific(GeneratorType.HydraulicErosion, GeneratorType.ErosionWithFilter)]
    [Range(0.0f, 1.0f)][SerializeField] private float erodeSpeed = 0.3f;
    [GeneratorSpecific(GeneratorType.HydraulicErosion, GeneratorType.ErosionWithFilter)]
    [Range(0.0f, 1.0f)][SerializeField] private float depositSpeed = 0.3f;
    [GeneratorSpecific(GeneratorType.HydraulicErosion, GeneratorType.ErosionWithFilter)]
    [Range(0.0f, 1.0f)][SerializeField] private float evaporateSpeed = 0.01f;
    [GeneratorSpecific(GeneratorType.HydraulicErosion, GeneratorType.ErosionWithFilter)]
    [Min(0.0f)][SerializeField] private float gravity = 4.0f;
    [GeneratorSpecific(GeneratorType.HydraulicErosion, GeneratorType.ErosionWithFilter)]
    [Min(0.0f)][SerializeField] private float initialSpeed = 1.0f;
    [GeneratorSpecific(GeneratorType.HydraulicErosion, GeneratorType.ErosionWithFilter)]
    [Min(0.0f)][SerializeField] private float initialWaterVolume = 1.0f;

    [Header("Johansen Erosion Filter")]
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [Min(0.0001f)][SerializeField] private float filterScale = 0.15f;
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [Min(0.0f)][SerializeField] private float filterStrength = 0.22f;
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [Min(0.0f)][SerializeField] private float filterGullyWeight = 0.5f;
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [Min(0.0001f)][SerializeField] private float filterDetail = 1.5f;
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [Min(0.0f)][SerializeField] private float filterRidgeRounding = 0.1f;
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [Min(0.0f)][SerializeField] private float filterCreaseRounding;
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [Min(0.0f)][SerializeField] private float filterInputRounding = 0.1f;
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [Min(0.0f)][SerializeField] private float filterOctaveRounding = 2.0f;
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [Min(0.0f)][SerializeField] private float filterInputOnset = 1.25f;
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [Min(0.0f)][SerializeField] private float filterGullyOnset = 1.25f;
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [Min(0.0f)][SerializeField] private float filterRidgeInputOnset = 2.8f;
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [Min(0.0f)][SerializeField] private float filterRidgeGullyOnset = 1.5f;
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [Min(0.0f)][SerializeField] private float filterAssumedSlope = 0.7f;
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [Range(0.0f, 1.0f)][SerializeField] private float filterAssumedSlopeMix = 1.0f;
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [Min(0.0001f)][SerializeField] private float filterCellScale = 0.7f;
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [Range(0.0f, 1.0f)][SerializeField] private float filterNormalization = 0.5f;
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [Range(0, 16)][SerializeField] private int filterOctaves = 5;
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [Min(0.0f)][SerializeField] private float filterGain = 0.5f;
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [Min(1.0f)][SerializeField] private float filterLacunarity = 2.0f;
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [SerializeField] private float filterValleyAltitude = 0.2f;
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [SerializeField] private float filterPeakAltitude = 0.8f;
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [SerializeField] private float filterHeightOffset;
    [GeneratorSpecific(GeneratorType.JohansenErosionFilter, GeneratorType.ErosionRidgeMap, GeneratorType.ErosionWithFilter)]
    [Range(0.0f, 1.0f)][SerializeField] private float filterHeightOffsetFade;

    public static bool IsGenerating { get; private set; }
    public bool KeyboardShortcutsEnabled { get; set; } = true;
    public event Action BeforeRegenerateChunks;
    public event Action<Chunk> ChunkGenerated;
    public event Action<int> ModelResolutionRequirementChanged;
    public bool HasHeightStatistics { get; private set; }
    public float HighestHeight { get; private set; }
    public double MaximumSlope { get; private set; }
    public double AverageHeight { get; private set; }
    public double AverageSlope { get; private set; }
    public float LowestHeight { get; private set; }
    public bool HasSlopeStatistics => triangleCount > 0;
    public double ElapsedGenerationSeconds => generationTimer.Elapsed.TotalSeconds;
    public int CompletedChunkCount { get; private set; }
    public double AverageChunkGenerationSeconds => CompletedChunkCount > 0 ? ElapsedGenerationSeconds / CompletedChunkCount : 0.0;
    public bool VisualizeRidgeMapLayer => visualizeRidgeMapLayer;

    private readonly Stopwatch generationTimer = new Stopwatch();
    private double sampleHeightSum;
    private long sampleCount;
    private double triangleHeightSum;
    private long triangleCount;
    private double slopeSum;

    private readonly List<GameObject> spawnedChunks = new List<GameObject>();
    private Coroutine generationCoroutine;
    private TerrainGenerationSession generationSession;
    private int numberOfGeneration;
    private bool started;
    private GeneratorType modelResolutionGenerator;
    private string modelResolutionPath;
    private int modelResolutionRequirement;

    public bool TryGetModelResolutionRequirement(GeneratorType type, string modelPath, out int requiredResolution)
    {
        requiredResolution = modelResolutionRequirement;
        return requiredResolution > 0 && modelResolutionGenerator == type &&
               string.Equals(modelResolutionPath, modelPath, StringComparison.Ordinal);
    }

    private void Awake()
    {
#if UNITY_EDITOR
        UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += Shutdown;
        UnityEditor.EditorApplication.playModeStateChanged += OnPlayModeStateChanged;
#endif
    }

    private void Start()
    {
        started = true;
        Regenerate();
    }

    private void OnEnable()
    {
        if (started) Regenerate();
    }

    private void Update()
    {
        if (generationCoroutine == null && generationSession != null && generationSession.Completion.IsCompleted)
        {
            ReleaseCompletedSession();
        }

        var keyboard = Keyboard.current;
        if (KeyboardShortcutsEnabled && keyboard != null && keyboard[Key.R].wasPressedThisFrame)
        {
            Regenerate();
        }
    }

    public void Regenerate()
    {
        BeforeRegenerateChunks?.Invoke();
        InvalidateStaleModelResolutionRequirement();
        StopGeneration();
        // Keep the last preview until a valid replacement produces a chunk.
        if (generatorType != GeneratorType.GraphPreset) ClearChunks();

        ResetTerrainStatistics();
        CompletedChunkCount = 0;

        generationTimer.Reset();
        IsGenerating = true;
        generationCoroutine = StartCoroutine(Generate(numberOfGeneration));
    }

    private void ResetTerrainStatistics()
    {
        HasHeightStatistics = false;
        HighestHeight = 0f;
        AverageHeight = 0.0;
        LowestHeight = 0f;
        MaximumSlope = 0.0;
        AverageSlope = 0.0;
        sampleHeightSum = 0.0;
        sampleCount = 0;
        slopeSum = 0.0;
        triangleHeightSum = 0.0;
        triangleCount = 0;
    }

    // Only the visible preset changes. Keep the captured grid and any jobs in flight.
    public void SetPresetHeightUnits(float units)
    {
        if (!(units > 0) || float.IsInfinity(units) || heightUnits == units) return;
        heightUnits = units;
        if (displayedPreset.Count == 0) return;
        ResetTerrainStatistics();
        foreach (var (chunk, data) in displayedPreset)
        {
            if (chunk != null) chunk.SetPresetHeight(PresetHeight);
            CollectScaledStatistics(data.Pixels, displayedResolution, displayedSpacing, data.Stride, PresetHeight);
        }
    }

    private void InvalidateStaleModelResolutionRequirement()
    {
        if (modelResolutionRequirement < 1)
        {
            return;
        }

        string selectedModelPath = generatorType == GeneratorType.BPGenerator ? bpModelPath
            : generatorType == GeneratorType.ModelErosion ? erosionModelPath
            : null;
        if (modelResolutionGenerator != generatorType ||
            !string.Equals(modelResolutionPath, selectedModelPath, StringComparison.Ordinal))
        {
            ClearModelResolutionRequirement();
        }
    }

    private void ClearModelResolutionRequirement()
    {
        if (modelResolutionRequirement < 1)
        {
            return;
        }

        modelResolutionRequirement = 0;
        modelResolutionPath = null;
        ModelResolutionRequirementChanged?.Invoke(0);
    }

    private void StopGeneration()
    {

        numberOfGeneration++;
        generationSession?.Cancel();
        if (generationCoroutine != null)
        {
            StopCoroutine(generationCoroutine);
            generationCoroutine = null;
        }
        generationTimer.Stop();
        IsGenerating = false;
    }

    private void ClearChunks()
    {
        foreach (var chunkGO in spawnedChunks)
        {
            if (chunkGO != null)
            {
                chunkGO.SetActive(false);
                Destroy(chunkGO);
            }
        }
        spawnedChunks.Clear();
        displayedPreset.Clear();
    }

    private void ReleaseCompletedSession()
    {
        var finished = generationSession;
        generationSession = null;
        if (finished == null) return;
        try { 
            finished.Completion.GetAwaiter().GetResult(); 
        }
        catch (Exception exception) { 
            Debug.LogException(exception); 
        }
        finally { 
            finished.Dispose(); 
        }
    }

    private IEnumerator Generate(int version)
    {
        Vector2Int generationChunkCount = chunkCount;
        float generationScale = scale;
        GameObject generationChunkObject = chunkObject;
        GeneratorType generationType = generatorType;
        bool generationUsesBlender = useBlender;
        TerrainPreset preset = null;
        Exception presetError = null;
        if (generationType == GeneratorType.GraphPreset)
        {
            try
            {
                if (!(sampleSpacing > 0) || !(heightUnits > 0) ||
                    float.IsInfinity(sampleSpacing) || float.IsInfinity(heightUnits))
                    throw new ArgumentException("Preset spacing and height units must be finite and positive.");
                preset = new TerrainPreset(presetFile, Application.streamingAssetsPath, GraphInputs);
                generationChunkCount = new Vector2Int(preset.Window.Width, preset.Window.Height);
                generationUsesBlender = false;
                generationScale = sampleSpacing * PresetWorldScale;
            }
            catch (Exception ex) { presetError = ex; }
        }
        HeightmapGenAPI.CommonSettings commonSettings = new HeightmapGenAPI.CommonSettings
        {
            seed = seed,
            scale = scale /  100f,
            amplitude = preset != null ? 1f : amplitude,
            resolution = preset?.Window.Resolution ?? resolution,
            cacheable = cacheable,
            requestedLayers = outputRidgeMapLayer ? HeightmapGenAPI.RidgeMapLayer : 0u
        };

        HeightmapGenAPI.HydraulicErosionSettings erosionSettings = new HeightmapGenAPI.HydraulicErosionSettings {
            seed = erosionSeed,
            numIterations = erosionIterations,
            erosionRadius = erosionRadius,
            maxDropletLifetime = maxDropletLifetime,
            padding = padding,
            inertia = inertia,
            sedimentCapacityFactor = sedimentCapacityFactor,
            minSedimentCapacity = minSedimentCapacity,
            erodeSpeed = erodeSpeed,
            depositSpeed = depositSpeed,
            evaporateSpeed = evaporateSpeed,
            gravity = gravity,
            initialSpeed = initialSpeed,
            initialWaterVolume = initialWaterVolume
        };
        HeightmapGenAPI.ErosionFilterSettings filterSettings = new HeightmapGenAPI.ErosionFilterSettings
        {
            erosionScale = filterScale,
            strength = filterStrength,
            gullyWeight = filterGullyWeight,
            detail = filterDetail,
            ridgeRounding = filterRidgeRounding,
            creaseRounding = filterCreaseRounding,
            inputRounding = filterInputRounding,
            octaveRounding = filterOctaveRounding,
            inputOnset = filterInputOnset,
            gullyOnset = filterGullyOnset,
            ridgeInputOnset = filterRidgeInputOnset,
            ridgeGullyOnset = filterRidgeGullyOnset,
            assumedSlope = filterAssumedSlope,
            assumedSlopeMix = filterAssumedSlopeMix,
            cellScale = filterCellScale,
            normalization = filterNormalization,
            octaves = filterOctaves,
            gain = filterGain,
            lacunarity = filterLacunarity,
            valleyAltitude = filterValleyAltitude,
            peakAltitude = filterPeakAltitude,
            heightOffset = filterHeightOffset,
            heightOffsetFade = filterHeightOffsetFade
        };

        string generationBPModelPath = bpModelPath;
        string generationErosionModelPath = erosionModelPath;
        string resolvedBPModelPath = ResolveModelPath(generationBPModelPath);
        string resolvedErosionModelPath = ResolveModelPath(generationErosionModelPath);
        HeightmapGenAPI.BPGeneratorSettings bpSettings = new HeightmapGenAPI.BPGeneratorSettings
        {
            modelPath = resolvedBPModelPath
        };
        HeightmapGenAPI.ModelErosionSettings modelErosionSettings = new HeightmapGenAPI.ModelErosionSettings
        {
            modelPath = resolvedErosionModelPath
        };
        HeightmapGenAPI.BlenderSettings blenderSettings = new HeightmapGenAPI.BlenderSettings
        {
            blendingRadius = blendingRadius,
            edgeSamplingRadius = edgeSamplingRadius
        };

        int generationWorkerCount = workerAmount;

        try
        {
            yield return null;

            while (generationSession != null && !generationSession.Completion.IsCompleted)
                yield return null;
            ReleaseCompletedSession();

            if (presetError != null)
            {
                Debug.LogException(presetError);
                yield break;
            }
            if (generationChunkObject == null)
            {
                Debug.LogError("No chunk object assigned!");
                yield break;
            }

            if (generationType == GeneratorType.BPGenerator &&
                (resolvedBPModelPath == null || !File.Exists(resolvedBPModelPath)))
            {
                ClearModelResolutionRequirement();
                Debug.LogError($"BP Generator ONNX model not found: {resolvedBPModelPath ?? "(empty path)"}");
                yield break;
            }

            if (generationType == GeneratorType.ModelErosion &&
                (resolvedErosionModelPath == null || !File.Exists(resolvedErosionModelPath)))
            {
                ClearModelResolutionRequirement();
                Debug.LogError($"Model erosion ONNX model not found: {resolvedErosionModelPath ?? "(empty path)"}");
                yield break;
            }

            string selectedModelPath = generationType == GeneratorType.BPGenerator ? resolvedBPModelPath
                : generationType == GeneratorType.ModelErosion ? resolvedErosionModelPath
                : null;
            if (selectedModelPath != null)
            {
                Task<HeightmapGenAPI.GeneratorRequirements> requirementsQuery =
                    TerrainGenerationSession.QueryModelRequirementsAsync(selectedModelPath);
                while (!requirementsQuery.IsCompleted)
                {
                    yield return null;
                }

                HeightmapGenAPI.GeneratorRequirements requirements = default;
                Exception requirementsError = null;
                try
                {
                    requirements = requirementsQuery.GetAwaiter().GetResult();
                }
                catch (Exception exception)
                {
                    requirementsError = exception;
                }
                if (requirementsError != null)
                {
                    ClearModelResolutionRequirement();
                    Debug.LogException(requirementsError);
                    yield break;
                }

                string rawModelPath = generationType == GeneratorType.BPGenerator
                    ? generationBPModelPath
                    : generationErosionModelPath;
                bool requirementChanged = modelResolutionRequirement != requirements.resolution ||
                                          modelResolutionGenerator != generationType ||
                                          !string.Equals(modelResolutionPath, rawModelPath, StringComparison.Ordinal);
                bool resolutionChanged = resolution != requirements.resolution;
                modelResolutionGenerator = generationType;
                modelResolutionPath = rawModelPath;
                modelResolutionRequirement = requirements.resolution;

                if (resolutionChanged)
                {
                    resolution = requirements.resolution;
                    commonSettings.resolution = requirements.resolution;
                }
                if (requirementChanged || resolutionChanged)
                {
                    ModelResolutionRequirementChanged?.Invoke(requirements.resolution);
                }
            }

            try
            {
                generationSession = new TerrainGenerationSession(generationType, commonSettings, erosionSettings,
                    bpSettings, modelErosionSettings, generationUsesBlender, blenderSettings,
                    filterSettings,
                    generationChunkCount.x, generationChunkCount.y,
                    generationWorkerCount, preset);
            }
            catch (Exception exception)
            {
                Debug.LogException(exception);
            }
            if (generationSession == null) yield break;

            generationTimer.Start();
            var run = generationSession;
            while (true)
            {
                if (run.TryTake(out var result))
                {
                    ApplyResult(result, generationChunkObject, commonSettings, generationScale, preset);
                    yield return null;
                }
                else if (run.Completion.IsCompleted)
                {
                    if (run.TryTake(out var lastResult))
                    {
                        ApplyResult(lastResult, generationChunkObject, commonSettings, generationScale, preset);
                        yield return null;
                        continue;
                    }
                    ReleaseCompletedSession();
                    break;
                }
                else
                {
                    yield return null;
                }
            }
        }
        finally
        {
            if (version == numberOfGeneration)
            {
                generationSession?.Cancel();
                generationTimer.Stop();

                IsGenerating = false;
                generationCoroutine = null;

            }
        }
    }

    private static string ResolveModelPath(string modelPath)
    {
        if (string.IsNullOrWhiteSpace(modelPath)) return null;
        return Path.IsPathRooted(modelPath)
            ? modelPath
            : Path.Combine(Application.streamingAssetsPath, modelPath);
    }

    private void ApplyResult(TerrainGenerationSession.Result result, GameObject prefab,
        HeightmapGenAPI.CommonSettings settings, float spacing, TerrainPreset preset)
    {
        float x = result.X, z = result.Y;
        if (preset != null)
        {
            if (CompletedChunkCount == 0)
            {
                ClearChunks();
                ResetTerrainStatistics();
                displayedResolution = settings.resolution;
                displayedSpacing = spacing;
            }
            // The sample origin changes the landscape, never its position in the frame.
            x = result.X - preset.Window.StartX - 0.5f * preset.Window.Width;
            z = result.Y - preset.Window.StartY - 0.5f * preset.Window.Height;
        }
        Vector3 chunkOffset = new Vector3(x * (settings.resolution - 1) * spacing, 0,
            z * (settings.resolution - 1) * spacing);
        GameObject instance = Instantiate(prefab, chunkOffset, Quaternion.identity, transform);
        spawnedChunks.Add(instance);
        if (instance.TryGetComponent<Chunk>(out var chunk))
        {
            chunk.generateMesh(result.Pixels, settings.resolution, settings.resolution,
                spacing, settings.amplitude, result.Stride, result.LayerMask);
            if (preset != null) chunk.SetPresetHeight(PresetHeight);
            ChunkGenerated?.Invoke(chunk);
        }
        if (preset != null)
        {
            displayedPreset.Add((chunk, result));
            CollectScaledStatistics(result.Pixels, settings.resolution, spacing, result.Stride, PresetHeight);
        }
        else CollectTerrainStatistics(result.Pixels, settings.resolution, spacing, result.Stride);
        CompletedChunkCount++;
    }

    private void CollectTerrainStatistics(float[] pixels, int size, float spacing, int stride)
        => CollectScaledStatistics(pixels, size, spacing, stride, 1f);

    private void CollectScaledStatistics(float[] pixels, int size, float spacing, int stride, float verticalScale)
    {
        for (int index = 0; index < size * size; index++)
        {
            float height = pixels[index * stride] * verticalScale;
            if (!HasHeightStatistics || height > HighestHeight) HighestHeight = height;
            if (!HasHeightStatistics || height < LowestHeight) LowestHeight = height;
            sampleHeightSum += height;
            sampleCount++;
            HasHeightStatistics = true;
        }

        if (spacing != 0f)
        {
            for (int x = 0; x < size - 1; x++)
            {
                for (int y = 0; y < size - 1; y++)
                {
                    int index = x * size + y;
                    double h00 = pixels[index * stride] * verticalScale;
                    double h01 = pixels[(index + 1) * stride] * verticalScale;
                    double h10 = pixels[(index + size) * stride] * verticalScale;
                    double h11 = pixels[(index + size + 1) * stride] * verticalScale;
                    AddTrianglesStatistics(h00, h01, h10, (h10 - h00) / spacing, (h01 - h00) / spacing);
                    AddTrianglesStatistics(h10, h01, h11, (h11 - h01) / spacing, (h11 - h10) / spacing);
                }
            }
        }

        AverageHeight = triangleCount > 0 ? triangleHeightSum / triangleCount
            : sampleCount > 0 ? sampleHeightSum / sampleCount : 0.0;
        AverageSlope = triangleCount > 0 ? slopeSum / triangleCount : 0.0;
    }

    private void AddTrianglesStatistics(double a, double b, double c, double gradientX, double gradientY)
    {
        double slope = Math.Atan(Math.Sqrt(gradientX * gradientX + gradientY * gradientY)) * (180.0 / Math.PI);
        triangleHeightSum += (a + b + c) / 3.0;
        slopeSum += slope;
        triangleCount++;
        if (slope > MaximumSlope) MaximumSlope = slope;
    }

    private void OnDisable()
    {
        StopGeneration();
        ClearChunks();
    }

    private void Shutdown()
    {
        StopGeneration();
        ReleaseCompletedSession();
        ClearChunks();
    }

#if UNITY_EDITOR
    private void OnPlayModeStateChanged(UnityEditor.PlayModeStateChange state)
    {
        if (state == UnityEditor.PlayModeStateChange.ExitingPlayMode) Shutdown();
    }
#endif

    private void OnDestroy()
    {
#if UNITY_EDITOR
        UnityEditor.AssemblyReloadEvents.beforeAssemblyReload -= Shutdown;
        UnityEditor.EditorApplication.playModeStateChanged -= OnPlayModeStateChanged;
#endif
        Shutdown();
    }
}

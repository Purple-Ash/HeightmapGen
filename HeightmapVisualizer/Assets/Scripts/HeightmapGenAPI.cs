using System;
using System.Runtime.InteropServices;

public static class HeightmapGenAPI
{
    private const string DLL_NAME = "HeightmapGen";
    public const uint RidgeMapLayer = 1u;

    [StructLayout(LayoutKind.Sequential)]
    public struct CommonSettings
    {
        public ulong seed;
        public float scale;
        public float amplitude;
        public int resolution;
        [MarshalAs(UnmanagedType.I1)]
        public bool cacheable;
        public uint requestedLayers;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct HydraulicErosionSettings
    {
        public int seed;
        public int numIterations;
        public int erosionRadius;
        public int maxDropletLifetime;
        public int padding;
        public float inertia;
        public float sedimentCapacityFactor;
        public float minSedimentCapacity;
        public float erodeSpeed;
        public float depositSpeed;
        public float evaporateSpeed;
        public float gravity;
        public float initialSpeed;
        public float initialWaterVolume;
        public IntPtr baseGeneratorImpl;

        public static HydraulicErosionSettings Default => new HydraulicErosionSettings
        {
            seed = 0,
            numIterations = 10,
            erosionRadius = 3,
            maxDropletLifetime = 30,
            inertia = 0.05f,
            padding = 30,
            sedimentCapacityFactor = 4.0f,
            minSedimentCapacity = 0.01f,
            erodeSpeed = 0.3f,
            depositSpeed = 0.3f,
            evaporateSpeed = 0.01f,
            gravity = 4.0f,
            initialSpeed = 1.0f,
            initialWaterVolume = 1.0f,
            baseGeneratorImpl = IntPtr.Zero
        };
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct ErosionFilterSettings
    {
        public IntPtr baseGeneratorImpl;
        public float erosionScale;
        public float strength;
        public float gullyWeight;
        public float detail;
        public float ridgeRounding;
        public float creaseRounding;
        public float inputRounding;
        public float octaveRounding;
        public float inputOnset;
        public float gullyOnset;
        public float ridgeInputOnset;
        public float ridgeGullyOnset;
        public float assumedSlope;
        public float assumedSlopeMix;
        public float cellScale;
        public float normalization;
        public int octaves;
        public float gain;
        public float lacunarity;
        public float valleyAltitude;
        public float peakAltitude;
        public float heightOffset;
        public float heightOffsetFade;
        public int outputMode;

        public static ErosionFilterSettings Default => new ErosionFilterSettings
        {
            erosionScale = 0.15f,
            strength = 0.22f,
            gullyWeight = 0.5f,
            detail = 1.5f,
            ridgeRounding = 0.1f,
            creaseRounding = 0.0f,
            inputRounding = 0.1f,
            octaveRounding = 2.0f,
            inputOnset = 1.25f,
            gullyOnset = 1.25f,
            ridgeInputOnset = 2.8f,
            ridgeGullyOnset = 1.5f,
            assumedSlope = 0.7f,
            assumedSlopeMix = 1.0f,
            cellScale = 0.7f,
            normalization = 0.5f,
            octaves = 5,
            gain = 0.5f,
            lacunarity = 2.0f,
            valleyAltitude = 0.2f,
            peakAltitude = 0.8f,
            heightOffset = 0.0f,
            heightOffsetFade = 0.0f,
            outputMode = 0
        };
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct BlenderSettings
    {
        public int blendingRadius;
        public int edgeSamplingRadius;
        public IntPtr baseGeneratorImpl;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Ansi)]
    public struct BPGeneratorSettings
    {
        [MarshalAs(UnmanagedType.LPUTF8Str)]
        public string modelPath;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Ansi)]
    public struct ModelErosionSettings
    {
        public IntPtr baseGeneratorImpl;
        [MarshalAs(UnmanagedType.LPUTF8Str)]
        public string modelPath;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct GeneratorRequirements
    {
        public int resolution;
    }

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi)]
    public static extern IntPtr smokeTest([MarshalAs(UnmanagedType.LPStr)] string data);

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr createContext(int workerCount);

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl)]
    public static extern void destroyContext(IntPtr ctx);

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr createPerlinGenerator(IntPtr ctx, CommonSettings commonSettings);

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr createBrownianPerlinGenerator(IntPtr ctx, CommonSettings commonSettings);

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr createBPGenerator(IntPtr ctx, CommonSettings commonSettings, BPGeneratorSettings bpSettings);

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr createModelErosionGenerator(IntPtr ctx, CommonSettings settings, ModelErosionSettings modelErosionSettings);

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr createHydraulicErosionGenerator(IntPtr ctx, CommonSettings commonSettings, HydraulicErosionSettings erosionSettings);

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr createErosionFilterGenerator(IntPtr ctx, CommonSettings commonSettings, ErosionFilterSettings erosionSettings);

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr createBlenderGenerator(IntPtr ctx, CommonSettings commonSettings, BlenderSettings blenderSettings);

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi)]
    [return: MarshalAs(UnmanagedType.I1)]
    public static extern bool queryModelRequirements(IntPtr ctx,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string modelPath, out GeneratorRequirements requirements);

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl)]
    public static extern void destroyGenerator(IntPtr generator);

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl)]
    public static extern void getChunk(IntPtr generator, int x, int y, [Out] float[] buffer);

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl)]
    public static extern float getPoint(IntPtr generator, int x, int y);

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl)]
    public static extern void getPointData(IntPtr generator, int x, int y, [Out] float[] buffer);

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl)]
    public static extern int getOutputStride(IntPtr generator);

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl)]
    public static extern uint getOutputLayerMask(IntPtr generator);

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl)]
    public static extern void requestChunk(IntPtr generator, int x, int y);

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl)]
    public static extern void requestPoint(IntPtr generator, int x, int y);

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl)]
    [return: MarshalAs(UnmanagedType.I1)]
    public static extern bool probeChunk(IntPtr generator, int x, int y, [Out] float[] buffer);

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl)]
    [return: MarshalAs(UnmanagedType.I1)]
    public static extern bool probePoint(IntPtr generator, int x, int y, out float point);

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl)]
    public static extern void cleanChunkFromCache(IntPtr generator, int x, int y);

    [DllImport(DLL_NAME, CallingConvention = CallingConvention.Cdecl)]
    public static extern void clearAllCache(IntPtr generator);

    public static string PtrToString(IntPtr ptr)
    {
        return Marshal.PtrToStringAnsi(ptr);
    }
}

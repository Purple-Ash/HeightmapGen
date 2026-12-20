using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;

// Immutable input for one generation. Resolve paths and read the file before
// queuing work so a later Save/Apply cannot change a running graph.
internal sealed class TerrainPreset
{
    [StructLayout(LayoutKind.Sequential)]
    internal struct Grid
    {
        public int Resolution, Width, Height, StartX, StartY, Ridge, BlendRadius, SamplingRadius;
    }

    private const string Library = "HeightmapGen";
    private const int ErrorSize = 1024;
    private readonly string json;
    internal string Json => json;
    private readonly string modelDirectory;
    internal readonly Grid Window;

    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
    [return: MarshalAs(UnmanagedType.I1)]
    private static extern bool readTerrainPresetGrid(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string text, out Grid grid, [Out] byte[] error, int capacity);

    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
    private static extern IntPtr createTerrainPreset(IntPtr context,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string text,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string directory, int resolution,
        [MarshalAs(UnmanagedType.I1)] bool ridge, [MarshalAs(UnmanagedType.I1)] bool cache,
        [Out] byte[] error, int capacity);

    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
    [return: MarshalAs(UnmanagedType.I1)]
    private static extern bool readTerrainPresetChunk(IntPtr output, int x, int y,
        [Out] float[] buffer, int count, [Out] byte[] error, int capacity);

    private static string Message(byte[] buffer) => Encoding.UTF8.GetString(buffer).TrimEnd('\0');

    internal TerrainPreset(string path, string streamingAssets)
    {
        if (string.IsNullOrWhiteSpace(path)) throw new ArgumentException("Choose a terrain graph JSON file.");
        modelDirectory = streamingAssets;
        string file = Path.IsPathRooted(path) ? path : Path.Combine(streamingAssets, "Presets", path);
        json = File.ReadAllText(file);
        if (json.IndexOf('\0') >= 0) throw new InvalidDataException("Unexpected null in graph JSON");
        byte[] error = new byte[ErrorSize];
        try
        {
            if (!readTerrainPresetGrid(json, out Window, error, error.Length))
                throw new InvalidDataException(file + " — " + Message(error));
        }
        catch (EntryPointNotFoundException ex)
        {
            throw new InvalidOperationException("Rebuild HeightmapGen with terrain preset support and restart Unity.", ex);
        }
    }

    internal IntPtr Create(IntPtr context, bool cache)
    {
        byte[] error = new byte[ErrorSize];
        IntPtr result = createTerrainPreset(context, json, modelDirectory, Window.Resolution,
            Window.Ridge != 0, cache, error, error.Length);
        if (result == IntPtr.Zero) throw new InvalidDataException(Message(error));
        return result;
    }

    internal static void Read(IntPtr output, int x, int y, float[] pixels)
    {
        byte[] error = new byte[ErrorSize];
        if (!readTerrainPresetChunk(output, x, y, pixels, pixels.Length, error, error.Length))
            throw new InvalidDataException($"Chunk ({x}, {y}) — {Message(error)}");
    }
}

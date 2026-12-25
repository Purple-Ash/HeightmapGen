using System;
using System.IO;
using System.Collections.Generic;
using System.Globalization;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;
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

    internal readonly struct Input
    {
        internal readonly string Name, Type, Default;
        internal Input(JToken field)
        {
            Name = (string)field["name"];
            Type = (string)field["type"];
            Default = (field["value"] ?? field["default"])?.ToString(Formatting.None);
            if (string.IsNullOrEmpty(Name) || !TryParse(Default, out _))
                throw new InvalidDataException("Invalid graph input " + Name);
        }

        internal bool TryParse(string text, out JToken number)
        {
            number = null;
            if (Type == "int" && long.TryParse(text, NumberStyles.Integer, CultureInfo.InvariantCulture, out long i))
                number = new JValue(i);
            if (Type == "float" && double.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out double d)
                && Math.Abs(d) <= float.MaxValue)
                number = new JValue(d);
            return number != null;
        }
    }

    [Serializable]
    internal sealed class Overrides
    {
        [Serializable]
        private sealed class Entry
        {
            public string file, name, type, value;
        }

        // Strings preserve 64-bit seeds through Unity profile serialization.
#if UNITY_5_3_OR_NEWER
        [UnityEngine.SerializeField]
#endif
        private List<Entry> entries = new List<Entry>();

        private Entry Find(string file, Input input) => entries.Find(e =>
            e.file == file && e.name == input.Name && e.type == input.Type);

        internal string Get(string file, Input input) => Find(file, input)?.value;

        internal void Set(string file, Input input, string value)
        {
            var entry = Find(file, input);
            if (string.IsNullOrEmpty(value)) { entries.Remove(entry); return; }
            if (!input.TryParse(value, out var number)) throw new InvalidDataException("Invalid input " + input.Name);
            if (entry == null)
            {
                entry = new Entry { file = file, name = input.Name, type = input.Type };
                entries.Add(entry);
            }
            entry.value = number.ToString(Formatting.None);
        }

        internal string Apply(string file, string source)
        {
            if (!entries.Exists(e => e.file == file)) return source;
            var graph = JObject.Parse(source);
            foreach (var field in Fields(graph))
            {
                var input = new Input(field);
                string value = Get(file, input);
                if (value == null) continue;
                if (!input.TryParse(value, out var number)) throw new InvalidDataException("Invalid input " + input.Name);
                field["value"] = number;
            }
            return graph.ToString(Formatting.None);
        }
    }

    private static IEnumerable<JToken> Fields(JObject graph)
    {
        foreach (var node in graph["nodes"] ?? throw new InvalidDataException("Missing graph nodes"))
            if ((string)node["type"] == "input")
                foreach (var field in node["fields"] ?? throw new InvalidDataException("Missing input fields"))
                    yield return field;
    }

    internal static List<Input> Inputs(string path, string streamingAssets)
    {
        var result = new List<Input>();
        foreach (var field in Fields(JObject.Parse(File.ReadAllText(FilePath(path, streamingAssets)))))
            result.Add(new Input(field));
        return result;
    }

    internal static string FilePath(string path, string streamingAssets) =>
        Path.IsPathRooted(path) ? path : Path.Combine(streamingAssets, "Presets", path);

    internal TerrainPreset(string path, string streamingAssets, Overrides overrides = null)
    {
        if (string.IsNullOrWhiteSpace(path)) throw new ArgumentException("Choose a terrain graph JSON file.");
        modelDirectory = streamingAssets;
        string file = FilePath(path, streamingAssets);
        string source = File.ReadAllText(file);
        json = overrides?.Apply(path, source) ?? source;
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

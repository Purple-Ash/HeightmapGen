#if UNITY_EDITOR
using System;
using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEngine;

[CustomEditor(typeof(TerrainGen))]
internal sealed class TerrainGraphInputEditor : GraphInputInspector
{
    public override void OnInspectorGUI()
    {
        serializedObject.Update();
        if (serializedObject.FindProperty("generatorType").intValue != (int)TerrainGen.GeneratorType.GraphPreset)
        {
            DrawDefaultInspector();
            return;
        }

        DrawPropertiesExcluding(serializedObject, "m_Script", "seed");
        serializedObject.ApplyModifiedProperties();
        var terrain = (TerrainGen)target;
        string file = serializedObject.FindProperty("presetFile").stringValue;
        DrawGraph(file, "Graph inputs", terrain.GraphInputs);
    }
}

[CustomEditor(typeof(ResearchCaptureProfile))]
internal sealed class ResearchProfileInputEditor : GraphInputInspector
{
    public override void OnInspectorGUI()
    {
        var profile = (ResearchCaptureProfile)target;
        foreach (string file in profile.generators)
            if (!string.IsNullOrWhiteSpace(file))
                DrawGraph(file, file, profile.inputs);

        serializedObject.Update();
        DrawPropertiesExcluding(serializedObject, "m_Script", "inputs");
        serializedObject.ApplyModifiedProperties();
    }
}

internal abstract class GraphInputInspector : Editor
{
    private readonly Dictionary<string, (DateTime stamp, List<TerrainPreset.Input> fields, string error)> cache = new();

    protected void DrawGraph(string file, string label, TerrainPreset.Overrides overrides)
    {
        try
        {
            string path = TerrainPreset.FilePath(file, Application.streamingAssetsPath);
            DateTime stamp = File.GetLastWriteTimeUtc(path);
            if (!cache.TryGetValue(path, out var item) || item.stamp != stamp)
            {
                try { item = (stamp, TerrainPreset.Inputs(file, Application.streamingAssetsPath), null); }
                catch (Exception ex) { item = (stamp, null, ex.Message); }
                cache[path] = item;
            }
            if (item.error != null) EditorGUILayout.HelpBox(item.error, MessageType.Warning);
            else if (item.fields.Count > 0)
            {
                EditorGUILayout.LabelField(label, EditorStyles.boldLabel);
                DrawInputs(file, item.fields, overrides, target);
            }
        }
        catch (ArgumentException ex) { EditorGUILayout.HelpBox(ex.Message, MessageType.Warning); }
    }

    internal static void DrawInputs(string file, List<TerrainPreset.Input> fields,
        TerrainPreset.Overrides overrides, UnityEngine.Object owner = null)
    {
        foreach (var input in fields)
        {
            using var row = new EditorGUILayout.HorizontalScope();
            GUILayout.Space(16);
            string custom = overrides.Get(file, input);
            EditorGUILayout.LabelField(new GUIContent(input.Name + " (" + input.Type + ")",
                "Saved value " + input.Default), GUILayout.MinWidth(45));
            EditorGUI.BeginChangeCheck();
            string value = EditorGUILayout.DelayedTextField(custom ?? input.Default, GUILayout.MinWidth(58), GUILayout.MaxWidth(145));
            bool edit = EditorGUI.EndChangeCheck();
            using (new EditorGUI.DisabledScope(custom == null))
                if (GUILayout.Button("Reset", EditorStyles.miniButton, GUILayout.Width(48)))
                {
                    value = "";
                    edit = GUI.changed = true;
                }
            if (!edit) continue;
            if (value.Length != 0 && !input.TryParse(value, out _))
            {
                Debug.LogWarning($"Expected {input.Type} for {file} input {input.Name}.");
                continue;
            }
            if (owner) Undo.RecordObject(owner, "Change graph input");
            overrides.Set(file, input, value);
            if (owner is TerrainGen terrain) PrefabUtility.RecordPrefabInstancePropertyModifications(terrain);
            if (owner is ResearchCaptureProfile) EditorUtility.SetDirty(owner);
        }
    }
}
#endif

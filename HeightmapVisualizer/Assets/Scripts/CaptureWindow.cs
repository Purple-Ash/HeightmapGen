#if UNITY_EDITOR
using System;
using UnityEditor;
using UnityEngine;

// Working copy of a profile asset, with the toolbar and messages both capture windows share.
public abstract class CaptureWindow<T> : EditorWindow where T : ScriptableObject
{
    [SerializeField] protected T settings;
    [SerializeField] protected T saved;
    protected Vector2 scroll;
    protected string result, message;
    protected MessageType level;

    protected abstract string Kind { get; }
    protected abstract string DefaultFileName { get; }
    protected virtual T CreateDefaults() => CreateInstance<T>();
    protected virtual void BeforeSave(T copy) { }
    protected virtual void AfterLoad() { }

    protected void OnDestroy()
    {
        if (settings && !EditorUtility.IsPersistent(settings)) DestroyImmediate(settings);
    }

    protected void Load(T asset)
    {
        DestroyImmediate(settings);
        saved = asset;
        settings = asset ? Instantiate(asset) : CreateDefaults();
        message = null;
        AfterLoad();
    }

    private void Save()
    {
        string path = EditorUtility.SaveFilePanelInProject($"Save {Kind} profile",
            saved ? saved.name : DefaultFileName, "asset", "Choose a profile path in Assets.");
        if (string.IsNullOrEmpty(path)) return;
        var copy = Instantiate(settings);
        BeforeSave(copy);
        var asset = CaptureUtilities.SaveProfile(copy, path, Kind);
        if (asset) saved = asset;
        else EditorUtility.DisplayDialog("Cannot save profile", $"Choose a new file or a {Kind} profile.", "OK");
    }

    protected void DrawToolbar(Action extraButtons = null)
    {
        using var row = new EditorGUILayout.HorizontalScope(EditorStyles.toolbar);
        var selected = (T)EditorGUILayout.ObjectField(saved, typeof(T), false);
        if (selected != saved) { Load(selected); GUIUtility.ExitGUI(); }
        using (new EditorGUI.DisabledScope(!saved))
            if (GUILayout.Button("Reload", EditorStyles.toolbarButton)) Load(saved);
        if (GUILayout.Button("Save profile…", EditorStyles.toolbarButton)) { Save(); GUIUtility.ExitGUI(); }
        extraButtons?.Invoke();
    }

    protected void Attempt(Action work, string cancelled)
    {
        try { work(); }
        catch (OperationCanceledException) { (message, level) = (cancelled, MessageType.Warning); }
        catch (Exception ex)
        {
            Debug.LogException(ex);
            (message, level) = (ex.Message, MessageType.Error);
        }
    }
}
#endif

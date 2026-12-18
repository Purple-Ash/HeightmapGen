using System;
using UnityEngine;

[AddComponentMenu("Terrain/Erosion Landscape Visualization")]
public sealed class ErosionLandscapeVisualization : TerrainVisualization
{
    [Min(0.001f)][SerializeField] private float textureScale = 0.075f;
    [Range(0f, 1f)][SerializeField] private float rockSlope = 0.38f;
    [Range(0f, 1f)][SerializeField] private float snowLine = 0.82f;
    [Range(0f, 1f)][SerializeField] private float drainageStrength = 0.7f;
    [Range(0f, 1f)][SerializeField] private float crestStrength = 0.16f;

    private Material material;
    protected override string DefaultName => "Erosion Landscape";

    public override void Apply(TerrainVisualizationContext context)
    {
        if (context.Renderer == null) return;
        if (material == null)
        {
            Shader shader = Resources.Load<Shader>("ErosionLandscape");
            if (shader == null) throw new InvalidOperationException("ErosionLandscape shader is missing from Resources.");
            material = new Material(shader) { hideFlags = HideFlags.DontSave };
        }

        context.Renderer.sharedMaterial = material;
        TerrainGen terrain = context.Transform.GetComponentInParent<TerrainGen>();
        context.Properties.SetFloat("_Amplitude", Mathf.Max(Mathf.Abs(context.Amplitude), 0.0001f));
        context.Properties.SetFloat("_TextureScale", Mathf.Max(textureScale, 0.001f));
        context.Properties.SetFloat("_RockSlope", rockSlope);
        context.Properties.SetFloat("_SnowLine", snowLine);
        context.Properties.SetFloat("_DrainageStrength", drainageStrength);
        context.Properties.SetFloat("_CrestStrength", crestStrength);
        context.Properties.SetFloat("_UseRidgeMap",
            context.HasRidgeMap && (terrain == null || terrain.VisualizeRidgeMapLayer) ? 1f : 0f);
        context.ApplyProperties();
    }

    private void OnDestroy()
    {
        if (material != null) Destroy(material);
    }
}

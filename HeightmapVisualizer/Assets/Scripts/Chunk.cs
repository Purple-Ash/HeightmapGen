using System.Collections.Generic;
using UnityEngine;

public class Chunk : MonoBehaviour
{
    public enum ColoringMode
    {
        None,
        Height
    }

    [SerializeField] private ColoringMode coloringMode = ColoringMode.Height;

    private Mesh generatedMesh;
    private float generationAmplitude;
    private float? originalScaleY;
    private float heightScale = 1f;
    private bool hasRidgeMap;
    private TerrainVisualization activeVisualization;
    private TerrainVisualizationContext visualizationContext;

    Color colorByHeight(Vector3 vertex)
    {
        return new Color(vertex.y / 2, 1.0f - vertex.y / 2, 0.0f, 1.0f);
    }

    Color colorVerticies(Vector3 vertex, ColoringMode mode, float amplitude)
    {
        return mode switch
        {
            ColoringMode.Height => colorByHeight(new Vector3(vertex.x, vertex.y / amplitude, vertex.z)),
            _ => new Color(1.0f, 1.0f, 1.0f, 1.0f)
        };
    }

    public void generateMesh(float[] newMeshData, int sizeX, int sizeY, float scale,
        float amplitude, int stride = 1, uint layerMask = 0)
    {
        if (stride < 1 || newMeshData == null || newMeshData.Length != sizeX * sizeY * stride)
            throw new System.ArgumentException("Terrain pixel buffer has an invalid stride or length.");
        TerrainVisualization previousVisualization = activeVisualization;
        ReleaseVisualization();
        generationAmplitude = amplitude;
        hasRidgeMap = (layerMask & HeightmapGenAPI.RidgeMapLayer) != 0;
        Mesh newMesh = new Mesh();
        if (generatedMesh != null)
        {
            Destroy(generatedMesh);
        }
        generatedMesh = newMesh;
        newMesh.indexFormat = UnityEngine.Rendering.IndexFormat.UInt32;

        int gridX = sizeX;
        int gridY = sizeY;
        int totalVertices = gridX * gridY;

        Vector3[] vertices = new Vector3[totalVertices];
        Color[] colors = new Color[totalVertices];
        Vector2[] UVs = new Vector2[totalVertices];
        Vector2[] ridgeUVs = new Vector2[totalVertices];
        List<int> triangles = new List<int>((gridX - 1) * (gridY - 1) * 6);

        for (int i = 0; i < gridX; i++)
        {
            for (int j = 0; j < gridY; j++)
            {
                int index = i * gridY + j;

                float height = newMeshData[index * stride];
                float ridge = hasRidgeMap ? newMeshData[index * stride + 1] : 0f;

                // Position vertices using the world scale factor
                Vector3 newVertex = new Vector3(i * scale, height, j * scale);

                vertices[index] = newVertex;
                colors[index] = colorVerticies(newVertex, coloringMode, amplitude);

                float u = (gridX > 1) ? (float)i / (gridX - 1) : 0.0f;
                float v = (gridY > 1) ? (float)j / (gridY - 1) : 0.0f;
                UVs[index] = new Vector2(u, v);
                ridgeUVs[index] = new Vector2(ridge, 0f);

                if (i < gridX - 1 && j < gridY - 1)
                {
                    int current = i * gridY + j;
                    int right = (i + 1) * gridY + j;
                    int top = i * gridY + (j + 1);
                    int topRight = (i + 1) * gridY + (j + 1);

                    triangles.Add(current);
                    triangles.Add(top);
                    triangles.Add(right);

                    triangles.Add(right);
                    triangles.Add(top);
                    triangles.Add(topRight);
                }
            }
        }

        newMesh.vertices = vertices;
        newMesh.colors = colors;
        newMesh.uv = UVs;
        newMesh.uv2 = ridgeUVs;
        newMesh.triangles = triangles.ToArray();

        newMesh.RecalculateNormals();
        newMesh.RecalculateBounds();

        if (TryGetComponent<MeshFilter>(out var filter))
        {
            filter.mesh = newMesh;
        }

        if (TryGetComponent<MeshCollider>(out var collider))
        {
            collider.sharedMesh = newMesh;
        }
        ApplyVisualization(previousVisualization);
    }

    public void SetPresetHeight(float scale)
    {
        if (heightScale == scale) return;
        Vector3 size = transform.localScale;
        originalScaleY ??= size.y;
        heightScale = scale;
        size.y = originalScaleY.Value * scale;
        transform.localScale = size;
        // The collider follows the transform. Refresh slope colors and shader amplitude.
        if (activeVisualization != null) ApplyVisualization(activeVisualization);
    }

    public void ApplyVisualization(TerrainVisualization visualization)
    {
        ReleaseVisualization();
        if (visualization == null || generatedMesh == null) return;

        if (visualizationContext == null)
        {
            visualizationContext = new TerrainVisualizationContext(
                generatedMesh, GetComponent<Renderer>(), transform, generationAmplitude, hasRidgeMap, heightScale);
        }
        activeVisualization = visualization;
        try
        {
            visualization.Apply(visualizationContext);
        }
        catch (System.Exception exception)
        {
            Debug.LogException(exception, this);
            ReleaseVisualization();
        }
    }

    private void ReleaseVisualization()
    {
        if (visualizationContext == null) return;
        try
        {
            if (activeVisualization != null) activeVisualization.Release(visualizationContext);
        }
        catch (System.Exception exception)
        {
            Debug.LogException(exception, this);
        }
        finally
        {
            visualizationContext.Reset();
            visualizationContext = null;
            activeVisualization = null;
        }
    }


    private void OnDestroy()
    {
        ReleaseVisualization();

        if (generatedMesh != null)
        {
            Destroy(generatedMesh);
        }
    }
}

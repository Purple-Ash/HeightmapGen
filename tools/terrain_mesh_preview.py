"""Small software-rendered terrain mesh for the graph editor's rotating preview."""

from __future__ import annotations

import math
from PIL import Image, ImageDraw


def view_radius(scaled_span: float) -> float:
    """Keep a fixed camera until tall peaks need more space on both axes."""
    return max(1.65, 1.0 + 0.45 * scaled_span)


class TerrainMesh:
    def __init__(self, heights: list[float], samples: int) -> None:
        self.heights = heights
        self.samples = samples
        low, high = min(heights), max(heights)
        self.midpoint = (low + high) * 0.5
        self.span = high - low
        self._shaded_scale = None
        self.colors: list[tuple[int, int, int]] = []

    def _shade(self, vertical_scale: float) -> None:
        self.colors.clear()
        samples, heights = self.samples, self.heights
        step = 2.0 / (samples - 1)
        light = (-0.45, 0.82, -0.35)
        for row in range(samples - 1):
            for col in range(samples - 1):
                a = heights[row * samples + col]
                b = heights[row * samples + col + 1]
                c = heights[(row + 1) * samples + col]
                d = heights[(row + 1) * samples + col + 1]
                dx = ((b + d) - (a + c)) * vertical_scale / (2 * step)
                dz = ((c + d) - (a + b)) * vertical_scale / (2 * step)
                length = math.sqrt(dx * dx + dz * dz + 1.0)
                lighting = max(0.0, (-dx * light[0] + light[1] - dz * light[2]) / length)
                altitude = min(1.0, max(0.0, (a + b + c + d) * 0.25))
                shade = 0.46 + 0.54 * lighting
                base = (79 + 139 * altitude, 94 + 126 * altitude, 84 + 136 * altitude)
                self.colors.append(tuple(round(value * shade) for value in base))
        self._shaded_scale = vertical_scale

    @classmethod
    def from_image(cls, image: Image.Image, samples: int = 97) -> "TerrainMesh":
        """Use height only. RGB graph previews keep height in the red channel."""
        height = image.getchannel("R") if image.mode == "RGB" else image
        reduced = height.resize((samples, samples), Image.Resampling.BILINEAR)
        values = [float(value) for value in reduced.getdata()]
        return cls(values, samples)

    def render(self, size: int, angle: float, vertical_scale: float = 1.0) -> Image.Image:
        if vertical_scale != self._shaded_scale:
            self._shade(vertical_scale)
        size = max(80, size)
        image = Image.new("RGB", (size, size), (238, 241, 245))
        draw = ImageDraw.Draw(image)
        cosine, sine = math.cos(angle), math.sin(angle)
        elevation = math.radians(38)
        sin_elevation, cos_elevation = math.sin(elevation), math.cos(elevation)
        scale = size / (2 * view_radius(self.span * vertical_scale))
        base_y = -0.55 * self.span * vertical_scale
        center_x, center_y = size * 0.5, size * 0.5
        count = self.samples
        positions: list[tuple[float, float, float]] = []
        bases: list[tuple[float, float]] = []
        for row in range(count):
            z = 2.0 * row / (count - 1) - 1.0
            for col in range(count):
                x = 2.0 * col / (count - 1) - 1.0
                rotated_x = cosine * x + sine * z
                rotated_z = -sine * x + cosine * z
                height = (self.heights[row * count + col] - self.midpoint) * vertical_scale
                screen_x = center_x + scale * rotated_x
                screen_y = center_y + scale * (rotated_z * sin_elevation
                                               - height * cos_elevation)
                depth = rotated_z * cos_elevation + height * sin_elevation
                positions.append((screen_x, screen_y, depth))
                bases.append((screen_x, center_y + scale * (
                    rotated_z * sin_elevation - base_y * cos_elevation)))

        polygons: list[tuple[float, tuple[tuple[float, float], ...], tuple[int, int, int]]] = []
        for row in range(count - 1):
            for col in range(count - 1):
                a = row * count + col
                b = a + 1
                c = a + count
                d = c + 1
                corners = (positions[a], positions[b], positions[d], positions[c])
                depth = sum(point[2] for point in corners) * 0.25
                polygons.append((depth, tuple((p[0], p[1]) for p in corners),
                                 self.colors[row * (count - 1) + col]))
        for row in range(count - 1):
            for a, b in ((row * count, (row + 1) * count),
                         (row * count + count - 1, (row + 1) * count + count - 1)):
                polygons.append(self._side(positions, bases, a, b, (70, 79, 76)))
        for col in range(count - 1):
            for a, b in ((col, col + 1),
                         ((count - 1) * count + col, (count - 1) * count + col + 1)):
                polygons.append(self._side(positions, bases, a, b, (76, 82, 79)))
        for _, points, color in sorted(polygons, key=lambda item: item[0]):
            draw.polygon(points, fill=color)
        return image

    @staticmethod
    def _side(positions: list[tuple[float, float, float]],
              bases: list[tuple[float, float]], a: int, b: int,
              color: tuple[int, int, int]):
        depth = (positions[a][2] + positions[b][2]) * 0.5
        points = ((positions[a][0], positions[a][1]),
                  (positions[b][0], positions[b][1]), bases[b], bases[a])
        return depth, points, color

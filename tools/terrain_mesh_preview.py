"""Small software-rendered terrain mesh for the graph editor's rotating preview."""

from __future__ import annotations

import math
from PIL import Image, ImageDraw


class TerrainMesh:
    def __init__(self, heights: list[float], samples: int) -> None:
        self.heights = heights
        self.samples = samples
        self.colors: list[tuple[int, int, int]] = []
        step = 2.0 / (samples - 1)
        light = (-0.45, 0.82, -0.35)
        for row in range(samples - 1):
            for col in range(samples - 1):
                a = heights[row * samples + col]
                b = heights[row * samples + col + 1]
                c = heights[(row + 1) * samples + col]
                d = heights[(row + 1) * samples + col + 1]
                dx = ((b + d) - (a + c)) * 0.48 / step
                dz = ((c + d) - (a + b)) * 0.48 / step
                length = math.sqrt(dx * dx + dz * dz + 1.0)
                lighting = max(0.0, (-dx * light[0] + light[1] - dz * light[2]) / length)
                altitude = (a + b + c + d) * 0.25
                shade = 0.46 + 0.54 * lighting
                base = (79 + 139 * altitude, 94 + 126 * altitude, 84 + 136 * altitude)
                self.colors.append(tuple(round(value * shade) for value in base))

    @classmethod
    def from_image(cls, image: Image.Image, samples: int = 97) -> "TerrainMesh":
        """Use height only. RGB graph previews keep height in the red channel."""
        height = image.getchannel("R") if image.mode == "RGB" else image
        reduced = height.resize((samples, samples), Image.Resampling.BILINEAR)
        values = [float(value) for value in reduced.getdata()]
        minimum, maximum = min(values), max(values)
        span = maximum - minimum
        heights = [(value - minimum) / span if span > 0 else 0.5 for value in values]
        return cls(heights, samples)

    def render(self, size: int, angle: float) -> Image.Image:
        size = max(80, size)
        image = Image.new("RGB", (size, size), (238, 241, 245))
        draw = ImageDraw.Draw(image)
        draw.ellipse((size * 0.13, size * 0.66, size * 0.87, size * 0.91),
                     fill=(219, 224, 230))
        cosine, sine = math.cos(angle), math.sin(angle)
        elevation = math.radians(38)
        sin_elevation, cos_elevation = math.sin(elevation), math.cos(elevation)
        scale = size * 0.295
        center_x, center_y = size * 0.5, size * 0.59
        count = self.samples
        positions: list[tuple[float, float, float]] = []
        bases: list[tuple[float, float]] = []
        for row in range(count):
            z = 2.0 * row / (count - 1) - 1.0
            for col in range(count):
                x = 2.0 * col / (count - 1) - 1.0
                rotated_x = cosine * x + sine * z
                rotated_z = -sine * x + cosine * z
                height = self.heights[row * count + col] * 0.95
                screen_x = center_x + scale * rotated_x
                screen_y = center_y + scale * (rotated_z * sin_elevation
                                               - height * cos_elevation)
                depth = rotated_z * cos_elevation + height * sin_elevation
                positions.append((screen_x, screen_y, depth))
                bases.append((screen_x, center_y + scale * (
                    rotated_z * sin_elevation + 0.07 * cos_elevation)))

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

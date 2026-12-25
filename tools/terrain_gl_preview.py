"""Embedded Windows OpenGL terrain viewer with one vertex per chunk sample."""

from __future__ import annotations

from array import array
import ctypes as C
from ctypes import wintypes as W
import math
import tkinter as tk

from terrain_mesh_preview import view_radius


class PixelFormatDescriptor(C.Structure):
    _fields_ = [
        ("nSize", W.WORD), ("nVersion", W.WORD), ("dwFlags", W.DWORD),
        ("iPixelType", C.c_ubyte), ("cColorBits", C.c_ubyte),
        ("cRedBits", C.c_ubyte), ("cRedShift", C.c_ubyte),
        ("cGreenBits", C.c_ubyte), ("cGreenShift", C.c_ubyte),
        ("cBlueBits", C.c_ubyte), ("cBlueShift", C.c_ubyte),
        ("cAlphaBits", C.c_ubyte), ("cAlphaShift", C.c_ubyte),
        ("cAccumBits", C.c_ubyte), ("cAccumRedBits", C.c_ubyte),
        ("cAccumGreenBits", C.c_ubyte), ("cAccumBlueBits", C.c_ubyte),
        ("cAccumAlphaBits", C.c_ubyte), ("cDepthBits", C.c_ubyte),
        ("cStencilBits", C.c_ubyte), ("cAuxBuffers", C.c_ubyte),
        ("iLayerType", C.c_ubyte), ("bReserved", C.c_ubyte),
        ("dwLayerMask", W.DWORD), ("dwVisibleMask", W.DWORD),
        ("dwDamageMask", W.DWORD),
    ]


class TerrainGLView:
    """Fixed-function OpenGL 1.1 keeps the Tk app dependency-free on Windows."""

    def __init__(self, widget: tk.Widget) -> None:
        self.widget = widget
        self.user32 = C.windll.user32
        self.gdi = C.windll.gdi32
        self.gl = C.windll.opengl32
        self.user32.GetDC.argtypes = [W.HWND]
        self.user32.GetDC.restype = W.HDC
        self.user32.ReleaseDC.argtypes = [W.HWND, W.HDC]
        self.gdi.ChoosePixelFormat.argtypes = [W.HDC, C.POINTER(PixelFormatDescriptor)]
        self.gdi.ChoosePixelFormat.restype = C.c_int
        self.gdi.SetPixelFormat.argtypes = [W.HDC, C.c_int, C.POINTER(PixelFormatDescriptor)]
        self.gdi.SetPixelFormat.restype = W.BOOL
        self.gdi.SwapBuffers.argtypes = [W.HDC]
        self.gdi.SwapBuffers.restype = W.BOOL
        self.gl.wglCreateContext.argtypes = [W.HDC]
        self.gl.wglCreateContext.restype = W.HANDLE
        self.gl.wglMakeCurrent.argtypes = [W.HDC, W.HANDLE]
        self.gl.wglMakeCurrent.restype = W.BOOL
        self.gl.wglDeleteContext.argtypes = [W.HANDLE]
        self.gl.wglDeleteContext.restype = W.BOOL
        self._configure_gl()
        self.hwnd = widget.winfo_id()
        self.hdc = self.user32.GetDC(self.hwnd)
        self.context = None
        if not self.hdc:
            raise RuntimeError("Could not acquire terrain viewer device context")
        descriptor = PixelFormatDescriptor()
        descriptor.nSize = C.sizeof(PixelFormatDescriptor)
        descriptor.nVersion = 1
        descriptor.dwFlags = 0x25  # window, OpenGL, double buffer
        descriptor.iPixelType = 0  # RGBA
        descriptor.cColorBits = 24
        descriptor.cDepthBits = 24
        descriptor.iLayerType = 0
        pixel_format = self.gdi.ChoosePixelFormat(self.hdc, C.byref(descriptor))
        if not pixel_format or not self.gdi.SetPixelFormat(self.hdc, pixel_format,
                                                            C.byref(descriptor)):
            self.close()
            raise RuntimeError("Could not set terrain viewer pixel format")
        self.context = self.gl.wglCreateContext(self.hdc)
        if not self.context or not self.gl.wglMakeCurrent(self.hdc, self.context):
            self.close()
            raise RuntimeError("Could not create terrain viewer OpenGL context")
        self.gl.glEnable(0x0B71)  # GL_DEPTH_TEST
        self.gl.glDepthFunc(0x0203)  # GL_LEQUAL
        self.gl.glShadeModel(0x1D01)  # GL_SMOOTH
        # Transform normals along with the scaled mesh so lighting follows
        # changes in relief without rebuilding the vertex buffers.
        self.gl.glEnable(0x0B50)  # GL_LIGHTING
        self.gl.glEnable(0x4000)  # GL_LIGHT0
        self.gl.glEnable(0x0B57)  # GL_COLOR_MATERIAL
        self.gl.glEnable(0x0BA1)  # GL_NORMALIZE
        self.gl.glLightModelfv(0x0B53, (C.c_float * 4)(0.46, 0.46, 0.46, 1))
        self.gl.glLightfv(0x4000, 0x1201, (C.c_float * 4)(0.54, 0.54, 0.54, 1))
        self._light = (C.c_float * 4)(-0.45, 0.82, -0.35, 0)
        self.span = 0.0
        self.vertices: array | None = None
        self.colors: array | None = None
        self.normals: array | None = None
        self.indices: array | None = None
        self._vertex_buffer = None
        self._color_buffer = None
        self._normal_buffer = None
        self._index_buffer = None
        widget.bind("<Destroy>", self._on_destroy, add="+")

    def _configure_gl(self) -> None:
        declarations = (
            ("glEnable", [C.c_uint]), ("glDepthFunc", [C.c_uint]),
            ("glShadeModel", [C.c_uint]),
            ("glClearColor", [C.c_float, C.c_float, C.c_float, C.c_float]),
            ("glClear", [C.c_uint]),
            ("glViewport", [C.c_int, C.c_int, C.c_int, C.c_int]),
            ("glMatrixMode", [C.c_uint]), ("glLoadIdentity", []),
            ("glOrtho", [C.c_double] * 6),
            ("glScalef", [C.c_float] * 3),
            ("glRotatef", [C.c_float] * 4),
            ("glLightModelfv", [C.c_uint, C.POINTER(C.c_float)]),
            ("glLightfv", [C.c_uint, C.c_uint, C.POINTER(C.c_float)]),
            ("glNormalPointer", [C.c_uint, C.c_int, C.c_void_p]),
            ("glEnableClientState", [C.c_uint]),
            ("glVertexPointer", [C.c_int, C.c_uint, C.c_int, C.c_void_p]),
            ("glColorPointer", [C.c_int, C.c_uint, C.c_int, C.c_void_p]),
            ("glDrawElements", [C.c_uint, C.c_int, C.c_uint, C.c_void_p]),
        )
        for name, arguments in declarations:
            getattr(self.gl, name).argtypes = arguments

    def _on_destroy(self, event: tk.Event) -> None:
        if event.widget == self.widget:
            self.close()

    def close(self) -> None:
        if getattr(self, "context", None):
            self.gl.wglMakeCurrent(None, None)
            self.gl.wglDeleteContext(self.context)
            self.context = None
        if getattr(self, "hdc", None):
            self.user32.ReleaseDC(self.hwnd, self.hdc)
            self.hdc = None

    def clear_mesh(self) -> None:
        self.vertices = self.colors = self.indices = self.normals = None
        self._vertex_buffer = self._color_buffer = self._index_buffer = self._normal_buffer = None

    @staticmethod
    def prepare_height_grid(width: int, height: int,
                            heights: array) -> tuple[array, array, array, array, float]:
        if width < 2 or height < 2 or len(heights) != width * height:
            raise ValueError("Invalid terrain preview grid")
        minimum, maximum = min(heights), max(heights)
        span = maximum - minimum
        midpoint = (minimum + maximum) * 0.5
        step = 2.0 / max(width - 1, height - 1)
        x_offset = (width - 1) * 0.5
        z_offset = (height - 1) * 0.5
        vertices = array("f")
        colors = array("f")
        normals = array("f")
        for row in range(height):
            for col in range(width):
                index = row * width + col
                vertices.extend(((col - x_offset) * step, heights[index] - midpoint,
                                 (row - z_offset) * step))
                left = heights[index - 1] if col else heights[index]
                right = heights[index + 1] if col + 1 < width else heights[index]
                up = heights[index - width] if row else heights[index]
                down = heights[index + width] if row + 1 < height else heights[index]
                dx = (right - left) / (2 * step if 0 < col < width - 1 else step)
                dz = (down - up) / (2 * step if 0 < row < height - 1 else step)
                length = math.hypot(dx, 1.0, dz)
                normals.extend((-dx / length, 1.0 / length, -dz / length))
                # Only the color palette saturates. Geometry uses the full height.
                altitude = min(1.0, max(0.0, heights[index]))
                colors.extend(((79 + 139 * altitude) / 255,
                               (94 + 126 * altitude) / 255,
                               (84 + 136 * altitude) / 255))
        indices = array("I")
        for row in range(height - 1):
            for col in range(width - 1):
                a = row * width + col
                b = a + 1
                c = a + width
                d = c + 1
                indices.extend((a, c, b, b, c, d))
        boundary = list(range(width))
        boundary.extend(row * width + width - 1 for row in range(1, height))
        boundary.extend((height - 1) * width + col for col in range(width - 2, -1, -1))
        boundary.extend(row * width for row in range(height - 2, 0, -1))
        bottom_index = width * height
        for index in boundary:
            vertices.extend((vertices[3 * index], -0.55 * span, vertices[3 * index + 2]))
            normals.extend((0.0, 1.0, 0.0))
            colors.extend((0.27, 0.31, 0.29))
        for edge in range(len(boundary)):
            next_edge = (edge + 1) % len(boundary)
            a, b = boundary[edge], boundary[next_edge]
            c, d = bottom_index + edge, bottom_index + next_edge
            indices.extend((a, b, c, b, d, c))
        return vertices, colors, indices, normals, span

    def set_height_grid(self, width: int, height: int, heights: array) -> None:
        self.set_prepared_mesh(self.prepare_height_grid(width, height, heights))

    def set_prepared_mesh(self, prepared: tuple[array, array, array, array, float]) -> None:
        self.vertices, self.colors, self.indices, self.normals, self.span = prepared
        vertices, colors, indices, normals, _ = prepared
        self._vertex_buffer = (C.c_float * len(vertices)).from_buffer(vertices)
        self._color_buffer = (C.c_float * len(colors)).from_buffer(colors)
        self._normal_buffer = (C.c_float * len(normals)).from_buffer(normals)
        self._index_buffer = (C.c_uint * len(indices)).from_buffer(indices)

    def render(self, angle: float, vertical_scale: float = 1.0) -> None:
        if not self.context or not self.gl.wglMakeCurrent(self.hdc, self.context):
            return
        width = max(1, self.widget.winfo_width())
        height = max(1, self.widget.winfo_height())
        gl = self.gl
        gl.glViewport(0, 0, width, height)
        gl.glClearColor(0.933, 0.945, 0.961, 1.0)
        gl.glClear(0x4100)  # color and depth
        if self.indices:
            gl.glMatrixMode(0x1701)  # projection
            gl.glLoadIdentity()
            radius = view_radius(self.span * vertical_scale)
            gl.glOrtho(-radius, radius, -radius, radius, -3 * radius, 3 * radius)
            gl.glMatrixMode(0x1700)  # modelview
            gl.glLoadIdentity()
            gl.glRotatef(38.0, 1.0, 0.0, 0.0)
            gl.glRotatef(math.degrees(angle), 0.0, 1.0, 0.0)
            gl.glLightfv(0x4000, 0x1203, self._light)  # GL_POSITION
            gl.glScalef(1.0, vertical_scale, 1.0)
            gl.glEnableClientState(0x8074)  # vertex array
            gl.glEnableClientState(0x8075)  # normal array
            gl.glEnableClientState(0x8076)  # color array
            gl.glVertexPointer(3, 0x1406, 0, C.cast(self._vertex_buffer, C.c_void_p))
            gl.glNormalPointer(0x1406, 0, C.cast(self._normal_buffer, C.c_void_p))
            gl.glColorPointer(3, 0x1406, 0, C.cast(self._color_buffer, C.c_void_p))
            gl.glDrawElements(0x0004, len(self.indices), 0x1405,
                              C.cast(self._index_buffer, C.c_void_p))
        self.gdi.SwapBuffers(self.hdc)

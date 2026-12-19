"""Tkinter block editor for native, chunk-independent terrain graphs."""

from __future__ import annotations

import copy
import json
import math
import os
import queue
import threading
import time
import tkinter as tk
from pathlib import Path
from tkinter import filedialog, messagebox, ttk

from PIL import Image, ImageTk

from terrain_graph import (SPECS, example_graph, export_png, render_node_preview,
                           sample_height_grid, validate_graph)
from terrain_mesh_preview import TerrainMesh
if os.name == "nt":
    from terrain_gl_preview import TerrainGLView
else:
    TerrainGLView = None


NODE_WIDTH = 210
PORT_GAP = 23
PREVIEW_SIZE = 126
PAN_LIMIT = 10000
MIN_ZOOM = 0.35
MAX_ZOOM = 3.0


def ensure_output_block(graph: dict) -> None:
    """Upgrade saved graphs that used a generator as the output directly."""
    outputs = [node for node in graph["nodes"] if node["type"] == "output"]
    if outputs:
        graph["output"] = outputs[0]["id"]
        return
    former = next(node for node in graph["nodes"] if node["id"] == graph["output"])
    used = {node["id"] for node in graph["nodes"]}
    node_id = "output"
    suffix = 1
    while node_id in used:
        node_id = f"output_{suffix}"
        suffix += 1
    graph["nodes"].append({"id": node_id, "type": "output",
                           "x": former.get("x", 0) + 310, "y": former.get("y", 0),
                           "params": {}, "inputs": {"source": former["id"]}})
    graph["output"] = node_id


class Editor(tk.Tk):
    def __init__(self) -> None:
        super().__init__()
        self.title("HeightmapGen Terrain Graph")
        self.geometry("1450x900")
        self.minsize(1000, 620)
        self.graph = example_graph()
        self.graph_path: Path | None = None
        self.selected: str | None = None
        self.dragging: tuple[str, float, float] | None = None
        self.connecting: str | None = None
        self.pointer = (0.0, 0.0)
        self.zoom = 1.0
        self.panning = False
        self.space_down = False
        self._context_world = (0, 0)
        self.param_vars: dict[str, tk.Variable] = {}
        self.export_vars: dict[str, tk.Variable] = {}
        self.terrain_mesh: TerrainMesh | None = None
        self.terrain_grid: tuple[int, int, object] | None = None
        self.gl_view = None
        self.terrain_photo: ImageTk.PhotoImage | None = None
        self.terrain_angle = 0.3
        self._terrain_frame_time = time.monotonic()
        self._terrain_size = 0
        self._terrain_results: queue.Queue = queue.Queue()
        self._terrain_generation = 0
        self._terrain_busy = False
        self._terrain_pending = False
        self._terrain_timer: str | None = None
        self._export_busy = False
        self.node_previews: dict[str, Image.Image] = {}
        self.node_photos: dict[str, ImageTk.PhotoImage] = {}
        self.node_preview_errors: dict[str, str] = {}
        self._preview_results: queue.Queue = queue.Queue()
        self._preview_generation = 0
        self._preview_busy = False
        self._preview_pending = False
        self._preview_timer: str | None = None
        self._export_results: queue.Queue = queue.Queue()
        self._create_widgets()
        self._load_export_settings()
        for key in ("resolution", "chunks_x", "chunks_y", "start_x", "start_y", "workers"):
            self.export_vars[key].trace_add("write", lambda *_: self.schedule_terrain_grid())
        self.redraw()
        self.select(self.graph["output"])
        self.schedule_previews()
        self.after_idle(self._center_origin)
        self.after_idle(self._init_gl_preview)
        self.after(60, self._animate_terrain)

    def _create_widgets(self) -> None:
        toolbar = ttk.Frame(self, padding=8)
        toolbar.pack(side=tk.TOP, fill=tk.X)
        self.add_button = ttk.Button(toolbar, text="Add block...", command=self._toolbar_add_menu)
        self.add_button.pack(side=tk.LEFT)
        ttk.Button(toolbar, text="Refresh previews", command=self.schedule_previews).pack(
            side=tk.LEFT, padx=(8, 0))
        ttk.Separator(toolbar, orient=tk.VERTICAL).pack(side=tk.LEFT, fill=tk.Y, padx=10)
        ttk.Button(toolbar, text="New", command=self.new_graph).pack(side=tk.LEFT, padx=3)
        ttk.Button(toolbar, text="Open", command=self.open_graph).pack(side=tk.LEFT, padx=3)
        ttk.Button(toolbar, text="Save", command=self.save_graph).pack(side=tk.LEFT, padx=3)
        ttk.Button(toolbar, text="Save as", command=lambda: self.save_graph(as_new=True)).pack(side=tk.LEFT, padx=3)
        ttk.Label(toolbar, text="Wheel: zoom · Left-drag empty space: pan · Right-click empty space: add",
                  foreground="#555555").pack(side=tk.RIGHT, padx=8)

        panes = ttk.Panedwindow(self, orient=tk.HORIZONTAL)
        panes.pack(fill=tk.BOTH, expand=True)
        canvas_frame = ttk.Frame(panes)
        panes.add(canvas_frame, weight=4)
        self.canvas = tk.Canvas(canvas_frame, bg="#f3f5f8", highlightthickness=0,
                                scrollregion=self._scroll_region())
        sx = ttk.Scrollbar(canvas_frame, orient=tk.HORIZONTAL, command=self._scroll_x)
        sy = ttk.Scrollbar(canvas_frame, orient=tk.VERTICAL, command=self._scroll_y)
        self.canvas.configure(xscrollcommand=sx.set, yscrollcommand=sy.set)
        self.canvas.grid(row=0, column=0, sticky="nsew")
        sy.grid(row=0, column=1, sticky="ns")
        sx.grid(row=1, column=0, sticky="ew")
        canvas_frame.columnconfigure(0, weight=1)
        canvas_frame.rowconfigure(0, weight=1)
        self.canvas.bind("<ButtonPress-1>", self.on_press)
        self.canvas.bind("<B1-Motion>", self.on_motion)
        self.canvas.bind("<ButtonRelease-1>", self.on_release)
        self.canvas.bind("<ButtonPress-3>", self.on_right_click)
        self.canvas.bind("<ButtonPress-2>", self.on_pan_press)
        self.canvas.bind("<B2-Motion>", self.on_pan_motion)
        self.canvas.bind("<ButtonRelease-2>", self.on_pan_release)
        self.canvas.bind("<MouseWheel>", self.on_mouse_wheel)
        self.canvas.bind("<Button-4>", lambda event: self._zoom_at(event, 1.2))
        self.canvas.bind("<Button-5>", lambda event: self._zoom_at(event, 1 / 1.2))
        self.bind("<KeyPress-space>", self.on_space_press)
        self.bind("<KeyRelease-space>", self.on_space_release)
        self.bind("<Delete>", self.delete_selected)
        self.bind("<MouseWheel>", self._on_settings_wheel)
        self.add_menu = tk.Menu(self.canvas, tearoff=False)
        for kind, spec in SPECS.items():
            if kind != "output":
                self.add_menu.add_command(label=spec["title"],
                                          command=lambda kind=kind: self.add_node(
                                              kind, self._context_world))

        panel = ttk.Frame(panes, padding=8)
        panes.add(panel, weight=2)
        panel.columnconfigure(0, weight=1)
        panel.rowconfigure(0, weight=1)
        panel.bind("<Configure>", self._on_panel_resize)
        settings_host = ttk.Frame(panel)
        settings_host.grid(row=0, column=0, sticky="nsew")
        settings_host.columnconfigure(0, weight=1)
        settings_host.rowconfigure(0, weight=1)
        self.settings_canvas = tk.Canvas(settings_host, highlightthickness=0,
                                         borderwidth=0, bg=self.cget("background"))
        settings_scrollbar = ttk.Scrollbar(settings_host, orient=tk.VERTICAL,
                                           command=self.settings_canvas.yview)
        self.settings_canvas.configure(yscrollcommand=settings_scrollbar.set)
        self.settings_canvas.grid(row=0, column=0, sticky="nsew")
        settings_scrollbar.grid(row=0, column=1, sticky="ns")
        self.settings_body = ttk.Frame(self.settings_canvas, padding=(0, 0, 6, 0))
        self.settings_window = self.settings_canvas.create_window(
            0, 0, window=self.settings_body, anchor="nw")
        self.settings_body.bind("<Configure>", self._update_settings_scrollregion)
        self.settings_canvas.bind("<Configure>", self._resize_settings_body)

        self.inspector = ttk.LabelFrame(self.settings_body, text="Selected block", padding=10)
        self.inspector.pack(fill=tk.X)
        self.inspector_body = ttk.Frame(self.inspector)
        self.inspector_body.pack(fill=tk.X)
        for key in ("resolution", "chunks_x", "chunks_y", "start_x", "start_y", "workers"):
            self.export_vars[key] = tk.StringVar()
        self.export_vars["ridge"] = tk.BooleanVar(value=True)
        self.export_vars["path"] = tk.StringVar(value="terrain.png")
        self.export_button: ttk.Button | None = None
        self.status = tk.StringVar(value="Ready")
        self.status_label = ttk.Label(self.settings_body, textvariable=self.status,
                                      wraplength=300)
        self.status_label.pack(fill=tk.X, pady=10)
        self.terrain_view = tk.Canvas(panel, width=380, height=380,
                                      bg="#eef1f5", highlightthickness=1,
                                      highlightbackground="#d8dde3")
        self.terrain_view.grid(row=1, column=0, sticky="se", pady=(8, 0))
        self.terrain_view.create_text(190, 190, text="Generating terrain preview...",
                                      fill="#687381", font=("Segoe UI", 11))

    def _node(self, node_id: str) -> dict:
        return next(n for n in self.graph["nodes"] if n["id"] == node_id)

    def _init_gl_preview(self) -> None:
        if TerrainGLView is None:
            return
        try:
            self.gl_view = TerrainGLView(self.terrain_view)
            if self.terrain_grid is not None:
                self.gl_view.set_height_grid(*self.terrain_grid)
            self.terrain_view.delete("all")
            self._draw_terrain_view()
        except Exception as error:
            if self.gl_view is not None:
                self.gl_view.close()
                self.gl_view = None
            self.status.set(f"Using software 3D preview: {error}")

    def schedule_terrain_grid(self) -> None:
        self._terrain_generation += 1
        if self._terrain_timer is not None:
            self.after_cancel(self._terrain_timer)
        self._terrain_timer = self.after(350, self._start_terrain_grid)

    def _start_terrain_grid(self) -> None:
        self._terrain_timer = None
        if self._terrain_busy:
            self._terrain_pending = True
            return
        try:
            settings = {key: int(self.export_vars[key].get()) for key in
                        ("resolution", "chunks_x", "chunks_y", "start_x", "start_y", "workers")}
        except ValueError:
            return  # A partially typed field is not a new preview request.
        snapshot = copy.deepcopy(self.graph)
        generation = self._terrain_generation
        self._terrain_busy = True
        use_gl = self.gl_view is not None

        def work() -> None:
            try:
                result = sample_height_grid(snapshot, **settings)
                prepared = (TerrainGLView.prepare_height_grid(*result)
                            if use_gl else None)
                self._terrain_results.put((generation, result, prepared, None))
            except Exception as error:
                self._terrain_results.put((generation, None, None, error))

        threading.Thread(target=work, daemon=True).start()
        self.after(50, self._poll_terrain_grid)

    def _poll_terrain_grid(self) -> None:
        try:
            generation, result, prepared, error = self._terrain_results.get_nowait()
        except queue.Empty:
            self.after(50, self._poll_terrain_grid)
            return
        self._terrain_busy = False
        if generation == self._terrain_generation:
            if error is not None:
                self.terrain_grid = None
                self.terrain_mesh = None
                if self.gl_view is not None:
                    self.gl_view.clear_mesh()
                self.status.set(f"3D preview: {error}")
            else:
                assert result is not None
                self.terrain_grid = result
                width, height, values = result
                if self.gl_view is not None:
                    if prepared is not None:
                        self.gl_view.set_prepared_mesh(prepared)
                    else:
                        self.gl_view.set_height_grid(width, height, values)
                else:
                    image = Image.new("F", (width, height))
                    image.putdata(values)
                    self.terrain_mesh = TerrainMesh.from_image(image)
                self.status.set(f"3D mesh: {width} × {height} vertices")
            self._draw_terrain_view()
        if self._terrain_pending or generation != self._terrain_generation:
            self._terrain_pending = False
            self._start_terrain_grid()

    def _on_panel_resize(self, event: tk.Event) -> None:
        side = max(160, min(event.width - 18, event.height - 120))
        if side != self._terrain_size:
            self._terrain_size = side
            self.terrain_view.configure(width=side, height=side)
            self._draw_terrain_view()

    def _resize_settings_body(self, event: tk.Event) -> None:
        self.settings_canvas.itemconfigure(self.settings_window, width=event.width)

    def _update_settings_scrollregion(self, _event: tk.Event) -> None:
        self.settings_canvas.configure(scrollregion=self.settings_canvas.bbox("all"))

    def _on_settings_wheel(self, event: tk.Event) -> str | None:
        x = event.x_root - self.settings_canvas.winfo_rootx()
        y = event.y_root - self.settings_canvas.winfo_rooty()
        if 0 <= x < self.settings_canvas.winfo_width() and 0 <= y < self.settings_canvas.winfo_height():
            self.settings_canvas.yview_scroll(-max(-4, min(4, round(event.delta / 120))) * 3,
                                              "units")
            return "break"
        return None

    def _draw_terrain_view(self) -> None:
        if not hasattr(self, "terrain_view"):
            return
        if self.gl_view is not None:
            self.gl_view.render(self.terrain_angle)
            return
        side = self._terrain_size or min(self.terrain_view.winfo_width(),
                                         self.terrain_view.winfo_height())
        if side < 80:
            return
        self.terrain_view.delete("all")
        if self.terrain_mesh is None:
            message = ("Connect a generator to Output" if
                       self.graph["output"] in self.node_preview_errors else
                       "Generating terrain preview...")
            self.terrain_view.create_text(side / 2, side / 2, text=message,
                                          width=side - 24, fill="#687381",
                                          font=("Segoe UI", 11))
            return
        self.terrain_photo = ImageTk.PhotoImage(
            self.terrain_mesh.render(side, self.terrain_angle))
        self.terrain_view.create_image(0, 0, image=self.terrain_photo, anchor="nw")

    def _animate_terrain(self) -> None:
        if not self.winfo_exists():
            return
        now = time.monotonic()
        elapsed = min(0.25, now - self._terrain_frame_time)
        self._terrain_frame_time = now
        self.terrain_angle = (self.terrain_angle + elapsed * 0.16) % (2 * math.pi)
        if (self.terrain_grid is not None and self.terrain_view.winfo_ismapped()):
            self._draw_terrain_view()
        render_time = time.monotonic() - now
        self.after(max(8, round(1000 / 30 - render_time * 1000)), self._animate_terrain)

    def _scroll_region(self) -> tuple[float, float, float, float]:
        extent = PAN_LIMIT * self.zoom
        return -extent, -extent, extent, extent

    def _center_origin(self) -> None:
        self.canvas.xview_moveto(0.5)
        self.canvas.yview_moveto(0.5)
        self.redraw()

    def _scroll_x(self, *args: str) -> None:
        self.canvas.xview(*args)
        self.redraw()

    def _scroll_y(self, *args: str) -> None:
        self.canvas.yview(*args)
        self.redraw()

    def _make_node_photos(self) -> None:
        side = max(1, round(PREVIEW_SIZE * self.zoom))
        self.node_photos = {
            node_id: ImageTk.PhotoImage(image.resize((side, side), Image.Resampling.BILINEAR))
            for node_id, image in self.node_previews.items()
        }

    def _height(self, node: dict) -> int:
        return self._preview_top(node) + PREVIEW_SIZE + 12

    def _preview_top(self, node: dict) -> int:
        return max(60, 53 + len(SPECS[node["type"]]["inputs"]) * PORT_GAP)

    def _output_pos(self, node: dict) -> tuple[float, float]:
        return float(node["x"] + NODE_WIDTH), float(node["y"] + 33)

    def _input_pos(self, node: dict, port: str) -> tuple[float, float]:
        index = SPECS[node["type"]]["inputs"].index(port)
        return float(node["x"]), float(node["y"] + 58 + index * PORT_GAP)

    def redraw(self) -> None:
        c = self.canvas
        c.delete("all")
        left = c.canvasx(0) / self.zoom
        top = c.canvasy(0) / self.zoom
        right = c.canvasx(c.winfo_width()) / self.zoom
        bottom = c.canvasy(c.winfo_height()) / self.zoom
        grid_left = 40 * math.floor(left / 40) - 40
        grid_top = 40 * math.floor(top / 40) - 40
        grid_right = 40 * math.ceil(right / 40) + 40
        grid_bottom = 40 * math.ceil(bottom / 40) + 40
        for x in range(grid_left, grid_right + 1, 40):
            c.create_line(x, grid_top, x, grid_bottom, fill="#e6e9ee")
        for y in range(grid_top, grid_bottom + 1, 40):
            c.create_line(grid_left, y, grid_right, y, fill="#e6e9ee")
        by_id = {n["id"]: n for n in self.graph["nodes"]}
        for node in self.graph["nodes"]:
            for port, source_id in node.get("inputs", {}).items():
                if source_id not in by_id or port not in SPECS[node["type"]]["inputs"]:
                    continue
                x1, y1 = self._output_pos(by_id[source_id])
                x2, y2 = self._input_pos(node, port)
                bend = max(45, abs(x2 - x1) / 2)
                c.create_line(x1, y1, x1 + bend, y1, x2 - bend, y2, x2, y2,
                              smooth=True, width=3, fill="#d34e48", tags=("connection",))
        if self.connecting:
            source = by_id.get(self.connecting)
            if source:
                x1, y1 = self._output_pos(source)
                c.create_line(x1, y1, *self.pointer, width=2, dash=(5, 4),
                              fill="#c12c2c", tags=("temporary",))
        for node in self.graph["nodes"]:
            x, y = node["x"], node["y"]
            h = self._height(node)
            nid = node["id"]
            outline = "#23804c" if node["type"] == "output" else (
                "#b12d2d" if nid == self.selected else "#535c6a")
            c.create_rectangle(x, y, x + NODE_WIDTH, y + h, fill="white",
                               outline=outline, width=3 if nid == self.selected else 2,
                               tags=(f"node:{nid}",))
            c.create_rectangle(x + 2, y + 2, x + NODE_WIDTH - 2, y + 47,
                               fill="#e7edf5", outline="", tags=(f"node:{nid}",))
            c.create_text(x + 10, y + 13, text=SPECS[node["type"]]["title"],
                          anchor="w", fill="#182338", font=("Segoe UI", max(4, round(10 * self.zoom)), "bold"),
                          tags=(f"node:{nid}",))
            c.create_text(x + 10, y + 34, text=nid, anchor="w", fill="#626b78",
                          font=("Segoe UI", max(4, round(9 * self.zoom))), tags=(f"node:{nid}",))
            if node["type"] != "output":
                ox, oy = self._output_pos(node)
                c.create_oval(ox - 7, oy - 7, ox + 7, oy + 7, fill="#ca3b35",
                              outline="white", width=2, tags=(f"out:{nid}",))
            for port in SPECS[node["type"]]["inputs"]:
                ix, iy = self._input_pos(node, port)
                c.create_oval(ix - 7, iy - 7, ix + 7, iy + 7, fill="#d99035",
                              outline="white", width=2,
                              tags=(f"in:{nid}:{port}",))
                c.create_text(ix + 11, iy, text=port.replace("_", " "), anchor="w",
                              fill="#303642", font=("Segoe UI", max(4, round(9 * self.zoom))), tags=(f"node:{nid}",))
            top = y + self._preview_top(node)
            left = x + (NODE_WIDTH - PREVIEW_SIZE) // 2
            c.create_rectangle(left - 1, top - 1, left + PREVIEW_SIZE + 1,
                               top + PREVIEW_SIZE + 1, fill="#eef0f3", outline="#d9dde3",
                               tags=(f"node:{nid}",))
            photo = self.node_photos.get(nid)
            if photo is not None:
                c.create_image(left, top, image=photo, anchor="nw", tags=(f"node:{nid}",))
            else:
                label = self.node_preview_errors.get(nid, "Preview pending")
                c.create_text(x + NODE_WIDTH / 2, top + PREVIEW_SIZE / 2,
                              text=label, width=(PREVIEW_SIZE - 10) * self.zoom, justify="center",
                              fill="#777e89", font=("Segoe UI", max(4, round(9 * self.zoom))),
                              tags=(f"node:{nid}",))
        c.scale("all", 0, 0, self.zoom, self.zoom)

    def _canvas_xy(self, event: tk.Event) -> tuple[float, float]:
        return self.canvas.canvasx(event.x), self.canvas.canvasy(event.y)

    def _world_xy(self, event: tk.Event) -> tuple[float, float]:
        x, y = self._canvas_xy(event)
        return x / self.zoom, y / self.zoom

    def on_space_press(self, _event: tk.Event) -> None:
        self.space_down = True

    def on_space_release(self, _event: tk.Event) -> None:
        self.space_down = False

    def on_pan_press(self, event: tk.Event) -> str:
        self.panning = True
        self.canvas.scan_mark(event.x, event.y)
        return "break"

    def on_pan_motion(self, event: tk.Event) -> str:
        if self.panning:
            self.canvas.scan_dragto(event.x, event.y, gain=1)
            self.redraw()
        return "break"

    def on_pan_release(self, _event: tk.Event) -> str:
        self.panning = False
        return "break"

    def on_mouse_wheel(self, event: tk.Event) -> str:
        if event.delta:
            return self._zoom_at(event, 1.2 ** (event.delta / 120))
        return "break"

    def _zoom_at(self, event: tk.Event, factor: float) -> str:
        old_zoom = self.zoom
        new_zoom = max(MIN_ZOOM, min(MAX_ZOOM, old_zoom * factor))
        if abs(new_zoom - old_zoom) < 1e-9:
            return "break"
        world_x, world_y = self._world_xy(event)
        self.zoom = new_zoom
        self.canvas.configure(scrollregion=self._scroll_region())
        self._make_node_photos()
        extent = 2 * PAN_LIMIT * new_zoom
        self.canvas.xview_moveto((world_x * new_zoom - event.x + PAN_LIMIT * new_zoom) / extent)
        self.canvas.yview_moveto((world_y * new_zoom - event.y + PAN_LIMIT * new_zoom) / extent)
        self.redraw()
        return "break"

    def _tag_at(self, x: float, y: float, prefix: str) -> str | None:
        for item in reversed(self.canvas.find_overlapping(x - 7, y - 7, x + 7, y + 7)):
            for tag in self.canvas.gettags(item):
                if tag.startswith(prefix):
                    return tag[len(prefix):]
        return None

    def schedule_previews(self) -> None:
        self.schedule_terrain_grid()
        self._preview_generation += 1
        if self._preview_timer is not None:
            self.after_cancel(self._preview_timer)
        self._preview_timer = self.after(250, self._start_previews)

    def _start_previews(self) -> None:
        self._preview_timer = None
        if self._preview_busy:
            self._preview_pending = True
            return
        self._preview_busy = True
        generation = self._preview_generation
        snapshot = copy.deepcopy(self.graph)
        try:
            start_x = int(self.export_vars["start_x"].get())
            start_y = int(self.export_vars["start_y"].get())
        except ValueError:
            start_x = start_y = 0

        def work() -> None:
            images: dict[str, Image.Image] = {}
            errors: dict[str, str] = {}
            for node in snapshot["nodes"]:
                try:
                    if node["type"] == "output":
                        source = node.get("inputs", {}).get("source")
                        if source in images:
                            images[node["id"]] = images[source]
                            continue
                    images[node["id"]] = render_node_preview(
                        snapshot, node["id"], start_x=start_x, start_y=start_y)
                except Exception as error:
                    errors[node["id"]] = ("Connect inputs" if "needs input" in str(error)
                                          else str(error)[:80])
            self._preview_results.put((generation, images, errors))

        threading.Thread(target=work, daemon=True).start()
        self.after(100, self._poll_previews)

    def _poll_previews(self) -> None:
        try:
            generation, images, errors = self._preview_results.get_nowait()
        except queue.Empty:
            self.after(100, self._poll_previews)
            return
        self._preview_busy = False
        if generation == self._preview_generation:
            self.node_previews = images
            self.node_preview_errors = errors
            self._make_node_photos()
            self.redraw()
        if self._preview_pending or generation != self._preview_generation:
            self._preview_pending = False
            self._start_previews()

    def on_press(self, event: tk.Event) -> None:
        self.canvas.focus_set()
        if self.space_down:
            self.on_pan_press(event)
            return
        x, y = self._canvas_xy(event)
        out = self._tag_at(x, y, "out:")
        if out:
            self.connecting = out
            self.pointer = (x / self.zoom, y / self.zoom)
            self.select(out)
            self.redraw()
            return
        nid = self._tag_at(x, y, "node:")
        if nid:
            self.select(nid)
            node = self._node(nid)
            self.dragging = (nid, x / self.zoom - node["x"], y / self.zoom - node["y"])
        else:
            self.dragging = None
            self.on_pan_press(event)

    def on_motion(self, event: tk.Event) -> None:
        if self.panning:
            self.on_pan_motion(event)
            return
        x, y = self._canvas_xy(event)
        if self.connecting:
            self.pointer = (x / self.zoom, y / self.zoom)
            self.redraw()
        elif self.dragging:
            nid, offset_x, offset_y = self.dragging
            node = self._node(nid)
            node["x"] = round(x / self.zoom - offset_x)
            node["y"] = round(y / self.zoom - offset_y)
            self.redraw()

    def on_release(self, event: tk.Event) -> None:
        if self.panning:
            self.on_pan_release(event)
            return
        x, y = self._canvas_xy(event)
        if self.connecting:
            target = self._tag_at(x, y, "in:")
            if target:
                node_id, port = target.split(":", 1)
                if node_id != self.connecting and not self._depends_on(self.connecting, node_id):
                    self._node(node_id).setdefault("inputs", {})[port] = self.connecting
                    self.schedule_previews()
                else:
                    self.status.set("Connection would create a cycle")
            self.connecting = None
            self.redraw()
        self.dragging = None

    def _depends_on(self, source_id: str, target_id: str) -> bool:
        """Whether source already depends on target; a new edge would cycle."""
        seen = set()
        def walk(node_id: str) -> bool:
            if node_id == target_id:
                return True
            if node_id in seen:
                return False
            seen.add(node_id)
            return any(walk(s) for s in self._node(node_id).get("inputs", {}).values())
        return walk(source_id)

    def on_right_click(self, event: tk.Event) -> None:
        x, y = self._canvas_xy(event)
        target = self._tag_at(x, y, "in:")
        if target:
            node_id, port = target.split(":", 1)
            self._node(node_id).get("inputs", {}).pop(port, None)
            self.redraw()
            self.schedule_previews()
        elif self._tag_at(x, y, "node:") is None:
            self._popup_add_menu(event.x_root, event.y_root,
                                 (round(x / self.zoom), round(y / self.zoom)))

    def _toolbar_add_menu(self) -> None:
        position = (round(self.canvas.canvasx(70) / self.zoom),
                    round(self.canvas.canvasy(70) / self.zoom))
        self._popup_add_menu(self.add_button.winfo_rootx(),
                             self.add_button.winfo_rooty() + self.add_button.winfo_height(),
                             position)

    def _popup_add_menu(self, screen_x: int, screen_y: int,
                        position: tuple[int, int]) -> None:
        self._context_world = position
        try:
            self.add_menu.tk_popup(screen_x, screen_y)
        finally:
            self.add_menu.grab_release()

    def select(self, node_id: str | None) -> None:
        self.selected = node_id
        for child in self.inspector_body.winfo_children():
            child.destroy()
        self.export_button = None
        self.param_vars.clear()
        if not node_id:
            ttk.Label(self.inspector_body, text="Click a block to edit it.").pack(anchor="w")
            self.redraw()
            return
        node = self._node(node_id)
        ttk.Label(self.inspector_body, text=f"{SPECS[node['type']]['title']} ({node_id})",
                  font=("Segoe UI", 10, "bold")).pack(anchor="w", pady=(0, 8))
        if node["type"] == "output":
            self._build_output_settings()
            self.after_idle(lambda: self.settings_canvas.yview_moveto(0))
            self.redraw()
            return
        params = {**SPECS[node["type"]]["params"], **node.get("params", {})}
        for key, value in params.items():
            row = ttk.Frame(self.inspector_body)
            row.pack(fill=tk.X, pady=2)
            ttk.Label(row, text=key.replace("_", " "), width=22).pack(side=tk.LEFT)
            if isinstance(value, bool):
                var = tk.BooleanVar(value=value)
                ttk.Checkbutton(row, variable=var).pack(side=tk.LEFT)
            elif key == "operation":
                var = tk.StringVar(value=str(value))
                ttk.Combobox(row, textvariable=var, values=("add", "multiply", "mix"),
                             state="readonly", width=12).pack(side=tk.LEFT, fill=tk.X, expand=True)
            else:
                var = tk.StringVar(value=str(value))
                ttk.Entry(row, textvariable=var, width=14).pack(side=tk.LEFT, fill=tk.X, expand=True)
            self.param_vars[key] = var
        ttk.Button(self.inspector_body, text="Apply parameters",
                   command=self.apply_params).pack(fill=tk.X, pady=(8, 0))
        self.after_idle(lambda: self.settings_canvas.yview_moveto(0))
        self.redraw()

    def _build_output_settings(self) -> None:
        export = ttk.LabelFrame(self.inspector_body, text="Export stitched heightmap", padding=10)
        export.pack(fill=tk.X)
        ttk.Label(export, text="Connect a generator to the Output block").grid(
            row=0, column=0, columnspan=3, sticky="w")
        fields = [
            ("resolution", "Chunk resolution"), ("chunks_x", "Chunks X"),
            ("chunks_y", "Chunks Y"), ("start_x", "Start chunk X"),
            ("start_y", "Start chunk Y"), ("workers", "Workers"),
        ]
        for row, (key, label) in enumerate(fields, 1):
            ttk.Label(export, text=label).grid(row=row, column=0, sticky="w", pady=2)
            ttk.Entry(export, textvariable=self.export_vars[key], width=12).grid(
                row=row, column=1, columnspan=2, sticky="ew", pady=2)
        ttk.Checkbutton(export, text="Export ridge map when available",
                        variable=self.export_vars["ridge"]).grid(
            row=7, column=0, columnspan=3, sticky="w", pady=4)
        ttk.Entry(export, textvariable=self.export_vars["path"]).grid(
            row=8, column=0, columnspan=2, sticky="ew", pady=(4, 4))
        ttk.Button(export, text="Browse", command=self.browse_output).grid(
            row=8, column=2, sticky="ew", padx=(4, 0))
        self.export_button = ttk.Button(export, text="Export PNG", command=self.export)
        self.export_button.grid(row=9, column=0, columnspan=3, sticky="ew", pady=(5, 0))
        if self._export_busy:
            self.export_button.configure(state="disabled")
        export.columnconfigure(1, weight=1)

    def apply_params(self) -> bool:
        if not self.selected:
            return True
        node = self._node(self.selected)
        defaults = SPECS[node["type"]]["params"]
        try:
            values = {}
            for key, default in defaults.items():
                raw = self.param_vars[key].get()
                values[key] = (bool(raw) if isinstance(default, bool) else
                               type(default)(raw))
            changed = node.get("params", {}) != values
            node["params"] = values
            self.status.set(f"Updated {self.selected}")
            if changed:
                self.schedule_previews()
            return True
        except (ValueError, KeyError) as error:
            messagebox.showerror("Invalid parameter", str(error))
            return False

    def add_node(self, kind: str,
                 position: tuple[int, int] | None = None) -> None:
        if kind not in SPECS or kind == "output":
            return
        used = {n["id"] for n in self.graph["nodes"]}
        index = 1
        while f"{kind}_{index}" in used:
            index += 1
        node_id = f"{kind}_{index}"
        x, y = position if position is not None else (
            round(self.canvas.canvasx(70) / self.zoom),
            round(self.canvas.canvasy(70) / self.zoom))
        self.graph["nodes"].append({"id": node_id, "type": kind, "x": x, "y": y,
                                     "params": copy.deepcopy(SPECS[kind]["params"]), "inputs": {}})
        self.select(node_id)
        self.schedule_previews()

    def delete_selected(self, _event: tk.Event | None = None) -> None:
        if not self.selected:
            return
        node_id = self.selected
        if self._node(node_id)["type"] == "output":
            self.status.set("The Output block is permanent")
            return
        self.graph["nodes"] = [n for n in self.graph["nodes"] if n["id"] != node_id]
        for node in self.graph["nodes"]:
            node["inputs"] = {p: s for p, s in node.get("inputs", {}).items() if s != node_id}
        self.select(self.graph["output"])
        self.status.set(f"Deleted {node_id}")
        self.schedule_previews()

    def _load_export_settings(self) -> None:
        settings = self.graph.get("export", {})
        defaults = {"resolution": 127, "chunks_x": 2, "chunks_y": 2,
                    "start_x": 0, "start_y": 0, "workers": 4}
        for key, default in defaults.items():
            self.export_vars[key].set(str(settings.get(key, default)))
        self.export_vars["ridge"].set(bool(settings.get("ridge", False)))

    def _store_export_settings(self) -> None:
        self.graph["export"] = {
            key: int(self.export_vars[key].get())
            for key in ("resolution", "chunks_x", "chunks_y", "start_x", "start_y", "workers")
        }
        self.graph["export"]["ridge"] = bool(self.export_vars["ridge"].get())

    def new_graph(self) -> None:
        self.graph = example_graph()
        self.graph_path = None
        self._load_export_settings()
        self.select(self.graph["output"])
        self.status.set("Loaded example graph")
        self.schedule_previews()

    def open_graph(self) -> None:
        path = filedialog.askopenfilename(filetypes=[("Terrain graph", "*.json")])
        if not path:
            return
        try:
            graph = json.loads(Path(path).read_text(encoding="utf-8"))
            validate_graph(graph)
            ensure_output_block(graph)
            self.graph = graph
            self.graph_path = Path(path)
            self._load_export_settings()
            self.select(graph["output"])
            self.status.set(f"Opened {path}")
            self.schedule_previews()
        except (OSError, ValueError, KeyError) as error:
            messagebox.showerror("Could not open graph", str(error))

    def save_graph(self, as_new: bool = False) -> None:
        try:
            if not self.apply_params():
                return
            self._store_export_settings()
            validate_graph(self.graph)
            path = self.graph_path
            if as_new or path is None:
                chosen = filedialog.asksaveasfilename(defaultextension=".json",
                    filetypes=[("Terrain graph", "*.json")])
                if not chosen:
                    return
                path = Path(chosen)
            path.write_text(json.dumps(self.graph, indent=2), encoding="utf-8")
            self.graph_path = path
            self.status.set(f"Saved {path}")
        except (OSError, ValueError) as error:
            messagebox.showerror("Could not save graph", str(error))

    def browse_output(self) -> None:
        path = filedialog.asksaveasfilename(defaultextension=".png",
                                            filetypes=[("PNG heightmap", "*.png")])
        if path:
            self.export_vars["path"].set(path)

    def export(self) -> None:
        if self._export_busy:
            return
        try:
            if not self.apply_params():
                return
            self._store_export_settings()
            validate_graph(self.graph)
            snapshot = copy.deepcopy(self.graph)
            settings = snapshot["export"]
            path = Path(str(self.export_vars["path"].get())).expanduser()
            if path.suffix.lower() != ".png":
                path = path.with_suffix(".png")
        except (ValueError, KeyError) as error:
            messagebox.showerror("Invalid graph or export settings", str(error))
            return
        self._export_busy = True
        if self.export_button is not None:
            self.export_button.configure(state="disabled")
        self.status.set("Generating chunks and writing PNG...")

        def work() -> None:
            try:
                result = export_png(snapshot, path, **settings)
                self._export_results.put((result, None))
            except Exception as error:
                self._export_results.put((None, error))

        threading.Thread(target=work, daemon=True).start()
        self.after(100, self._poll_export)

    def _poll_export(self) -> None:
        try:
            result, error = self._export_results.get_nowait()
        except queue.Empty:
            self.after(100, self._poll_export)
            return
        self._export_done(result, error)

    def _export_done(self, result: dict | None, error: Exception | None) -> None:
        self._export_busy = False
        if self.export_button is not None and self.export_button.winfo_exists():
            self.export_button.configure(state="normal")
        if error:
            self.status.set("Export failed")
            messagebox.showerror("Export failed", str(error))
            return
        assert result is not None
        self.status.set(f"Exported {result['width']} × {result['height']} terrain")


if __name__ == "__main__":
    Editor().mainloop()

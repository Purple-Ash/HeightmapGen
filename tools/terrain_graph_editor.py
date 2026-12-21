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

from terrain_block_help import BLOCK_HELP
from terrain_graph import (SPECS, CHUNK_TYPES, MODEL_DIR, example_graph, export_png, render_node_preview,
                           sample_height_grid, validate_graph, chunk_nodes, render_chunk_thumbnail)
from terrain_mesh_preview import TerrainMesh
from terrain_scalars import KINDS, OPS, FLOAT_OPS, outputs, resolve_scalars, scalar_params
from terrain_components import group, sockets
if os.name == "nt":
    from terrain_gl_preview import TerrainGLView
else:
    TerrainGLView = None


NODE_WIDTH = 246
PORT_GAP = 23
PREVIEW_SIZE = 126
PAN_LIMIT = 10000
MIN_ZOOM = 0.12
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
        self._help_node: str | None = None
        self.dragging: tuple[str, float, float] | None = None
        self.connecting: str | None = None
        self.connecting_port = ""
        self.pointer = (0.0, 0.0)
        self.zoom = 1.0
        self.panning = False
        self.space_down = False
        self._context_world = (0, 0)
        self.show_numbers = tk.BooleanVar(value=False)
        self.param_vars: dict[str, tk.Variable] = {}
        self.export_vars: dict[str, tk.Variable] = {}
        self.terrain_mesh: TerrainMesh | None = None
        self.terrain_grid: tuple[int, int, object] | None = None
        self.gl_view = None
        self.terrain_photo: ImageTk.PhotoImage | None = None
        self.terrain_angle = 0.3
        self.vertical_scale = 1.0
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
        self._manual_thumbnails = False
        self._preview_busy = False
        self._preview_pending = False
        self._preview_timer: str | None = None
        self._export_results: queue.Queue = queue.Queue()
        self._create_widgets()
        self._load_export_settings()
        for key in ("resolution", "chunks_x", "chunks_y", "start_x", "start_y", "workers"):
            self.export_vars[key].trace_add("write", lambda *_: self.schedule_previews())
        self.redraw()
        self.select(self.graph["output"])
        self.schedule_previews()
        self.after(80, self.fit_graph)
        self.after_idle(self._init_gl_preview)
        self.after(60, self._animate_terrain)

    def _create_widgets(self) -> None:
        toolbar = ttk.Frame(self, padding=8)
        toolbar.pack(side=tk.TOP, fill=tk.X)
        self.add_button = ttk.Button(toolbar, text="Add block...", command=self._toolbar_add_menu)
        self.add_button.pack(side=tk.LEFT)
        ttk.Button(toolbar, text="Refresh previews", command=self.refresh_previews).pack(
            side=tk.LEFT, padx=(8, 0))
        ttk.Separator(toolbar, orient=tk.VERTICAL).pack(side=tk.LEFT, fill=tk.Y, padx=10)
        ttk.Button(toolbar, text="New", command=self.new_graph).pack(side=tk.LEFT, padx=3)
        ttk.Button(toolbar, text="Open", command=self.open_graph).pack(side=tk.LEFT, padx=3)
        ttk.Button(toolbar, text="Save to Unity", command=lambda: self.save_graph(as_new=True, unity=True)).pack(
            side=tk.LEFT, padx=3)
        ttk.Button(toolbar, text="Fit graph", command=self.fit_graph).pack(side=tk.LEFT, padx=3)
        ttk.Button(toolbar, text="Save", command=self.save_graph).pack(side=tk.LEFT, padx=3)
        ttk.Button(toolbar, text="Save as", command=lambda: self.save_graph(as_new=True)).pack(side=tk.LEFT, padx=3)
        ttk.Checkbutton(toolbar, text="All numeric sockets", variable=self.show_numbers,
                        command=self.redraw).pack(side=tk.LEFT, padx=6)
        ttk.Label(toolbar, text="Wheel: zoom · Drag: pan · Right-click: add",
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
        self.canvas.bind("<Configure>", self._hide_block_help)
        self.bind("<ButtonPress>", self._hide_block_help)
        self.bind("<Escape>", self._hide_block_help)
        self.bind("<KeyPress-space>", self.on_space_press)
        self.bind("<KeyRelease-space>", self.on_space_release)
        self.canvas.bind("<Delete>", self.delete_selected)
        self.bind("<MouseWheel>", self._on_settings_wheel)
        # A child widget stays readable at any zoom and survives thumbnail redraws.
        self.help_card = tk.Frame(self.canvas, bg="#182338", padx=12, pady=10)
        self.help_title = tk.Label(self.help_card, bg="#182338", fg="#ffffff",
                                   font=("Segoe UI", 10, "bold"), anchor="w")
        self.help_title.pack(fill=tk.X)
        self.help_text = tk.Label(self.help_card, bg="#182338", fg="#e7edf5",
                                  font=("Segoe UI", 10), justify=tk.LEFT, anchor="w")
        self.help_text.pack(fill=tk.X, pady=(3, 0))
        self.help_equation = tk.Label(self.help_card, bg="#263752", fg="#c5ecff",
                                      font=("Cambria", 12), justify=tk.LEFT, anchor="w",
                                      padx=8, pady=5)
        self.help_equation.pack(fill=tk.X, pady=(7, 0))
        self.add_menu = tk.Menu(self.canvas, tearoff=False)
        categories = {}
        for title in ("Scalars", "Noise", "Terrain", "Coordinates", "Math", "Terrain components", "Chunk processing", "Output"):
            categories[title] = tk.Menu(self.add_menu, tearoff=False)
            self.add_menu.add_cascade(label=title, menu=categories[title])
        for kind, spec in SPECS.items():
            if kind != "output":
                categories[group(kind)].add_command(
                    label=spec["title"], command=lambda kind=kind: self.add_node(kind, self._context_world))

        panel = ttk.Frame(panes, padding=8)
        panes.add(panel, weight=1)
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
        # Keep the viewer controls outside the scrolling block inspector.
        controls = ttk.Frame(panel)
        controls.grid(row=1, column=0, sticky="ew", pady=(6, 0))
        controls.columnconfigure(1, weight=1)
        ttk.Label(controls, text="Vertical scale").grid(row=0, column=0)
        self.scale_position = tk.DoubleVar(value=0.0)
        ttk.Scale(controls, from_=-1.0, to=1.0, variable=self.scale_position,
                  command=self._slide_vertical_scale).grid(row=0, column=1, sticky="ew", padx=8)
        self.scale_text = tk.StringVar(value="1.0")
        scale_entry = ttk.Entry(controls, width=8, textvariable=self.scale_text)
        scale_entry.grid(row=0, column=2)
        self.scale_text.trace_add("write", self._edit_vertical_scale)
        scale_entry.bind("<Return>", self._finish_vertical_scale)
        scale_entry.bind("<FocusOut>", self._finish_vertical_scale)
        ttk.Button(controls, text="Reset", width=6,
                   command=lambda: self.scale_text.set("1.0")).grid(row=0, column=3, padx=(6, 0))
        self.terrain_view = tk.Canvas(panel, width=380, height=380,
                                      bg="#eef1f5", highlightthickness=1,
                                      highlightbackground="#d8dde3")
        self.terrain_view.grid(row=2, column=0, sticky="se", pady=(8, 0))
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

    def refresh_previews(self) -> None:
        if self.apply_params():
            self.schedule_previews(terrain=False, manual=True)
            self.schedule_terrain_grid(manual=True)

    def schedule_terrain_grid(self, manual=False) -> None:
        self._terrain_generation += 1
        if self._terrain_timer is not None:
            self.after_cancel(self._terrain_timer)
        self._terrain_timer = None
        self._terrain_pending = False
        if not manual and self.graph["output"] in chunk_nodes(self.graph["nodes"]):
            self.terrain_grid = None
            self.terrain_mesh = None
            if self.gl_view is not None:
                self.gl_view.clear_mesh()
            self.status.set("Click Refresh previews to update the chunk thumbnails and 3D mesh.")
            self._draw_terrain_view()
            return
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
        if self._terrain_pending:
            self._terrain_pending = False
            self._start_terrain_grid()

    def _slide_vertical_scale(self, position: str) -> None:
        # Logarithmic slider from 0.1 to 10, centered on 1.
        self.scale_text.set(f"{10 ** float(position):.3g}")

    def _edit_vertical_scale(self, *_args) -> None:
        try:
            value = float(self.scale_text.get())
        except ValueError:
            return
        if 0.001 <= value <= 10000:
            self.vertical_scale = value
            self.scale_position.set(max(-1.0, min(1.0, math.log10(value))))
            # The next animation frame picks it up without resampling the graph.

    def _finish_vertical_scale(self, _event: tk.Event) -> None:
        self.scale_text.set(str(self.vertical_scale))

    def _on_panel_resize(self, event: tk.Event) -> None:
        side = max(160, min(event.width - 18, event.height - 155))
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
            self.gl_view.render(self.terrain_angle, self.vertical_scale)
            return
        side = self._terrain_size or min(self.terrain_view.winfo_width(),
                                         self.terrain_view.winfo_height())
        if side < 80:
            return
        self.terrain_view.delete("all")
        if self.terrain_mesh is None:
            message = self.node_preview_errors.get(self.graph["output"], "Generating terrain preview...")
            self.terrain_view.create_text(side / 2, side / 2, text=message,
                                          width=side - 24, fill="#687381",
                                          font=("Segoe UI", 11))
            return
        self.terrain_photo = ImageTk.PhotoImage(
            self.terrain_mesh.render(side, self.terrain_angle, self.vertical_scale))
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

    def fit_graph(self) -> None:
        self._hide_block_help()
        nodes = self.graph["nodes"]
        left, top = min(n["x"] for n in nodes), min(n["y"] for n in nodes)
        right = max(n["x"] + NODE_WIDTH for n in nodes)
        bottom = max(n["y"] + self._height(n) for n in nodes)
        w, h = self.canvas.winfo_width(), self.canvas.winfo_height()
        self.zoom = max(MIN_ZOOM, min(1.0, (w-48)/(right-left), (h-48)/(bottom-top)))
        self.canvas.configure(scrollregion=self._scroll_region())
        self.canvas.xview_moveto(0.5 + (left+right-w/self.zoom)/(4*PAN_LIMIT))
        self.canvas.yview_moveto(0.5 + (top+bottom-h/self.zoom)/(4*PAN_LIMIT))
        self._make_node_photos()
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
        if node["type"] in KINDS:
            return self._preview_top(node) + 10
        return self._preview_top(node) + PREVIEW_SIZE + 12

    def _number_ports(self, node):
        return [key for key in scalar_params(node, SPECS)
                if self.show_numbers.get() or key == "seed" or node["type"] == "scalar_math"
                or key in node.get("scalars", {})]

    def _number_pos(self, node, key):
        index = len(SPECS[node["type"]]["inputs"]) + self._number_ports(node).index(key)
        return node["x"], node["y"] + 61 + index * PORT_GAP

    def _preview_top(self, node: dict) -> int:
        rows = max(len(SPECS[node["type"]]["inputs"]) + len(self._number_ports(node)),
                   len(sockets(node["type"])), len(outputs(node)))
        return max(60, 53 + rows * PORT_GAP)

    def _output_pos(self, node: dict, pin: str | None = None) -> tuple[float, float]:
        if node["type"] in KINDS:
            index = list(outputs(node)).index(pin)
            return node["x"] + NODE_WIDTH, node["y"] + 61 + index * PORT_GAP
        index = sockets(node["type"]).index(pin) if pin else 0
        return float(node["x"] + NODE_WIDTH), float(node["y"] + 58 + index * PORT_GAP)

    def _input_pos(self, node: dict, port: str) -> tuple[float, float]:
        index = SPECS[node["type"]]["inputs"].index(port)
        return float(node["x"]), float(node["y"] + 58 + index * PORT_GAP)

    def _draw_header(self, node: dict) -> None:
        c = self.canvas
        x, y, nid = node["x"], node["y"], node["id"]
        tag = f"node:{nid}"
        c.create_rectangle(x + 2, y + 2, x + NODE_WIDTH - 2, y + 47,
                           fill="#e7edf5", outline="", tags=(tag,))
        radius = max(12, 5 / self.zoom)
        cx = x + NODE_WIDTH - radius - max(8, 3 / self.zoom)
        cy = y + max(23, radius + 3)
        compact = self.zoom < 0.42

        def label(text, offset, color, size, weight):
            font = ("Segoe UI", max(4, round(size * self.zoom)), weight)
            item = c.create_text(x + 10, y + offset, text=text, anchor="w", fill=color,
                                 font=font, tags=(tag,))
            # Canvas scaling moves text anchors but leaves glyph sizes unchanged.
            limit = round(x + 10 + (cx - radius - x - 10) * self.zoom) - 4
            if c.bbox(item)[2] > limit:
                limit -= int(c.tk.call("font", "measure", font, "…"))
                end = c.index(item, f"@{limit},{round(y + offset)}")
                c.itemconfigure(item, text=text[:end] + "…")

        title = SPECS[node["type"]]["title"]
        if node["type"] == "scalar_math":
            title = "Scalar · " + node.get("params", {}).get("operation", "add").replace("_", " ").title()
        label(title, 23 if compact else 13, "#182338", 10, "bold")
        if not compact:
            label(nid, 34, "#626b78", 9, "normal")
        tags = (f"help:{nid}", tag)
        c.create_oval(cx - radius, cy - radius, cx + radius, cy + radius,
                      fill="#ffffff", outline="#637895", activeoutline="#205baa", tags=tags)
        c.create_text(cx, cy, text="?", fill="#304e75", activefill="#205baa",
                      font=("Segoe UI", -max(8, round(16 * self.zoom)), "bold"), tags=tags)

    def _hide_block_help(self, _event=None) -> None:
        if self._help_node is not None:
            self.help_card.place_forget()
            self._help_node = None

    def _toggle_block_help(self, nid: str) -> None:
        previous = self._help_node
        self._hide_block_help()
        if previous == nid:
            return
        c = self.canvas
        kind = self._node(nid)["type"]
        description, equation = BLOCK_HELP[kind]
        wrap = max(1, min(c.winfo_pixels("246p"), c.winfo_width() - 48))
        self.help_title.configure(text=SPECS[kind]["title"])
        self.help_text.configure(text=description, wraplength=wrap)
        self.help_equation.configure(text=equation, wraplength=max(1, wrap - 16))
        self.help_card.update_idletasks()
        width, height = self.help_card.winfo_reqwidth(), self.help_card.winfo_reqheight()
        # Prefer the space above the header so the sockets and preview stay visible.
        left, top, right, bottom = c.bbox(f"help:{nid}")
        x = (left + right - width) / 2 - c.canvasx(0)
        y = top - c.canvasy(0) - height - 6
        if y < 8:
            x = left - c.canvasx(0)
            y = bottom - c.canvasy(0) + 6
        self.help_card.place(x=max(8, min(x, c.winfo_width() - width - 8)),
                             y=max(8, min(y, c.winfo_height() - height - 8)))
        self._help_node = nid

    def redraw(self) -> None:
        c = self.canvas
        c.delete("all")
        left = c.canvasx(0) / self.zoom
        top = c.canvasy(0) / self.zoom
        right = c.canvasx(c.winfo_width()) / self.zoom
        bottom = c.canvasy(c.winfo_height()) / self.zoom
        pitch = 40 if self.zoom >= 0.5 else 80 if self.zoom >= 0.25 else 160
        grid_left = pitch * math.floor(left / pitch) - pitch
        grid_top = pitch * math.floor(top / pitch) - pitch
        grid_right = pitch * math.ceil(right / pitch) + pitch
        grid_bottom = pitch * math.ceil(bottom / pitch) + pitch
        for x in range(grid_left, grid_right + 1, pitch):
            c.create_line(x, grid_top, x, grid_bottom, fill="#e6e9ee")
        for y in range(grid_top, grid_bottom + 1, pitch):
            c.create_line(grid_left, y, grid_right, y, fill="#e6e9ee")
        by_id = {n["id"]: n for n in self.graph["nodes"]}
        try:
            values, bound = resolve_scalars(by_id, SPECS)
        except ValueError as error:
            values, bound = {}, {}
            self.status.set(str(error))
        for node in self.graph["nodes"]:
            for key, (source_id, pin) in node.get("scalars", {}).items():
                x1, y1 = self._output_pos(by_id[source_id], pin)
                x2, y2 = self._number_pos(node, key)
                bend = max(50, abs(x2 - x1) / 2)
                color = self._number_color(outputs(by_id[source_id])[pin])
                c.create_line(x1, y1, x1+bend, y1, x2-bend, y2, x2, y2, smooth=True,
                              width=max(1, round(2*self.zoom)), fill=color, tags=("connection",))
            for port, source_id in node.get("inputs", {}).items():
                if source_id not in by_id or port not in SPECS[node["type"]]["inputs"]:
                    continue
                pin = node.get("ports", {}).get(port)
                x1, y1 = self._output_pos(by_id[source_id], pin)
                x2, y2 = self._input_pos(node, port)
                bend = max(45, abs(x2 - x1) / 2)
                c.create_line(x1, y1, x1 + bend, y1, x2 - bend, y2, x2, y2,
                              smooth=True, width=max(1, round(2*self.zoom)),
                              fill=self._wire_color(pin), tags=("connection",))
        if self.connecting:
            source = by_id.get(self.connecting)
            if source:
                x1, y1 = self._output_pos(source, self.connecting_port)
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
            for pin in sockets(node["type"]):
                ox, oy = self._output_pos(node, pin)
                color = self._wire_color(pin)
                c.create_oval(ox - 7, oy - 7, ox + 7, oy + 7, fill=color,
                              outline="white", width=1, tags=(f"out:{nid}:{pin}",))
                if self.zoom >= 0.42:
                    c.create_text(ox - 11, oy, text=pin.replace("_", " "), anchor="e",
                                  fill=color, font=("Segoe UI", round(9*self.zoom)), tags=(f"node:{nid}",))
            for port in SPECS[node["type"]]["inputs"]:
                ix, iy = self._input_pos(node, port)
                c.create_oval(ix - 7, iy - 7, ix + 7, iy + 7, fill="#d99035",
                              outline="white", width=2,
                              tags=(f"in:{nid}:{port}",))
                if self.zoom < 0.42:
                    continue
                label = "height" if node["type"] == "output" and port == "source" else port
                c.create_text(ix + 11, iy, text=label.replace("_", " "), anchor="w",
                              fill="#303642", font=("Segoe UI", max(4, round(9 * self.zoom))), tags=(f"node:{nid}",))
            self._draw_numbers(node, values, bound.get(nid, {}))
            if node["type"] in KINDS:
                self._draw_header(node)
                continue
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
            self._draw_header(node)
        c.scale("all", 0, 0, self.zoom, self.zoom)

    @staticmethod
    def _number_color(kind):
        return "#6552b3" if kind == "int" else "#007d82"

    def _draw_numbers(self, node, values, bound):
        c, nid = self.canvas, node["id"]
        font = ("Segoe UI", max(4, round(9*self.zoom)))
        def socket(x, y, kind, tag, label, side):
            color = self._number_color(kind)
            c.create_rectangle(x-7, y-7, x+7, y+7, fill=color, outline="white", tags=(tag,))
            if self.zoom >= 0.42:
                c.create_text(x + (12 if side == "w" else -12), y, text=label, anchor=side,
                              fill=color, font=font, tags=(f"node:{nid}",))

        def display(value):
            return f"{value:.6g}" if isinstance(value, float) else str(value)

        params = {**SPECS[node["type"]]["params"], **node.get("params", {})}
        types = scalar_params(node, SPECS)
        for key in self._number_ports(node):
            label = key.replace("_", " ")
            if key == "seed" or node["type"] == "scalar_math":
                label += "  " + display(bound.get(key, params[key]))
            socket(*self._number_pos(node, key), types[key], f"num:{nid}:{key}", label, "w")
        for pin, kind in outputs(node).items():
            value = display(values.get((nid, pin), "?"))
            label = f"{pin}  ·  {kind}  {value}" if node["type"] == "input" else f"= {value}"
            socket(*self._output_pos(node, pin), kind, f"out:{nid}:{pin}", label, "e")

    @staticmethod
    def _wire_color(pin):
        if pin in ("ridge", "ridge_mask", "mask"):
            return "#24815b"
        if pin in ("delta", "phase", "target"):
            return "#8447ad"
        if pin in ("height", "value", None):
            return "#c43d36"
        return "#2867ac"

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
        self._hide_block_help()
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
        r = min(7, 3 * self.zoom)
        for item in reversed(self.canvas.find_overlapping(x - r, y - r, x + r, y + r)):
            for tag in self.canvas.gettags(item):
                if tag.startswith(prefix):
                    return tag[len(prefix):]
        return None

    def schedule_previews(self, terrain=True, manual=False) -> None:
        if terrain:
            self.schedule_terrain_grid()
        if terrain or manual:
            self._manual_thumbnails = manual
            for key in chunk_nodes(self.graph["nodes"]):
                self.node_previews.pop(key, None)
                self.node_photos.pop(key, None)
                self.node_preview_errors[key] = "Rendering..." if manual else "Click Refresh previews"
            self.redraw()
        self._preview_generation += 1
        if self._preview_timer is not None:
            self.after_cancel(self._preview_timer)
        self._preview_timer = self.after(250, self._start_previews)

    def _start_previews(self, only=None) -> None:
        if self._preview_timer is not None:
            self.after_cancel(self._preview_timer)
        self._preview_timer = None
        if self._preview_busy:
            self._preview_pending = True
            return
        self._preview_busy = True
        generation = self._preview_generation
        snapshot = copy.deepcopy(self.graph)
        images = self.node_previews.copy() if only else {}
        errors = self.node_preview_errors.copy() if only else {}
        chunk_ids = chunk_nodes(snapshot["nodes"])
        manual = self._manual_thumbnails
        try:
            resolution = int(self.export_vars["resolution"].get())
        except ValueError:
            resolution = 0
        try:
            start_x = int(self.export_vars["start_x"].get())
            start_y = int(self.export_vars["start_y"].get())
        except ValueError:
            start_x = start_y = 0

        def work() -> None:
            thumbnails = {}
            for node in snapshot["nodes"]:
                if generation != self._preview_generation:
                    break
                if node["type"] in KINDS or (only and node["id"] != only):
                    continue
                images.pop(node["id"], None)
                errors.pop(node["id"], None)
                try:
                    if node["id"] in chunk_ids:
                        if not manual:
                            errors[node["id"]] = "Click Refresh previews"
                            continue
                        # Output aliases its source. Sample the same chunk only once.
                        key = node["inputs"]["source"] if node["type"] == "output" else node["id"]
                        signed = node.get("signed_preview", False)
                        if (key, signed) not in thumbnails:
                            thumbnails[key, signed] = render_chunk_thumbnail(
                                snapshot, key, resolution, start_x, start_y, signed)
                        images[node["id"]] = thumbnails[key, signed]
                        continue
                    images[node["id"]] = render_node_preview(
                        snapshot, node["id"], start_x=start_x, start_y=start_y,
                        channel=node.get("preview"), signed=node.get("signed_preview", False))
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

    def on_press(self, event: tk.Event) -> str | None:
        self.canvas.focus_set()
        if self.space_down:
            self.on_pan_press(event)
            return
        for tag in self.canvas.gettags("current"):
            if tag.startswith("help:"):
                self._toggle_block_help(tag.removeprefix("help:"))
                return "break"
        x, y = self._canvas_xy(event)
        out = self._tag_at(x, y, "out:")
        if out:
            source_id, pin = out.rsplit(":", 1)
            if self.selected == source_id and self._node(source_id)["type"] in KINDS and not self.apply_params():
                return
            if pin not in outputs(self._node(source_id)) and self._node(source_id)["type"] in KINDS:
                return
            self.connecting, self.connecting_port = source_id, pin
            self.pointer = (x / self.zoom, y / self.zoom)
            self.select(self.connecting)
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
            number = self._tag_at(x, y, "num:")
            scalar = self._node(self.connecting)["type"] in KINDS
            if scalar and number:
                node_id, key = number.rsplit(":", 1)
                self._set_scalar(node_id, key, [self.connecting, self.connecting_port])
            elif number or (scalar and target):
                self.status.set("Use square sockets for numbers and round sockets for terrain fields.")
            elif target:
                node_id, port = target.split(":", 1)
                if node_id != self.connecting and not self._depends_on(self.connecting, node_id):
                    node = self._node(node_id)
                    proposed = {**node.get("inputs", {}), port: self.connecting}
                    try:
                        # Changing a math input can invalidate a distant warp or gradient.
                        chunk_nodes([{**n, "inputs": proposed} if n is node else n
                                     for n in self.graph["nodes"]])
                    except ValueError as error:
                        self.status.set(str(error))
                        self.connecting = None
                        self.redraw()
                        return
                    node.setdefault("inputs", {})[port] = self.connecting
                    node.setdefault("ports", {})[port] = self.connecting_port
                    self.schedule_previews()
                else:
                    self.status.set("Connection would create a cycle")
            self.connecting = None
            self.redraw()
        self.dragging = None

    def _set_scalar(self, node_id, key, wire):
        node = self._node(node_id)
        links = node.get("scalars", {}).copy()
        if wire is None:
            links.pop(key, None)
        else:
            links[key] = wire
        try:
            self._check_scalars(node, scalars=links)
        except ValueError as error:
            self.status.set(str(error))
            return
        node["scalars"] = links
        if self.selected == node_id:
            self.select(node_id)
        self.schedule_previews()

    def _check_scalars(self, node, **changes):
        return resolve_scalars({n["id"]: {**n, **changes} if n is node else n
                                for n in self.graph["nodes"]}, SPECS)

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
        number = self._tag_at(x, y, "num:")
        if number:
            self._set_scalar(*number.rsplit(":", 1), None)
        elif target:
            node_id, port = target.split(":", 1)
            self._node(node_id).get("inputs", {}).pop(port, None)
            self._node(node_id).get("ports", {}).pop(port, None)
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
        self._hide_block_help()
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
        if node["type"] in KINDS:
            self._scalar_settings(node)
            self.settings_canvas.yview_moveto(0)
            self.redraw()
            return
        if node["type"] == "output":
            self._build_output_settings()
            self.after_idle(lambda: self.settings_canvas.yview_moveto(0))
            self.redraw()
            return
        preview = ttk.Frame(self.inspector_body)
        if node_id in chunk_nodes(self.graph["nodes"]):
            ttk.Label(self.inspector_body, text="Refresh previews samples the first chunk at the Output resolution.",
                      wraplength=265).pack(anchor="w", pady=5)
        preview.pack(fill=tk.X, pady=(0, 6))
        ttk.Label(preview, text="Preview").pack(side=tk.LEFT)
        channel = tk.StringVar(value=node.get("preview") or "Automatic")
        signed = tk.BooleanVar(value=node.get("signed_preview", False))
        def update_preview(*_):
            node["preview"] = None if channel.get() == "Automatic" else channel.get()
            node["signed_preview"] = signed.get()
            if self._preview_busy or self._preview_timer is not None:
                self.schedule_previews(terrain=False)
            else:
                self._start_previews(only=node_id)
        choices = ["Automatic", *sockets(node["type"])]
        picker = ttk.Combobox(preview, textvariable=channel, values=choices,
                              width=14, state="readonly")
        picker.pack(side=tk.LEFT, padx=6)
        picker.bind("<<ComboboxSelected>>", update_preview)
        ttk.Checkbutton(preview, text="Signed", variable=signed, command=update_preview).pack(side=tk.LEFT)
        params = {**SPECS[node["type"]]["params"], **node.get("params", {})}
        for key, value in params.items():
            row = ttk.Frame(self.inspector_body)
            row.pack(fill=tk.X, pady=2)
            ttk.Label(row, text=key.replace("_", " "), width=22).pack(side=tk.LEFT)
            if key in node.get("scalars", {}):
                src, pin = node["scalars"][key]
                var = tk.StringVar(value=str(value))
                ttk.Button(row, text=f"{src}.{pin} ×",
                           command=lambda k=key: self._set_scalar(node_id, k, None)).pack(side=tk.LEFT)
            elif isinstance(value, bool):
                var = tk.BooleanVar(value=value)
                ttk.Checkbutton(row, variable=var).pack(side=tk.LEFT)
            elif key == "model":
                var = tk.StringVar(value=str(value))
                models = sorted(p.name for p in MODEL_DIR.glob("*.onnx"))
                ttk.Combobox(row, textvariable=var, values=models, width=16).pack(
                    side=tk.LEFT, fill=tk.X, expand=True)
                ttk.Label(self.inspector_body, text="Use an ONNX filename in Unity Assets/StreamingAssets. "
                          "Match the Output resolution to the model.", wraplength=265).pack(anchor="w")
            elif key == "operation":
                var = tk.StringVar(value=str(value))
                ttk.Combobox(row, textvariable=var, values=("add", "multiply", "mix"),
                             state="readonly", width=12).pack(side=tk.LEFT, fill=tk.X, expand=True)
            else:
                var = tk.StringVar(value=str(value))
                ttk.Entry(row, textvariable=var, width=14).pack(side=tk.LEFT, fill=tk.X, expand=True)
            self.param_vars[key] = var
        if params:
            ttk.Button(self.inspector_body, text="Apply parameters",
                       command=self.apply_params).pack(fill=tk.X, pady=(8, 0))
        self.after_idle(lambda: self.settings_canvas.yview_moveto(0))
        self.redraw()

    def _scalar_settings(self, node):
        panel = self.inspector_body
        if node["type"] == "input":
            ttk.Label(panel, text="Drag a square to a matching socket. Leave Value blank to use Default. "
                      "Enable All numeric sockets to wire other parameters.", wraplength=320).pack(anchor="w")
            table = ttk.Frame(panel)
            table.pack(fill=tk.X, pady=5)
            self.field_rows = []
            for col, label in enumerate(("Name", "Type", "Default", "Value")):
                ttk.Label(table, text=label).grid(row=0, column=col, sticky="w")
                table.columnconfigure(col, weight=1)

            def add(field=None):
                f = field or dict(name="", type="int", default=0)
                row = table.grid_size()[1]
                variables = [tk.StringVar(value=str(f.get(key, ""))) for key in ("name", "type", "default", "value")]
                item = (f.get("name"), variables)
                self.field_rows.append(item)
                for col, var in enumerate(variables):
                    widget = (ttk.Combobox(table, textvariable=var, values=("int", "float"),
                                           width=5, state="readonly") if col == 1 else
                              ttk.Entry(table, width=9, textvariable=var))
                    widget.grid(row=row, column=col, sticky="ew", padx=1, pady=2)

                def remove():
                    self.field_rows.remove(item)
                    for w in table.grid_slaves(row=row):
                        w.destroy()
                ttk.Button(table, text="×", width=3, command=remove).grid(row=row, column=4)

            for field in node["fields"]:
                add(field)
            ttk.Button(panel, text="+ Add input", command=add).pack(fill=tk.X)
        else:
            ttk.Label(panel, text="Absolute uses only a. Other operations use a and b. Integer division truncates toward zero.",
                      wraplength=305).pack(anchor="w")
            self.math_type = tk.StringVar(value=node.get("dtype", "int"))
            params = {**SPECS["scalar_math"]["params"], **node.get("params", {})}
            controls = ttk.Frame(panel)
            controls.pack(fill=tk.X, pady=6)
            dtype = ttk.Combobox(controls, textvariable=self.math_type, values=("int", "float"),
                                 state="readonly", width=7)
            dtype.pack(side=tk.LEFT)
            op = self.param_vars["operation"] = tk.StringVar(value=params["operation"])
            picker = ttk.Combobox(controls, textvariable=op, state="readonly")
            picker.pack(side=tk.LEFT, padx=5)

            def choices(*_):
                options = FLOAT_OPS if self.math_type.get() == "float" else tuple(OPS)
                picker.configure(values=options)
                if op.get() not in options:
                    op.set("add")
            choices()
            dtype.bind("<<ComboboxSelected>>", choices)
            operands = ttk.Frame(panel)
            operands.pack(fill=tk.X)
            rows = {key: ttk.Frame(operands) for key in ("a", "b")}
            for key, row in rows.items():
                row.pack(fill=tk.X, pady=2)
                ttk.Label(row, text=key, width=5).pack(side=tk.LEFT)
                var = self.param_vars[key] = tk.StringVar(value=str(params[key]))
                if key in node.get("scalars", {}):
                    source, pin = node["scalars"][key]
                    ttk.Button(row, text=f"{source}.{pin} ×",
                               command=lambda k=key: self._set_scalar(node["id"], k, None)).pack(side=tk.LEFT)
                else:
                    ttk.Entry(row, textvariable=var).pack(side=tk.LEFT, expand=True, fill=tk.X)

            def show_operands(*_):
                if op.get() == "absolute":
                    rows["b"].pack_forget()
                else:
                    rows["b"].pack(fill=tk.X, pady=2)
            picker.bind("<<ComboboxSelected>>", show_operands)
            show_operands()
        ttk.Button(panel, text="Apply", command=self.apply_params).pack(fill=tk.X, pady=6)

    def _apply_scalar(self, node):
        # Validate a complete draft so a failed rename or type change cannot break a wire.
        nodes = copy.deepcopy({n["id"]: n for n in self.graph["nodes"]})
        draft = nodes[node["id"]]
        try:
            if node["type"] == "input":
                fields, renamed = [], {}
                for old, variables in self.field_rows:
                    name, kind, default, value = (var.get().strip() for var in variables)
                    parse = int if kind == "int" else float
                    field = dict(name=name, type=kind, default=parse(default))
                    if value:
                        field["value"] = parse(value)
                    fields.append(field)
                    if old:
                        renamed[old] = name
                draft["fields"] = fields
                for other in nodes.values():
                    for wire in other.get("scalars", {}).values():
                        if wire[0] == node["id"]:
                            if wire[1] not in renamed:
                                raise ValueError(f"Disconnect {wire[1]} before removing it")
                            wire[1] = renamed[wire[1]]
            else:
                draft["dtype"] = self.math_type.get()
                parse = int if draft["dtype"] == "int" else float
                draft["params"] = {"operation": self.param_vars["operation"].get()}
                for key in scalar_params(draft, SPECS):
                    draft["params"][key] = parse(self.param_vars[key].get())
                if draft["params"]["operation"] == "absolute":
                    draft.get("scalars", {}).pop("b", None)
            resolve_scalars(nodes, SPECS)
        except ValueError as error:
            messagebox.showerror("Invalid scalar", str(error))
            return False
        if list(nodes.values()) != self.graph["nodes"]:
            self.graph["nodes"] = list(nodes.values())
            self.select(node["id"])
            self.schedule_previews()
        return True

    def _build_output_settings(self) -> None:
        export = ttk.LabelFrame(self.inspector_body, text="Export stitched heightmap", padding=10)
        export.pack(fill=tk.X)
        ttk.Label(export, text="Connect height and optionally a ridge map.").grid(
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
        if node["type"] in KINDS:
            return self._apply_scalar(node)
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
        if kind == "input":
            existing = next((n for n in self.graph["nodes"] if n["type"] == kind), None)
            if existing:
                self.select(existing["id"])
                self.status.set("Add more values in the existing Input block.")
                return
        used = {n["id"] for n in self.graph["nodes"]}
        index = 1
        while f"{kind}_{index}" in used:
            index += 1
        node_id = f"{kind}_{index}"
        x, y = position if position is not None else (
            round(self.canvas.canvasx(70) / self.zoom),
            round(self.canvas.canvasy(70) / self.zoom))
        if kind in CHUNK_TYPES:
            self.graph["version"] = 2
        self.graph["nodes"].append({"id": node_id, "type": kind, "x": x, "y": y,
                                     "params": copy.deepcopy(SPECS[kind]["params"]), "inputs": {}})
        if kind == "input":
            self._node(node_id)["fields"] = [dict(name="Seed", type="int", default=42)]
        self.select(node_id)
        self.schedule_previews()

    def delete_selected(self, _event: tk.Event | None = None) -> None:
        if not self.selected:
            return
        node_id = self.selected
        if self._node(node_id)["type"] in ("output", "input"):
            self.status.set("Input and Output blocks are permanent")
            return
        self.graph["nodes"] = [n for n in self.graph["nodes"] if n["id"] != node_id]
        for node in self.graph["nodes"]:
            if "scalars" in node:
                node["scalars"] = {k: v for k, v in node["scalars"].items() if v[0] != node_id}
            node["inputs"] = {p: s for p, s in node.get("inputs", {}).items() if s != node_id}
            node["ports"] = {p: s for p, s in node.get("ports", {}).items() if p in node["inputs"]}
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
        self.fit_graph()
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
            self.fit_graph()
            self.schedule_previews()
        except (OSError, ValueError, KeyError) as error:
            messagebox.showerror("Could not open graph", str(error))

    def save_graph(self, as_new: bool = False, unity: bool = False) -> None:
        try:
            if not self.apply_params():
                return
            self._store_export_settings()
            validate_graph(self.graph)
            path = self.graph_path
            if as_new or path is None:
                options = {}
                if unity:
                    presets = MODEL_DIR / "Presets"
                    presets.mkdir(parents=True, exist_ok=True)
                    options = dict(initialdir=str(presets), initialfile=path.name if path else "custom.terrain.json")
                chosen = filedialog.asksaveasfilename(defaultextension=".json", **options,
                    filetypes=[("Terrain graph", "*.json")])
                if not chosen:
                    return
                path = Path(chosen)
            path.write_text(json.dumps(self.graph, indent=2, allow_nan=False), encoding="utf-8")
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
            if self.graph_path and path.with_suffix(".json").resolve() == self.graph_path.resolve():
                raise ValueError("Choose a PNG name whose metadata will not overwrite the graph")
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

from typing import List, Callable, Optional
import gi

gi.require_version('Gtk', '3.0')
from gi.repository import Gtk, Gdk, Pango
from monoflac.core.playlist_manager import TrackInfo, parse_uri_list

def format_seconds(seconds: float) -> str:
    total_sec = int(round(seconds))
    mins = total_sec // 60
    secs = total_sec % 60
    return f"{mins:02d}:{secs:02d}"

class PlaylistView(Gtk.Box):
    """
    Displays the current playlist in a crisp TreeView and supports Drag-and-Drop
    from any Linux desktop file manager (Nautilus, Dolphin, Thunar, etc.).
    """
    def __init__(
        self,
        on_track_activated: Optional[Callable[[int], None]] = None,
        on_files_dropped: Optional[Callable[[List[str]], None]] = None,
        on_remove_track: Optional[Callable[[int], None]] = None,
    ):
        super().__init__(orientation=Gtk.Orientation.VERTICAL, spacing=4)
        self.on_track_activated = on_track_activated
        self.on_files_dropped = on_files_dropped
        self.on_remove_track = on_remove_track
        self.tracks: List[TrackInfo] = []

        # Store: 0: num (str), 1: title (str), 2: artist (str), 3: duration (str), 4: format (str), 5: index (int)
        self.list_store = Gtk.ListStore(str, str, str, str, str, int)

        self.tree_view = Gtk.TreeView(model=self.list_store)
        self.tree_view.set_headers_visible(True)
        self.tree_view.get_selection().set_mode(Gtk.SelectionMode.SINGLE)
        self.tree_view.connect("row-activated", self._on_row_activated)
        self.tree_view.connect("key-press-event", self._on_key_press)

        self._build_columns()
        self._setup_drag_and_drop()

        scrolled = Gtk.ScrolledWindow()
        scrolled.set_policy(Gtk.PolicyType.AUTOMATIC, Gtk.PolicyType.AUTOMATIC)
        scrolled.set_overlay_scrolling(False)
        scrolled.add(self.tree_view)

        self.pack_start(scrolled, True, True, 0)

    def _build_columns(self) -> None:
        columns_def = [
            ("#", 0, 40),
            ("Title", 1, 200),
            ("Artist", 2, 140),
            ("Time", 3, 60),
            ("Format / Quality", 4, 180),
        ]

        for title, col_idx, min_width in columns_def:
            renderer = Gtk.CellRendererText()
            renderer.set_property("ellipsize", Pango.EllipsizeMode.END)
            if col_idx in (0, 3, 4):
                renderer.set_property("family", "monospace")
                renderer.set_property("foreground", "#888888")
            else:
                renderer.set_property("foreground", "#ffffff")

            column = Gtk.TreeViewColumn(title, renderer, text=col_idx)
            column.set_min_width(min_width)
            column.set_resizable(True)
            self.tree_view.append_column(column)

    def _setup_drag_and_drop(self) -> None:
        targets = [
            Gtk.TargetEntry.new("text/uri-list", 0, 0)
        ]
        self.tree_view.drag_dest_set(
            Gtk.DestDefaults.ALL,
            targets,
            Gdk.DragAction.COPY
        )
        self.tree_view.connect("drag-data-received", self._on_drag_data_received)

    def _on_drag_data_received(
        self, widget, context, x, y, data, info, time
    ) -> None:
        raw_text = data.get_text()
        if not raw_text and data.get_data():
            try:
                raw_text = data.get_data().decode("utf-8")
            except Exception:
                pass

        if raw_text:
            paths = parse_uri_list(raw_text)
            if paths and self.on_files_dropped:
                self.on_files_dropped(paths)
                context.finish(True, False, time)
                return

        context.finish(False, False, time)

    def _on_row_activated(self, tree: Gtk.TreeView, path: Gtk.TreePath, column: Gtk.TreeViewColumn) -> None:
        model_iter = self.list_store.get_iter(path)
        if model_iter:
            track_idx = self.list_store.get_value(model_iter, 5)
            if self.on_track_activated:
                self.on_track_activated(track_idx)

    def _on_key_press(self, widget, event: Gdk.EventKey) -> bool:
        # Check for Delete key (Gdk.KEY_Delete = 0xffff)
        if event.keyval == Gdk.KEY_Delete:
            selected_idx = self.get_selected_track_index()
            if selected_idx is not None and self.on_remove_track:
                self.on_remove_track(selected_idx)
                return True
        return False

    def set_tracks(self, tracks: List[TrackInfo]) -> None:
        self.tracks = tracks
        self.list_store.clear()
        for idx, t in enumerate(tracks):
            dur_str = format_seconds(t.duration)
            badge_str = t.format_badge()
            self.list_store.append([
                f"{idx + 1:02d}",
                t.title,
                t.artist,
                dur_str,
                badge_str,
                idx
            ])

    def set_active_track_index(self, index: int) -> None:
        if 0 <= index < len(self.list_store):
            path = Gtk.TreePath.new_from_indices([index])
            self.tree_view.get_selection().select_path(path)
            self.tree_view.scroll_to_cell(path, None, True, 0.5, 0.0)

    def get_selected_track_index(self) -> Optional[int]:
        model, model_iter = self.tree_view.get_selection().get_selected()
        if model_iter:
            return model.get_value(model_iter, 5)
        return None

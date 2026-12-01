import os
from typing import List, Callable, Optional
import gi

gi.require_version('Gtk', '3.0')
from gi.repository import Gtk, Gdk, Pango
from monoflac.core.playlist_manager import TrackInfo, parse_uri_list


def format_seconds(seconds: float) -> str:
    total_sec = int(round(max(0.0, seconds)))
    mins = total_sec // 60
    secs = total_sec % 60
    return f"{mins:02d}:{secs:02d}"


class PlaylistView(Gtk.Box):
    """
    Minimalist Audacious-style playlist table displaying only:
    #, Title, Artist, and Time.
    Supports drag-and-drop internal reordering, external file/folder drops,
    and Delete key removal.
    """

    def __init__(
        self,
        on_track_activated: Optional[Callable[[int], None]] = None,
        on_files_dropped: Optional[Callable[[List[str]], None]] = None,
        on_remove_track: Optional[Callable[[int], None]] = None,
        on_tracks_reordered: Optional[Callable[[List[TrackInfo]], None]] = None,
        on_track_reordered: Optional[Callable[[List[int]], None]] = None,
    ):
        super().__init__(orientation=Gtk.Orientation.VERTICAL, spacing=0)
        self.on_track_activated = on_track_activated
        self.on_files_dropped = on_files_dropped
        self.on_remove_track = on_remove_track
        self.on_tracks_reordered = on_tracks_reordered or (
            (lambda trks: on_track_reordered([i for i in range(len(trks))])) if on_track_reordered else None
        )
        self.on_track_reordered = on_track_reordered
        self.tracks: List[TrackInfo] = []
        self._active_index: int = -1
        self._is_updating: bool = False

        # Store: 0: num/indicator, 1: title, 2: artist, 3: duration, 4: track_index
        self.list_store = Gtk.ListStore(str, str, str, str, int)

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
            ("#", 0, 42, False, 0.5),
            ("Title", 1, 240, True, 0.0),
            ("Artist", 2, 160, True, 0.0),
            ("Time", 3, 64, False, 1.0),
        ]

        for title, col_idx, min_width, can_expand, xalign in columns_def:
            renderer = Gtk.CellRendererText()
            renderer.set_property("ellipsize", Pango.EllipsizeMode.END)
            renderer.set_property("xalign", xalign)
            if col_idx in (0, 3):
                renderer.set_property("family", "monospace")
                renderer.set_property("foreground", "#888888")
            elif col_idx == 2:
                renderer.set_property("foreground", "#b8b8b8")
            else:
                renderer.set_property("foreground", "#ffffff")

            column = Gtk.TreeViewColumn(title, renderer, text=col_idx)
            column.set_min_width(min_width)
            column.set_resizable(True)
            if can_expand:
                column.set_expand(True)
            self.tree_view.append_column(column)

    def _setup_drag_and_drop(self) -> None:
        self.tree_view.set_reorderable(True)
        self.tree_view.drag_dest_add_uri_targets()
        self.tree_view.connect("drag-data-received", self._on_drag_data_received)
        self.list_store.connect("row-deleted", self._on_row_deleted)

    def _refresh_row_numbers(self) -> None:
        for i in range(len(self.list_store)):
            it = self.list_store.get_iter(Gtk.TreePath.new_from_indices([i]))
            marker = "▶" if i == self._active_index else f"{i + 1:02d}"
            self.list_store.set_value(it, 0, marker)
            self.list_store.set_value(it, 4, i)

    def _on_row_deleted(self, model, path) -> None:
        if self._is_updating or len(self.list_store) == 0:
            return

        new_tracks = []
        for i in range(len(self.list_store)):
            it = self.list_store.get_iter(Gtk.TreePath.new_from_indices([i]))
            orig_idx = self.list_store.get_value(it, 4)
            if 0 <= orig_idx < len(self.tracks):
                new_tracks.append(self.tracks[orig_idx])

        if len(new_tracks) == len(self.tracks):
            playing_track = (
                self.tracks[self._active_index]
                if 0 <= self._active_index < len(self.tracks)
                else None
            )
            self.tracks = new_tracks
            if playing_track is not None:
                self._active_index = next(
                    (idx for idx, t in enumerate(self.tracks) if t is playing_track),
                    -1,
                )
            self._refresh_row_numbers()

            if self.on_tracks_reordered:
                self.on_tracks_reordered(self.tracks)
            elif self.on_track_reordered:
                self.on_track_reordered([i for i in range(len(self.tracks))])

    def _on_drag_data_received(
        self, widget, context, x, y, data, info, time
    ) -> None:
        target_name = data.get_target().name()
        if target_name not in ("text/uri-list", "STRING", "UTF8_STRING", "text/plain"):
            return

        raw_text = data.get_text()
        if not raw_text and data.get_data():
            try:
                raw_text = data.get_data().decode("utf-8")
            except Exception:
                pass

        if raw_text and ("file://" in raw_text or "\n" in raw_text or os.path.sep in raw_text):
            paths = parse_uri_list(raw_text)
            if paths and self.on_files_dropped:
                self.on_files_dropped(paths)
                context.finish(True, False, time)
                return

        context.finish(False, False, time)

    def move_track(self, src_index: int, dest_index: int) -> bool:
        if not (0 <= src_index < len(self.tracks)):
            return False
        if not (0 <= dest_index < len(self.tracks)):
            return False
        if src_index == dest_index:
            return True

        track = self.tracks.pop(src_index)
        self.tracks.insert(dest_index, track)

        self.set_tracks(self.tracks)

        if self.on_tracks_reordered:
            self.on_tracks_reordered(self.tracks)
        elif self.on_track_reordered:
            self.on_track_reordered([i for i in range(len(self.tracks))])

        return True

    def _on_row_activated(self, tree: Gtk.TreeView, path: Gtk.TreePath, column: Gtk.TreeViewColumn) -> None:
        model_iter = self.list_store.get_iter(path)
        if model_iter:
            track_idx = self.list_store.get_value(model_iter, 4)
            if self.on_track_activated:
                self.on_track_activated(track_idx)

    def _on_key_press(self, widget, event: Gdk.EventKey) -> bool:
        if event.keyval == Gdk.KEY_Delete:
            selected_idx = self.get_selected_track_index()
            if selected_idx is not None and self.on_remove_track:
                self.on_remove_track(selected_idx)
                return True
        return False

    def set_tracks(self, tracks: List[TrackInfo]) -> None:
        self._is_updating = True
        try:
            self.tracks = list(tracks)
            self._active_index = -1
            self.list_store.clear()
            for idx, t in enumerate(tracks):
                dur_str = format_seconds(t.duration) if t.duration > 0 else "--:--"
                self.list_store.append([
                    f"{idx + 1:02d}",
                    t.title,
                    t.artist,
                    dur_str,
                    idx,
                ])
        finally:
            self._is_updating = False

    def update_track_duration(self, index: int, duration_sec: float) -> None:
        if 0 <= index < len(self.list_store) and duration_sec > 0:
            it = self.list_store.get_iter(Gtk.TreePath.new_from_indices([index]))
            self.list_store.set_value(it, 3, format_seconds(duration_sec))

    def set_active_track_index(self, index: int) -> None:
        self._active_index = index
        self._refresh_row_numbers()
        if 0 <= index < len(self.list_store):
            path = Gtk.TreePath.new_from_indices([index])
            self.tree_view.get_selection().select_path(path)
            self.tree_view.scroll_to_cell(path, None, True, 0.5, 0.0)

    def get_selected_track_index(self) -> Optional[int]:
        model, model_iter = self.tree_view.get_selection().get_selected()
        if model_iter:
            return model.get_value(model_iter, 4)
        return None

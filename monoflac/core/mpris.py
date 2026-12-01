from typing import Optional, Callable, Dict, Any
from gi.repository import Gio, GLib

MPRIS_OBJECT_PATH = "/org/mpris/MediaPlayer2"
MPRIS_BUS_NAME = "org.mpris.MediaPlayer2.monoflac"
MPRIS_ROOT_IFACE = "org.mpris.MediaPlayer2"
MPRIS_PLAYER_IFACE = "org.mpris.MediaPlayer2.Player"

MPRIS_INTROSPECTION_XML = """
<node>
  <interface name="org.mpris.MediaPlayer2">
    <method name="Raise"/>
    <method name="Quit"/>
    <property name="CanQuit" type="b" access="read"/>
    <property name="CanRaise" type="b" access="read"/>
    <property name="HasTrackList" type="b" access="read"/>
    <property name="Identity" type="s" access="read"/>
    <property name="DesktopEntry" type="s" access="read"/>
    <property name="SupportedUriSchemes" type="as" access="read"/>
    <property name="SupportedMimeTypes" type="as" access="read"/>
  </interface>
  <interface name="org.mpris.MediaPlayer2.Player">
    <method name="Next"/>
    <method name="Previous"/>
    <method name="Pause"/>
    <method name="PlayPause"/>
    <method name="Stop"/>
    <method name="Play"/>
    <method name="Seek">
      <arg direction="in" name="Offset" type="x"/>
    </method>
    <property name="PlaybackStatus" type="s" access="read"/>
    <property name="Metadata" type="a{sv}" access="read"/>
    <property name="CanGoNext" type="b" access="read"/>
    <property name="CanGoPrevious" type="b" access="read"/>
    <property name="CanPlay" type="b" access="read"/>
    <property name="CanPause" type="b" access="read"/>
    <property name="CanSeek" type="b" access="read"/>
    <property name="CanControl" type="b" access="read"/>
  </interface>
</node>
"""


class MPRISService:
    """
    Lightweight MPRIS2 D-Bus service using PyGObject Gio.
    Allows hardware keyboard media keys (XF86AudioPlay/Next/Prev/Stop) and
    `playerctl` to control MonoFLAC even when the window is unfocused.
    """

    def __init__(
        self,
        on_play: Optional[Callable[[], None]] = None,
        on_pause: Optional[Callable[[], None]] = None,
        on_play_pause: Optional[Callable[[], None]] = None,
        on_stop: Optional[Callable[[], None]] = None,
        on_next: Optional[Callable[[], None]] = None,
        on_previous: Optional[Callable[[], None]] = None,
        on_seek: Optional[Callable[[float], None]] = None,
        on_raise: Optional[Callable[[], None]] = None,
        on_quit: Optional[Callable[[], None]] = None,
    ) -> None:
        self._on_play = on_play
        self._on_pause = on_pause
        self._on_play_pause = on_play_pause
        self._on_stop = on_stop
        self._on_next = on_next
        self._on_previous = on_previous
        self._on_seek = on_seek
        self._on_raise = on_raise
        self._on_quit = on_quit

        self.playback_status: str = "Stopped"
        self.metadata: Dict[str, Any] = {}

        self._connection: Optional[Gio.DBusConnection] = None
        self._reg_ids: list[int] = []
        self._name_owner_id: int = 0

    def start(self) -> bool:
        try:
            self._connection = Gio.bus_get_sync(Gio.BusType.SESSION, None)
            node_info = Gio.DBusNodeInfo.new_for_xml(MPRIS_INTROSPECTION_XML)
            for iface in node_info.interfaces:
                reg_id = self._connection.register_object(
                    MPRIS_OBJECT_PATH,
                    iface,
                    self._dbus_method_call,
                    self._dbus_get_property,
                    None,
                )
                self._reg_ids.append(reg_id)

            self._name_owner_id = Gio.bus_own_name_on_connection(
                self._connection,
                MPRIS_BUS_NAME,
                Gio.BusNameOwnerFlags.NONE,
                None,
                None,
            )
            return True
        except Exception:
            self._connection = None
            self._reg_ids.clear()
            self._name_owner_id = 0
            return False

    def stop(self) -> None:
        if self._name_owner_id:
            try:
                Gio.bus_unown_name(self._name_owner_id)
            except Exception:
                pass
            self._name_owner_id = 0
        if self._connection:
            for reg_id in self._reg_ids:
                try:
                    self._connection.unregister_object(reg_id)
                except Exception:
                    pass
            self._reg_ids.clear()
            self._connection = None

    def handle_method_call(self, interface: str, method: str, params: tuple) -> None:
        if interface == MPRIS_ROOT_IFACE:
            if method == "Raise" and self._on_raise:
                self._on_raise()
            elif method == "Quit" and self._on_quit:
                self._on_quit()
        elif interface == MPRIS_PLAYER_IFACE:
            if method == "Play" and self._on_play:
                self._on_play()
            elif method == "Pause" and self._on_pause:
                self._on_pause()
            elif method == "PlayPause" and self._on_play_pause:
                self._on_play_pause()
            elif method == "Stop" and self._on_stop:
                self._on_stop()
            elif method == "Next" and self._on_next:
                self._on_next()
            elif method == "Previous" and self._on_previous:
                self._on_previous()
            elif method == "Seek" and self._on_seek and params:
                offset_sec = float(params[0]) / 1_000_000.0
                self._on_seek(offset_sec)

    def _dbus_method_call(
        self, connection, sender, object_path, interface_name, method_name, parameters, invocation
    ) -> None:
        try:
            params = parameters.unpack() if parameters is not None else ()
            GLib.idle_add(self._invoke_on_main, interface_name, method_name, params)
        finally:
            invocation.return_value(None)

    def _invoke_on_main(self, interface_name: str, method_name: str, params: tuple) -> bool:
        self.handle_method_call(interface_name, method_name, params)
        return False

    def _metadata_to_variant_dict(self) -> Dict[str, GLib.Variant]:
        out: Dict[str, GLib.Variant] = {}
        if "mpris:trackid" in self.metadata:
            out["mpris:trackid"] = GLib.Variant("o", self.metadata["mpris:trackid"])
        if "mpris:length" in self.metadata:
            out["mpris:length"] = GLib.Variant("x", int(self.metadata["mpris:length"]))
        if "xesam:title" in self.metadata:
            out["xesam:title"] = GLib.Variant("s", str(self.metadata["xesam:title"]))
        if "xesam:artist" in self.metadata:
            out["xesam:artist"] = GLib.Variant("as", list(self.metadata["xesam:artist"]))
        if "xesam:album" in self.metadata:
            out["xesam:album"] = GLib.Variant("s", str(self.metadata["xesam:album"]))
        return out

    def _dbus_get_property(
        self, connection, sender, object_path, interface_name, property_name
    ) -> Optional[GLib.Variant]:
        if interface_name == MPRIS_ROOT_IFACE:
            props = {
                "CanQuit": GLib.Variant("b", True),
                "CanRaise": GLib.Variant("b", True),
                "HasTrackList": GLib.Variant("b", False),
                "Identity": GLib.Variant("s", "MonoFLAC"),
                "DesktopEntry": GLib.Variant("s", "monoflac"),
                "SupportedUriSchemes": GLib.Variant("as", ["file"]),
                "SupportedMimeTypes": GLib.Variant(
                    "as", ["audio/flac", "audio/wav", "audio/ogg", "audio/mpeg"]
                ),
            }
            return props.get(property_name)
        elif interface_name == MPRIS_PLAYER_IFACE:
            props = {
                "PlaybackStatus": GLib.Variant("s", self.playback_status),
                "Metadata": GLib.Variant("a{sv}", self._metadata_to_variant_dict()),
                "CanGoNext": GLib.Variant("b", True),
                "CanGoPrevious": GLib.Variant("b", True),
                "CanPlay": GLib.Variant("b", True),
                "CanPause": GLib.Variant("b", True),
                "CanSeek": GLib.Variant("b", True),
                "CanControl": GLib.Variant("b", True),
            }
            return props.get(property_name)
        return None

    def _emit_properties_changed(self, changed: Dict[str, GLib.Variant]) -> None:
        if not self._connection:
            return
        try:
            self._connection.emit_signal(
                None,
                MPRIS_OBJECT_PATH,
                "org.freedesktop.DBus.Properties",
                "PropertiesChanged",
                GLib.Variant("(sa{sv}as)", (MPRIS_PLAYER_IFACE, changed, [])),
            )
        except Exception:
            pass

    def update_playback_status(self, status: str) -> None:
        self.playback_status = status
        self._emit_properties_changed({"PlaybackStatus": GLib.Variant("s", status)})

    def update_metadata(
        self,
        title: str,
        artist: str,
        album: str,
        duration_sec: float,
        track_id: str = "/org/mpris/MediaPlayer2/monoflac/track/0",
    ) -> None:
        self.metadata = {
            "mpris:trackid": track_id,
            "mpris:length": int(max(0.0, duration_sec) * 1_000_000),
            "xesam:title": title or "Unknown Title",
            "xesam:artist": [artist or "Unknown Artist"],
            "xesam:album": album or "",
        }
        self._emit_properties_changed(
            {"Metadata": GLib.Variant("a{sv}", self._metadata_to_variant_dict())}
        )

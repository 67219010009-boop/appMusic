from dataclasses import dataclass
import os
import re
from typing import List, Optional

@dataclass
class LyricLine:
    time_sec: float
    text: str

_TIMESTAMP_REGEX = re.compile(r'\[(\d{1,2}):(\d{2})(?:[.:](\d{1,3}))?\]')

def parse_lrc(content: str) -> List[LyricLine]:
    """
    Parses LRC content and returns a chronologically sorted list of LyricLine objects.
    Supports single or multiple timestamps per line: [00:10.50][00:20.50]Repeated lyric
    """
    if not content:
        return []

    lines: List[LyricLine] = []
    
    for raw_line in content.splitlines():
        line = raw_line.strip()
        if not line:
            continue

        # Find all timestamp matches in this line
        matches = list(_TIMESTAMP_REGEX.finditer(line))
        if not matches:
            continue

        # The text is everything after the last timestamp
        last_match = matches[-1]
        text = line[last_match.end():].strip()

        for match in matches:
            minutes = int(match.group(1))
            seconds = int(match.group(2))
            frac_str = match.group(3)
            
            if frac_str:
                if len(frac_str) == 1:
                    frac = int(frac_str) / 10.0
                elif len(frac_str) == 2:
                    frac = int(frac_str) / 100.0
                else:
                    frac = int(frac_str[:3]) / 1000.0
            else:
                frac = 0.0

            total_sec = minutes * 60.0 + seconds + frac
            lines.append(LyricLine(time_sec=total_sec, text=text))

    # Sort lines chronologically
    lines.sort(key=lambda item: item.time_sec)
    return lines

def find_active_lyric_index(lyrics: List[LyricLine], position_sec: float) -> int:
    """
    Finds the index of the currently active lyric line for the given playback time.
    Returns -1 if playback position is before the first lyric line.
    """
    if not lyrics:
        return -1

    # Linear or binary search; list is sorted and typically small (<200 lines)
    active_idx = -1
    for idx, item in enumerate(lyrics):
        if position_sec >= item.time_sec:
            active_idx = idx
        else:
            break

    return active_idx

def load_lyrics_for_file(audio_path: str) -> List[LyricLine]:
    """
    Attempts to load synced lyrics for an audio file:
    1. Checks for a .lrc file in the same directory with the same basename.
    2. Checks for embedded 'LYRICS' or 'UNSYNCEDLYRICS' Vorbis tags in the audio file.
    """
    if not audio_path or not os.path.exists(audio_path):
        return []

    base, _ = os.path.splitext(audio_path)
    lrc_candidate = base + ".lrc"

    if os.path.isfile(lrc_candidate):
        try:
            with open(lrc_candidate, "r", encoding="utf-8", errors="replace") as f:
                return parse_lrc(f.read())
        except Exception:
            pass

    # Try reading embedded metadata if mutagen is available
    try:
        from mutagen.flac import FLAC
        audio = FLAC(audio_path)
        for tag in ("lyrics", "unsyncedlyrics"):
            values = audio.get(tag) or audio.get(tag.upper())
            if values and values[0]:
                parsed = parse_lrc(values[0])
                if parsed:
                    return parsed
    except Exception:
        pass

    return []

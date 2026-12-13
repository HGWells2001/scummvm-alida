#!/usr/bin/env python3
"""Read the disc layout and media headers without extracting game data."""

import argparse
from collections import Counter
import json
from pathlib import Path
import struct
import sys


def read_exact(stream, length):
    data = stream.read(length)
    if len(data) != length:
        raise ValueError("truncated read")
    return data


def atoms(stream, start, end):
    while start < end:
        if end - start < 8:
            raise ValueError("truncated atom header")
        stream.seek(start)
        size, tag = struct.unpack(">I4s", read_exact(stream, 8))
        header_size = 8
        if size == 1:
            size, = struct.unpack(">Q", read_exact(stream, 8))
            header_size = 16
        elif size == 0:
            size = end - start
        if size < header_size or size > end - start:
            raise ValueError("invalid atom size")
        yield tag, start + header_size, start + size
        start += size


def quicktime_tracks(stream, length):
    def containers(start, end, tag):
        for kind, body, limit in atoms(stream, start, end):
            if kind == tag:
                yield body, limit

    found_movie = False
    for movie in containers(0, length, b"moov"):
        found_movie = True
        for track in containers(*movie, b"trak"):
            for media in containers(*track, b"mdia"):
                handler = b"????"
                for body, limit in containers(*media, b"hdlr"):
                    if limit - body < 12:
                        raise ValueError("short handler")
                    stream.seek(body + 8)
                    handler = read_exact(stream, 4)
                codecs = []
                for info in containers(*media, b"minf"):
                    for table in containers(*info, b"stbl"):
                        for body, limit in containers(*table, b"stsd"):
                            if limit - body < 8:
                                raise ValueError("short sample-description header")
                            stream.seek(body + 4)
                            count, = struct.unpack(">I", read_exact(stream, 4))
                            entries = list(atoms(stream, body + 8, limit))
                            if len(entries) != count:
                                raise ValueError("inconsistent sample-description count")
                            codecs.extend(tag for tag, _, _ in entries)
                yield handler, codecs
    if not found_movie:
        raise ValueError("movie header not found")


def audio_form(stream, length):
    stream.seek(0)
    _, size, kind = struct.unpack(">4sI4s", read_exact(stream, 12))
    limit = size + 8
    if limit > length or kind not in (b"AIFF", b"AIFC"):
        raise ValueError("invalid AIFF form")
    position = 12
    while position + 8 <= limit:
        stream.seek(position)
        tag, count = struct.unpack(">4sI", read_exact(stream, 8))
        if count > limit - position - 8:
            raise ValueError("invalid AIFF chunk size")
        if tag == b"COMM":
            if count < (22 if kind == b"AIFC" else 18):
                raise ValueError("short AIFF common chunk")
            stream.seek(18, 1)
            return kind, read_exact(stream, 4) if kind == b"AIFC" else b"NONE"
        position += 8 + count + (count % 2)
    raise ValueError("AIFF common chunk not found")


def label(code):
    return code.decode("ascii", errors="backslashreplace")


def inspect(root):
    counts, movies, tracks, audio = (Counter() for _ in range(4))
    issues = []
    for path in sorted(root.rglob("*")):
        if not path.is_file():
            continue
        extension = path.suffix.lower()
        counts[extension] += 1
        if extension not in (".aif", ".mov"):
            continue
        try:
            length = path.stat().st_size
            if length == 0 and path.parent.name.upper() == "RESOURCE.FRK":
                movies["empty RESOURCE.FRK"] += 1
                continue
            with path.open("rb") as stream:
                prefix = read_exact(stream, 4)
                if prefix == b"FORM":
                    kind, codec = audio_form(stream, length)
                    audio[f"{label(kind)}/{label(codec)}"] += 1
                else:
                    descriptions = list(quicktime_tracks(stream, length))
                    if not descriptions:
                        raise ValueError("movie has no media tracks")
                    movies[extension] += 1
                    for handler, codecs in descriptions:
                        for codec in codecs or [b"????"]:
                            tracks[f"{label(handler)}/{label(codec)}"] += 1
        except (OSError, ValueError) as error:
            issues.append({"file": str(path.relative_to(root)), "error": str(error)})
    return {"files": counts, "quicktime_files": movies,
            "quicktime_tracks": tracks, "audio_forms": audio, "issues": issues}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game_root", type=Path)
    args = parser.parse_args()
    if not (args.game_root / "Alida Game" / "Alida.exe").is_file() or not (args.game_root / "Alida V").is_dir():
        parser.error("select the DVD root containing Alida Game/Alida.exe and Alida V")
    report = inspect(args.game_root)
    json.dump(report, sys.stdout, indent=2, sort_keys=True)
    print()
    return int(bool(report["issues"]))


if __name__ == "__main__":
    sys.exit(main())

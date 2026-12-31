#!/usr/bin/env python3
"""Build the scenario fixture: a small, invented, deterministic library.

Writes Music/, Podcasts/ and Playlists/ into the directory given as the
only argument. Every name is fictional; the audio is silence (ffmpeg),
the covers are flat two-tone PNG written here, the tags are ID3v2.3
written here — so the library never depends on anyone's media and two
runs give the same screens.

    python3 tools/ipod6g/fixture.py build-sim/fixture
"""

import os
import struct
import subprocess
import sys
import zlib

# ---------- the library: artists, albums, tracks (all invented) ----------
# One artist name long enough to exercise the two-column layout's title
# line, one multi-genre tag to exercise the genre splitter.
MUSIC = [
    ("Les Brumes d'Ardel", [
        ("Avril", 2024, "Pop", 0x2563EB,
         ["La Jetée", "Sous les Toits", "Dernier Tram"]),
        ("Octobre", 2025, "Pop", 0x7C3AED,
         ["Brouillard", "Rue des Lilas", "Minuit Vingt"]),
    ]),
    ("L'Ensemble Chromatique du Boulevard des Capucines", [
        ("Suites et Interludes", 2023, "Classical", 0x0D9488,
         ["Ouverture", "Sarabande", "Gigue", "Nocturne"]),
    ]),
    ("Nadir", [
        ("Électrons Libres", 2026, "Electro, Ballad", 0xDC2626,
         ["Oscillateur", "Phase Deux", "Courant Faible", "Terre"]),
    ]),
]

PODCASTS = [
    ("Chroniques du Phare", 0x475569, [
        "Épisode 1 - Le Gardien",      # hyphen: the theme font has no em dash
        "Épisode 2 - La Tempête",
    ]),
    # more episodes than the database's command queue takes marks for
    # (three writes each, 31 slots): marking the show fills it
    ("Ondes du Large", 0x0F766E,
     ["Marée %d" % i for i in range(1, 13)]),
]

PLAYLIST = ("Route de Nuit", [
    "Music/Les Brumes d'Ardel/Avril/01 La Jetée.mp3",
    "Music/Nadir/Électrons Libres/02 Phase Deux.mp3",
    "Music/L'Ensemble Chromatique du Boulevard des Capucines/"
    "Suites et Interludes/04 Nocturne.mp3",
])


# ---------- covers: a flat colour with a darker band, written raw ----------
def png_bytes(rgb, size=200):
    def chunk(tag, data):
        c = tag + data
        return struct.pack(">I", len(data)) + c + struct.pack(">I", zlib.crc32(c))

    r, g, b = rgb >> 16 & 255, rgb >> 8 & 255, rgb & 255
    dark = bytes((r * 2 // 3, g * 2 // 3, b * 2 // 3))
    lite = bytes((r, g, b))
    raw = b""
    for y in range(size):
        row = dark if size // 3 <= y < size // 2 else lite
        raw += b"\0" + row * size
    return (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 9))
            + chunk(b"IEND", b""))


def png(path, rgb, size=200):
    with open(path, "wb") as f:
        f.write(png_bytes(rgb, size))


# ---------- tags: ID3v2.3, UTF-16 text frames, APIC for the cover ----------
def apic(cover):
    payload = b"\x00image/png\x00\x03\x00" + cover
    return b"APIC" + struct.pack(">I", len(payload)) + b"\0\0" + payload


def tag(frames):
    n = len(frames)
    synchsafe = struct.pack(">4B", n >> 21 & 127, n >> 14 & 127,
                            n >> 7 & 127, n & 127)
    return b"ID3\x03\x00\x00" + synchsafe + frames


def id3(title, artist, album, genre, year, track, cover):
    def text(tid, s):
        payload = b"\x01" + s.encode("utf-16")  # BOM included
        return tid + struct.pack(">I", len(payload)) + b"\0\0" + payload

    frames = (text(b"TIT2", title) + text(b"TPE1", artist)
              + text(b"TALB", album) + text(b"TCON", genre)
              + text(b"TYER", str(year)) + text(b"TRCK", str(track)))
    if cover:
        frames += apic(cover)
    return tag(frames)


def repicture(path, rgb, size=200):
    """A fixture file's embedded picture replaced, for a scenario: another
    colour, and with another size another length, which is all a cover's
    cache knows an embedded picture by. Its other tags and its time stay,
    so the database has nothing to index again."""
    with open(path, "rb") as f:
        data = f.read()
    n = struct.unpack(">4B", data[6:10])
    end = 10 + (n[0] << 21 | n[1] << 14 | n[2] << 7 | n[3])
    frames, at = b"", 10
    while at < end:
        length = 10 + struct.unpack(">I", data[at + 4:at + 8])[0]
        if data[at:at + 4] != b"APIC":
            frames += data[at:at + length]
        at += length
    times = os.stat(path)
    with open(path, "wb") as f:
        f.write(tag(frames + apic(png_bytes(rgb, size))) + data[end:])
    os.utime(path, ns=(times.st_atime_ns, times.st_mtime_ns))


# ---------- audio: silence at a length of its own per track ----------
def silence(cache, seconds):
    mp3 = os.path.join(cache, "%d.mp3" % seconds)
    if not os.path.exists(mp3):
        subprocess.run(
            ["ffmpeg", "-loglevel", "error", "-f", "lavfi",
             "-i", "anullsrc=r=44100:cl=mono", "-t", str(seconds),
             "-map_metadata", "-1", "-fflags", "+bitexact",
             "-b:a", "64k", mp3],
            check=True)
    with open(mp3, "rb") as f:
        data = f.read()
    if data.startswith(b"ID3"):  # strip any tag ffmpeg left; ours replaces it
        n = struct.unpack(">4B", data[6:10])
        data = data[10 + (n[0] << 21 | n[1] << 14 | n[2] << 7 | n[3]):]
    return data


def main(root):
    cache = os.path.join(root, ".cache")
    os.makedirs(cache, exist_ok=True)
    length = 61  # varied so the lists don't repeat one duration

    for artist, albums in MUSIC:
        for album, year, genre, colour, tracks in albums:
            d = os.path.join(root, "Music", artist, album)
            os.makedirs(d, exist_ok=True)
            png(os.path.join(d, "cover.png"), colour)
            with open(os.path.join(d, "cover.png"), "rb") as f:
                cover = f.read()
            for i, title in enumerate(tracks, 1):
                path = os.path.join(d, "%02d %s.mp3" % (i, title))
                with open(path, "wb") as f:
                    f.write(id3(title, artist, album, genre, year, i, cover))
                    f.write(silence(cache, length))
                length = 61 + (length + 13) % 120

    for show, colour, episodes in PODCASTS:
        d = os.path.join(root, "Podcasts", show)
        os.makedirs(d, exist_ok=True)
        png(os.path.join(d, "cover.png"), colour)
        with open(os.path.join(d, "cover.png"), "rb") as f:
            cover = f.read()
        for i, title in enumerate(episodes, 1):
            path = os.path.join(d, "%02d %s.mp3" % (i, title))
            with open(path, "wb") as f:
                f.write(id3(title, show, show, "Podcast", 2026, i, cover))
                f.write(silence(cache, 300 + 60 * i))

    d = os.path.join(root, "Playlists")
    os.makedirs(d, exist_ok=True)
    name, entries = PLAYLIST
    with open(os.path.join(d, name + ".m3u8"), "w", encoding="utf-8") as f:
        f.write("".join("/" + e + "\n" for e in entries))

    print("fixture: %s" % root)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__.strip())
    main(sys.argv[1])

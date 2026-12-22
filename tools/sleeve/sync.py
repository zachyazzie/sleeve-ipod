#!/usr/bin/env python3
"""Copies albums and playlists from a Subsonic/Navidrome server to an iPod (or the simulator's disk) and writes Sleeve's library and art packs."""
import argparse
import datetime
import hashlib
import json
import os
import secrets
import struct
import subprocess
import sys
import tempfile
import urllib.parse
import urllib.request

LIB_MAGIC = b"SLVL"
ART_MAGIC = b"SLVA"
VERSION = 2
LIB_VERSION = 4
PL_ART_MAGIC = b"SLVP"
PL_ART_SIZES = [(32, 32), (76, 76), (116, 116)]
ART_SIZES = [(32, 32), (76, 76), (116, 116), (40, 30), (152, 152)]


class Subsonic:
    def __init__(self, server, user, password):
        self.server = server.rstrip("/")
        self.user = user
        self.password = password

    def url(self, method, **params):
        salt = secrets.token_hex(6)
        token = hashlib.md5((self.password + salt).encode()).hexdigest()
        q = {"u": self.user, "t": token, "s": salt, "v": "1.16.1", "c": "sleeve-ipod", "f": "json"}
        q.update({k: v for k, v in params.items() if v is not None})
        return f"{self.server}/rest/{method}?{urllib.parse.urlencode(q, doseq=True)}"

    def call(self, method, **params):
        with urllib.request.urlopen(self.url(method, **params), timeout=30) as r:
            body = json.load(r)["subsonic-response"]
        if body.get("status") != "ok":
            raise RuntimeError(f"{method}: {body.get('error', {}).get('message', 'failed')}")
        return body

    def fetch(self, method, dest, **params):
        tmp = dest + ".part"
        with urllib.request.urlopen(self.url(method, **params), timeout=120) as r, open(tmp, "wb") as f:
            kind = r.headers.get("Content-Type", "")
            if "json" in kind or "xml" in kind or kind.startswith("text/"):
                raise RuntimeError(f"{method} returned {kind}")
            while chunk := r.read(1 << 20):
                f.write(chunk)
        os.replace(tmp, dest)


def sort_key(s):
    s = s.strip()
    if s.lower().startswith("the "):
        s = s[4:]
    return s.casefold()


def find_album(api, title):
    res = api.call("search3", query=title, albumCount=20, songCount=0, artistCount=0)
    albums = res.get("searchResult3", {}).get("album", [])
    exact = [a for a in albums if a["name"].casefold() == title.casefold()]
    return (exact or albums or [None])[0]


def read_bmp(path):
    data = open(path, "rb").read()
    off, = struct.unpack_from("<I", data, 10)
    w, h, _, bpp = struct.unpack_from("<iiHH", data, 18)
    top_down = h < 0
    h = abs(h)
    step = bpp // 8
    stride = (w * step + 3) & ~3
    rows = []
    for y in range(h):
        base = off + y * stride
        rows.append([(data[base + x * step + 2], data[base + x * step + 1], data[base + x * step]) for x in range(w)])
    return rows if top_down else rows[::-1]


def rgb565(r, g, b):
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)


def render_art(cover, size, tmpdir):
    w, h = size
    side = max(w, h)
    out = os.path.join(tmpdir, f"art-{side}.bmp")
    subprocess.run(["sips", "-s", "format", "bmp", "-z", str(side), str(side), cover, "--out", out], check=True, capture_output=True)
    rows = read_bmp(out)
    top, left = (side - h) // 2, (side - w) // 2
    rows = [row[left:left + w] for row in rows[top:top + h]]
    if (w, h) == (40, 30):
        rows = box_blur(box_blur(rows))
    return rows, b"".join(struct.pack("<H", rgb565(*p)) for row in rows for p in row)


def box_blur(rows):
    h, w = len(rows), len(rows[0])
    out = []
    for y in range(h):
        line = []
        for x in range(w):
            acc = [0, 0, 0]
            n = 0
            for yy in range(max(0, y - 1), min(h, y + 2)):
                for xx in range(max(0, x - 1), min(w, x + 2)):
                    for c in range(3):
                        acc[c] += rows[yy][xx][c]
                    n += 1
            line.append(tuple(v // n for v in acc))
        out.append(line)
    return out


def tint_from(rows):
    n = sum(len(r) for r in rows)
    r = sum(p[0] for row in rows for p in row) / n
    g = sum(p[1] for row in rows for p in row) / n
    b = sum(p[2] for row in rows for p in row) / n
    lum = (0.2126 * r + 0.7152 * g + 0.0722 * b) / 255
    scale = min(1.0, 0.36 / lum) if lum > 0 else 1.0
    return rgb565(int(r * scale), int(g * scale), int(b * scale))


def blank_art():
    return [b"\0\0" * w * h for w, h in ART_SIZES]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--server", required=True)
    ap.add_argument("--dest", required=True, help="root of the iPod disk or the simulator's simdisk")
    ap.add_argument("--env-stdin", action="store_true", help="read NAVIDROME_USER and NAVIDROME_PASSWORD from stdin")
    ap.add_argument("--album", action="append", default=[], help="album title to copy (repeatable)")
    ap.add_argument("--playlist", action="append", default=[], help="playlist name to copy with its songs (repeatable)")
    ap.add_argument("--all-playlists", action="store_true", help="copy every playlist on the server")
    args = ap.parse_args()

    env = {}
    if args.env_stdin:
        for line in sys.stdin:
            if "=" in line:
                k, v = line.rstrip("\n").split("=", 1)
                env[k.strip()] = v.strip().strip('"').strip("'")
    user = env.get("NAVIDROME_USER") or os.environ.get("NAVIDROME_USER")
    password = env.get("NAVIDROME_PASSWORD") or os.environ.get("NAVIDROME_PASSWORD")
    if not user or not password:
        sys.exit("need NAVIDROME_USER and NAVIDROME_PASSWORD")
    api = Subsonic(args.server, user, password)

    root = os.path.join(args.dest, "Sleeve")
    music = os.path.join(root, "Music")
    covers = os.path.join(root, ".covers")
    os.makedirs(music, exist_ok=True)
    os.makedirs(covers, exist_ok=True)
    send_favorites(api, os.path.join(root, "favorites.log"))
    starred = {s["id"] for s in api.call("getStarred2").get("starred2", {}).get("song", [])}
    manifest_path = os.path.join(root, "manifest.json")
    manifest = json.load(open(manifest_path)) if os.path.exists(manifest_path) else {"albums": {}}
    send_onthego(api, os.path.join(root, "onthego.txt"), manifest)

    for title in args.album:
        found = find_album(api, title)
        if not found:
            print(f"not on the server: {title}")
            continue
        album = api.call("getAlbum", id=found["id"])["album"]
        entry = album_entry(api, manifest, album["id"], covers, album)
        add_songs(api, entry, album.get("song", []), args.dest)
        print(f"copied {entry['artist']} — {entry['title']} ({len(entry['songs'])} songs)")

    playlists = manifest.setdefault("playlists", {})
    if args.playlist or args.all_playlists:
        wanted = {n.casefold() for n in args.playlist}
        on_server = api.call("getPlaylists").get("playlists", {}).get("playlist", [])
        for pl in on_server:
            if args.all_playlists or pl["name"].casefold() in wanted:
                playlists.setdefault(pl["id"], {"name": pl["name"], "songs": []})
                wanted.discard(pl["name"].casefold())
        for name in sorted(wanted):
            print(f"no playlist named {name}")
    for pl_id in list(playlists):
        try:
            pl = api.call("getPlaylist", id=pl_id)["playlist"]
        except RuntimeError:
            print(f"playlist gone from the server: {playlists.pop(pl_id)['name']}")
            continue
        entries = [s for s in pl.get("entry", []) if s.get("albumId")]
        for album_id in dict.fromkeys(s["albumId"] for s in entries):
            entry = album_entry(api, manifest, album_id, covers)
            add_songs(api, entry, [s for s in entries if s["albumId"] == album_id], args.dest)
        cover = None
        if pl.get("coverArt"):
            cover = os.path.join(covers, f"pl-{pl_id}.img")
            if playlists[pl_id].get("coverArt") != pl["coverArt"] or not os.path.exists(cover):
                api.fetch("getCoverArt", cover, id=pl["coverArt"], size=600)
        playlists[pl_id] = {"name": pl["name"], "songs": [s["id"] for s in entries],
                            "coverArt": pl.get("coverArt"), "cover": cover}
        print(f"playlist {pl['name']} ({len(entries)} songs)")

    for entry in manifest["albums"].values():
        for song in entry["songs"]:
            song["starred"] = song["id"] in starred
    json.dump(manifest, open(manifest_path, "w"), indent=1, ensure_ascii=False)
    write_packs(root, manifest)


def album_entry(api, manifest, album_id, covers, album=None):
    if album_id in manifest["albums"]:
        return manifest["albums"][album_id]
    album = album or api.call("getAlbum", id=album_id)["album"]
    entry = {"id": album["id"], "title": album["name"], "artist": album.get("artist", ""),
             "year": album.get("year", 0), "cover": None, "songs": []}
    if album.get("coverArt"):
        cover = os.path.join(covers, album["id"] + ".jpg")
        if not os.path.exists(cover):
            api.fetch("getCoverArt", cover, id=album["coverArt"], size=600)
        entry["cover"] = cover
    manifest["albums"][album_id] = entry
    return entry


def add_songs(api, entry, songs, dest):
    have = {s["id"] for s in entry["songs"]}
    for s in songs:
        if s["id"] in have:
            continue
        suffix = s.get("suffix", "mp3")
        rel = f"Sleeve/Music/{s['id'][:2]}/{s['id']}.{suffix}"
        path = os.path.join(dest, rel)
        if not os.path.exists(path):
            os.makedirs(os.path.dirname(path), exist_ok=True)
            api.fetch("download", path, id=s["id"])
        entry["songs"].append({"id": s["id"], "title": s.get("title", ""), "artist": s.get("artist", entry["artist"]),
                               "track": s.get("track", 0), "disc": s.get("discNumber", 1),
                               "duration": s.get("duration", 0), "path": "/" + rel})
        have.add(s["id"])
    entry["songs"].sort(key=lambda s: (s["disc"], s["track"]))


def send_favorites(api, log_path):
    if not os.path.exists(log_path):
        return
    final = {}
    for line in open(log_path, encoding="utf-8"):
        line = line.strip()
        if len(line) > 1 and line[0] in "+-":
            final[line[1:]] = line[0] == "+"
    for song_id, on in final.items():
        api.call("star" if on else "unstar", id=song_id)
    os.remove(log_path)
    if final:
        print(f"favorites: sent {len(final)} change(s) to the server")


def send_onthego(api, path, manifest, today=None):
    """Saves the iPod's On-The-Go list as a dated playlist on the server, which then syncs back like any other."""
    if not os.path.exists(path):
        return
    ids = [line.strip() for line in open(path, encoding="utf-8") if line.strip()]
    if ids:
        existing = {p["name"]: p["id"] for p in api.call("getPlaylists").get("playlists", {}).get("playlist", [])}
        base = f"On-The-Go {(today or datetime.date.today()).isoformat()}"
        name, n = base, 2
        while name in existing:
            name, n = f"{base} ({n})", n + 1
        created = api.call("createPlaylist", name=name, songId=ids[:100]).get("playlist")
        pl_id = created["id"] if created else {p["name"]: p["id"] for p in
                                                api.call("getPlaylists").get("playlists", {}).get("playlist", [])}[name]
        for i in range(100, len(ids), 100):
            api.call("updatePlaylist", playlistId=pl_id, songIdToAdd=ids[i:i + 100])
        manifest.setdefault("playlists", {})[pl_id] = {"name": name, "songs": ids}
        print(f"on-the-go: saved {len(ids)} song(s) as {name}")
    os.remove(path)


def write_packs(root, manifest):
    albums = sorted(manifest["albums"].values(), key=lambda a: (sort_key(a["artist"]), a["year"], sort_key(a["title"])))
    artists = sorted({a["artist"] for a in albums}, key=sort_key)
    strings = bytearray()
    interned = {}

    def s(text):
        if text not in interned:
            interned[text] = len(strings)
            strings.extend(text.encode("utf-8") + b"\0")
        return interned[text]

    album_recs, song_recs, songs_flat = [], [], []
    art = bytearray(ART_MAGIC + struct.pack("<II", VERSION, len(albums)))
    with tempfile.TemporaryDirectory() as tmp:
        for i, a in enumerate(albums):
            tint = 0x31A6
            parts = blank_art()
            if a["cover"] and os.path.exists(a["cover"]):
                parts = []
                for size in ART_SIZES:
                    rows, data = render_art(a["cover"], size, tmp)
                    parts.append(data)
                    if size == (32, 32):
                        tint = tint_from(rows)
            for p, (w, h) in zip(parts, ART_SIZES):
                if len(p) != w * h * 2:
                    raise RuntimeError(f"{a['title']}: {w}x{h} art came out {len(p) // 2} pixels")
                art.extend(p)
            album_recs.append(struct.pack("<IIHHIHHI", s(a["title"]), s(a["artist"]), a["year"] or 0, tint,
                                          len(songs_flat), len(a["songs"]), artists.index(a["artist"]), i))
            for song in a["songs"]:
                songs_flat.append(song)
                song_recs.append(struct.pack("<IIIHHBBH", s(song["title"]), s(song["artist"]), s(song["path"]), i,
                                             min(song["duration"], 65535), min(song["track"], 255), min(song["disc"], 255),
                                             1 if song.get("starred") else 0))

        flat_index = {song["id"]: i for i, song in enumerate(songs_flat)}
        playlist_recs, playlist_songs = [], []
        pl_art = bytearray(PL_ART_MAGIC + struct.pack("<II", 1, 0))
        n_pl_art = 0
        for pl in sorted(manifest.get("playlists", {}).values(), key=lambda p: sort_key(p["name"])):
            idx = [flat_index[i] for i in pl["songs"] if i in flat_index]
            art_index, tint = 0xFFFF, 0
            if pl.get("cover") and os.path.exists(pl["cover"]):
                for size in PL_ART_SIZES:
                    rows, data = render_art(pl["cover"], size, tmp)
                    if len(data) != size[0] * size[1] * 2:
                        raise RuntimeError(f"{pl['name']}: {size} art came out wrong")
                    pl_art.extend(data)
                    if size == (32, 32):
                        tint = tint_from(rows)
                art_index, n_pl_art = n_pl_art, n_pl_art + 1
            playlist_recs.append(struct.pack("<IIIHH", s(pl["name"]), len(playlist_songs), len(idx), art_index, tint))
            playlist_songs.extend(idx)
        struct.pack_into("<I", pl_art, 8, n_pl_art)

    album_order = sorted(range(len(albums)), key=lambda i: sort_key(albums[i]["title"]))
    song_order = sorted(range(len(songs_flat)), key=lambda i: sort_key(songs_flat[i]["title"]))
    artist_recs = [struct.pack("<I", s(name)) for name in artists]

    header_size = 32
    body = b"".join(album_recs) + b"".join(song_recs) + b"".join(artist_recs)
    body += struct.pack(f"<{len(album_order)}I", *album_order) + struct.pack(f"<{len(song_order)}I", *song_order)
    body += b"".join(playlist_recs) + struct.pack(f"<{len(playlist_songs)}I", *playlist_songs)
    strings_off = header_size + len(body)
    header = LIB_MAGIC + struct.pack("<IIIIIII", LIB_VERSION, len(albums), len(songs_flat), len(artists), strings_off, len(strings), len(playlist_recs))
    with open(os.path.join(root, "library.bin"), "wb") as f:
        f.write(header + body + bytes(strings))
    with open(os.path.join(root, "art.bin"), "wb") as f:
        f.write(art)
    with open(os.path.join(root, "plart.bin"), "wb") as f:
        f.write(pl_art)
    print(f"library: {len(albums)} albums, {len(songs_flat)} songs, {len(artists)} artists, {len(playlist_recs)} playlists")


if __name__ == "__main__":
    main()

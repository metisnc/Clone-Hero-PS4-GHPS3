#!/usr/bin/env python3
"""
===============================================================================
Clone Hero PS4 — Geomitron Bridge / Chorus Encore (enchor.us) Song Store Server
& Direct PS4 Song Downloader / SNG Unpacker (Build v1.26)
===============================================================================
Supports TWO modes:
  1. LAN Relay Daemon for the PS4's In-Game Bridge Store (default):
       ./bridge_ps4_server.py
     Listens on 0.0.0.0:8765 so your PS4 can search enchor.us and download
     .sng songs directly into /data/GH/<Artist - Song>/ from inside the game!

  2. Interactive Terminal / CLI Downloader & Automatic FTP Installer:
       ./bridge_ps4_server.py --search "Metallica" --out ~/music/GH
       ./bridge_ps4_server.py --search "DragonForce" --ps4-ip 192.168.1.XXX
     Queries api.enchor.us, downloads the official .sng package from
     files.enchor.us, unpacks the XOR-masked SNGPKG v1 archive into a clean
     Clone Hero song folder (notes.chart/mid, song.ini, song.opus, album.jpg),
     and optionally uploads straight to /data/GH/ on your PS4 via FTP (2121)!
===============================================================================
"""

import argparse
import ftplib
import http.server
import json
import os
import re
import socket
import struct
import sys
import urllib.parse
import urllib.request

ENCHOR_SEARCH_URL = "https://api.enchor.us/search"
ENCHOR_FILES_BASE = "https://files.enchor.us"


def sanitize_folder_name(name: str) -> str:
    cleaned = re.sub(r'[<>:"/\\|?*\x00-\x1f]', "_", name).strip(" .")
    return cleaned[:96] if cleaned else "Downloaded_Song"


def search_enchor(query: str, page: int = 1, limit: int = 20):
    payload = json.dumps({"search": query, "page": page}).encode("utf-8")
    req = urllib.request.Request(
        ENCHOR_SEARCH_URL,
        data=payload,
        headers={
            "Content-Type": "application/json",
            "User-Agent": "CloneHeroPS4-Bridge/1.26 (https://github.com/Geomitron/Bridge)",
        },
    )
    with urllib.request.urlopen(req, timeout=12) as resp:
        data = json.loads(resp.read().decode("utf-8"))
    results = []
    for item in data.get("data", [])[:limit]:
        md5 = item.get("md5") or item.get("chartHash") or ""
        if not md5:
            continue
        length_ms = item.get("song_length") or 210000
        results.append({
            "md5": md5,
            "name": (item.get("name") or "Unknown Song").replace("|", "/"),
            "artist": (item.get("artist") or "Unknown Artist").replace("|", "/"),
            "album": (item.get("album") or "Single").replace("|", "/"),
            "genre": (item.get("genre") or "Rock").replace("|", "/"),
            "year": str(item.get("year") or "2024").replace("|", "/"),
            "charter": (item.get("charter") or "Community").replace("|", "/"),
            "lengthSec": max(1, int(length_ms) // 1000),
            "diffGuitar": int(item.get("diff_guitar") if item.get("diff_guitar") is not None else 4),
        })
    return results


def unpack_sng_bytes_to_folder(sng_path: str, out_base_dir: str) -> str:
    """Unpacks a Clone Hero SNGPKG v1 (.sng) archive into out_base_dir/<Artist - Song>/."""
    with open(sng_path, "rb") as f:
        hdr = f.read(42)
        if len(hdr) < 42 or hdr[:6] != b"SNGPKG":
            raise ValueError(f"Invalid SNGPKG header in {sng_path}")
        xor_mask = hdr[10:26]
        meta_len, meta_count = struct.unpack_from("<QQ", hdr, 26)

        meta = {}
        for _ in range(meta_count):
            (klen,) = struct.unpack("<I", f.read(4))
            key = f.read(klen).decode("utf-8", "replace")
            (vlen,) = struct.unpack("<I", f.read(4))
            val = f.read(vlen).decode("utf-8", "replace")
            meta[key] = val

        f.seek(34 + meta_len)
        _file_meta_len, file_count = struct.unpack("<QQ", f.read(16))
        files = []
        for _ in range(file_count):
            (flen,) = struct.unpack("<B", f.read(1))
            fname = f.read(flen).decode("utf-8", "replace")
            fsize, foff = struct.unpack("<QQ", f.read(16))
            files.append((fname, fsize, foff))

        artist = meta.get("artist", "Custom Artist")
        title = meta.get("name", "Custom Song")
        folder_name = sanitize_folder_name(f"{artist} - {title}")
        song_dir = os.path.join(out_base_dir, folder_name)
        os.makedirs(song_dir, exist_ok=True)

        # Write song.ini
        ini_path = os.path.join(song_dir, "song.ini")
        with open(ini_path, "w", encoding="utf-8") as ini_f:
            ini_f.write("[song]\n")
            for k, v in meta.items():
                ini_f.write(f"{k} = {v}\n")

        # Extract & XOR-unmask all files
        for fname, fsize, foff in files:
            clean_name = os.path.basename(fname.replace("\\", "/"))
            if not clean_name or fsize == 0:
                continue
            f.seek(foff)
            dest_file = os.path.join(song_dir, clean_name)
            with open(dest_file, "wb") as out_f:
                rem = fsize
                pos = 0
                while rem > 0:
                    chunk = bytearray(f.read(min(65536, rem)))
                    if not chunk:
                        break
                    for i in range(len(chunk)):
                        p = pos + i
                        chunk[i] ^= xor_mask[p & 15] ^ (p & 0xFF)
                    out_f.write(chunk)
                    pos += len(chunk)
                    rem -= len(chunk)

    return song_dir


def upload_folder_to_ps4_ftp(local_song_dir: str, ps4_ip: str, ps4_port: int = 2121):
    folder_name = os.path.basename(local_song_dir.rstrip("/\\"))
    print(f"  -> Uploading '{folder_name}' to PS4 FTP ({ps4_ip}:{ps4_port}/data/GH/{folder_name})...")
    ftp = ftplib.FTP()
    ftp.connect(ps4_ip, ps4_port, timeout=15)
    ftp.login()
    for part in ["/data", "/data/GH", f"/data/GH/{folder_name}"]:
        try:
            ftp.mkd(part)
        except Exception:
            pass
    ftp.cwd(f"/data/GH/{folder_name}")
    for fname in os.listdir(local_song_dir):
        fpath = os.path.join(local_song_dir, fname)
        if os.path.isfile(fpath):
            with open(fpath, "rb") as fp:
                ftp.storbinary(f"STOR {fname}", fp)
            print(f"     Uploaded: {fname}")
    ftp.quit()
    print(f"  -> SUCCESS! Installed on PS4 at /data/GH/{folder_name}/")


class BridgeRelayHandler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)
        qs = urllib.parse.parse_qs(parsed.query)

        if parsed.path == "/search":
            query = qs.get("q", ["Metallica"])[0]
            print(f"[Bridge PS4 Relay] Searching enchor.us for: '{query}'")
            try:
                items = search_enchor(query, page=1, limit=18)
                lines = []
                for it in items:
                    lines.append(
                        f"{it['md5']}|{it['name']}|{it['artist']}|{it['album']}|"
                        f"{it['genre']}|{it['year']}|{it['charter']}|{it['lengthSec']}|{it['diffGuitar']}"
                    )
                body = "\n".join(lines).encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "text/plain; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
            except Exception as e:
                print(f"[Bridge PS4 Relay] Search error: {e}")
                self.send_response(500)
                self.end_headers()
            return

        if parsed.path == "/download":
            md5 = qs.get("md5", [""])[0].strip()
            if not re.match(r"^[a-fA-F0-9]{32}$", md5):
                self.send_response(400)
                self.end_headers()
                return
            sng_url = f"{ENCHOR_FILES_BASE}/{md5}.sng"
            print(f"[Bridge PS4 Relay] Streaming {sng_url} -> PS4 /data/GH/...")
            try:
                req = urllib.request.Request(sng_url, headers={"User-Agent": "CloneHeroPS4-Bridge/1.26"})
                with urllib.request.urlopen(req, timeout=30) as upstream:
                    self.send_response(200)
                    self.send_header("Content-Type", "application/octet-stream")
                    cl = upstream.headers.get("Content-Length")
                    if cl:
                        self.send_header("Content-Length", cl)
                    self.end_headers()
                    while True:
                        chunk = upstream.read(65536)
                        if not chunk:
                            break
                        self.wfile.write(chunk)
                print(f"[Bridge PS4 Relay] Finished streaming {md5}.sng to PS4!")
            except Exception as e:
                print(f"[Bridge PS4 Relay] Download error: {e}")
                self.send_response(502)
                self.end_headers()
            return

        self.send_response(200)
        self.end_headers()
        self.wfile.write(b"Clone Hero PS4 Bridge Song Store Relay Active\n")


def get_lan_ip():
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("8.8.8.8", 80))
        ip = s.getsockname()[0]
        s.close()
        return ip
    except Exception:
        return "127.0.0.1"


def main():
    parser = argparse.ArgumentParser(description="Clone Hero PS4 — Bridge (enchor.us) Song Store Server & Downloader")
    parser.add_argument("--search", "-s", help="Search enchor.us and download songs directly from terminal")
    parser.add_argument("--out", "-o", default="./songs", help="Local output directory for downloaded songs (default: ./songs)")
    parser.add_argument("--ps4-ip", help="Optional PS4 IP address to automatically upload downloaded songs via FTP (port 2121)")
    parser.add_argument("--port", "-p", type=int, default=8765, help="Port for PS4 Bridge Relay Server (default: 8765)")
    args = parser.parse_args()

    if args.search:
        print(f"=== Searching Chorus Encore (enchor.us) for: '{args.search}' ===")
        results = search_enchor(args.search, page=1, limit=15)
        if not results:
            print("No matching charts found.")
            return
        for idx, it in enumerate(results, 1):
            mm, ss = divmod(it["lengthSec"], 60)
            print(f"  [{idx:2d}] {it['artist']} - {it['name']} ({it['album']}, {it['year']}) | Charter: {it['charter']} | {mm:02d}:{ss:02d}")
        print("\nEnter song number(s) to download (e.g. 1 or 1,3,5 or 'all', or 'q' to quit): ", end="", flush=True)
        choice = sys.stdin.readline().strip()
        if not choice or choice.lower() == "q":
            return
        if choice.lower() == "all":
            picks = list(range(len(results)))
        else:
            picks = [int(x.strip()) - 1 for x in choice.split(",") if x.strip().isdigit() and 1 <= int(x.strip()) <= len(results)]

        os.makedirs(args.out, exist_ok=True)
        for p in picks:
            song = results[p]
            md5 = song["md5"]
            sng_url = f"{ENCHOR_FILES_BASE}/{md5}.sng"
            tmp_sng = os.path.join(args.out, f".tmp_{md5}.sng")
            print(f"\nDownloading: {song['artist']} - {song['name']} ({sng_url})...")
            req = urllib.request.Request(sng_url, headers={"User-Agent": "CloneHeroPS4-Bridge/1.26"})
            with urllib.request.urlopen(req, timeout=60) as r, open(tmp_sng, "wb") as out_f:
                while True:
                    buf = r.read(65536)
                    if not buf:
                        break
                    out_f.write(buf)
            song_dir = unpack_sng_bytes_to_folder(tmp_sng, args.out)
            os.remove(tmp_sng)
            print(f"  -> Extracted to: {song_dir}")
            if args.ps4_ip:
                upload_folder_to_ps4_ftp(song_dir, args.ps4_ip)
        return

    lan_ip = get_lan_ip()
    print("======================================================================")
    print(" Clone Hero PS4 — Bridge / Enchor.us In-Game Song Store Relay Server ")
    print("======================================================================")
    print(f" Listening on : {lan_ip}:{args.port}")
    print(" In-Game Setup: Open 'BRIDGE SONG STORE' on PS4, set Relay IP to")
    print(f"                {lan_ip}, and press [X] on any song to download")
    print("                straight into /data/GH/!")
    print("======================================================================")
    server = http.server.HTTPServer(("0.0.0.0", args.port), BridgeRelayHandler)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nShutting down Bridge Relay Server.")


if __name__ == "__main__":
    main()

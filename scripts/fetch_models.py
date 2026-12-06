#!/usr/bin/env python3
"""Download CC0 3D models from Poly Haven (https://polyhaven.com, licence CC0 1.0) into assets/models/<id>/.

Each model becomes <id>.gltf + <id>.bin + textures/ (1k JPEG PBR maps: colour, GL normal, packed AO/roughness/metal).
Run it again to refresh or add models; files that already match their checksum are skipped.

    python3 scripts/fetch_models.py             # every model in MODELS below
    python3 scripts/fetch_models.py barrel_01   # just one

Needs only the Python standard library and network access to api.polyhaven.com and dl.polyhaven.org.
Writes assets/models/CREDITS.txt (author and source of every model).
"""
import hashlib
import json
import os
import sys
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "assets", "models")
API = "https://api.polyhaven.com"
RES = "1k"

# Poly Haven asset id -> the name the game uses (lower-case, [a-z0-9_]).
MODELS = {
    "Barrel_01": "barrel_a",
    "Barrel_02": "barrel_b",
    "barrel_03": "barrel_c",
    "metal_jerrycan": "jerrycan",
    "metal_jerrycan_green": "jerrycan_green",
    "ammo_box": "ammo_box",
    "old_military_crate": "military_crate_old",
    "wooden_military_crate": "military_crate",
    "concrete_road_barrier": "road_barrier",
    "concrete_road_barrier_02": "road_barrier_b",
    "portable_generator": "generator",
    "propane_tank": "propane_tank",
    "flood_lights": "flood_lights",
    "old_tyre": "tyre",
    "vintage_radio_transceiver": "radio",
    "metal_trash_can": "trash_can",
    "plastic_crate_01": "crate_plastic",
    "wooden_crate_01": "crate_wood",
    "fire_hydrant": "hydrant",
    "old_military_compressor": "compressor",
    "tool_cart": "tool_cart",
    "medical_box": "medical_box",
    "security_camera_01": "security_camera",
    "caged_hanging_light": "caged_light",
}


def get(url, binary=False):
    req = urllib.request.Request(url, headers={"User-Agent": "carnage-asset-fetch/1.0"})
    with urllib.request.urlopen(req, timeout=60) as r:
        data = r.read()
    return data if binary else json.loads(data)


def md5(path):
    h = hashlib.md5()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def fetch(ph_id, name):
    info = get(f"{API}/info/{ph_id}")
    if info.get("license", "CC0") not in ("CC0", "CC0 1.0"):
        sys.exit(f"{ph_id}: unexpected licence {info.get('license')!r}")
    files = get(f"{API}/files/{ph_id}")["gltf"][RES]["gltf"]
    dest = os.path.join(OUT, name)
    os.makedirs(os.path.join(dest, "textures"), exist_ok=True)

    # The .gltf itself is renamed to <name>.gltf; everything it includes keeps its path.
    manifest = [(files["url"], f"{name}.gltf", files.get("md5"))]
    for rel, f in files["include"].items():
        manifest.append((f["url"], rel, f.get("md5")))
    total = 0
    for url, rel, want in manifest:
        path = os.path.join(dest, rel)
        if want and os.path.exists(path) and md5(path) == want:
            total += os.path.getsize(path)
            continue
        data = get(url, binary=True)
        with open(path, "wb") as fh:
            fh.write(data)
        total += len(data)
    # Rename references: the .gltf points at "<ph_id>.bin" and textures/<...>; keep them, only the file name differs.
    authors = ", ".join(info.get("authors", {}).keys()) or "unknown"
    print(f"{name:20s} {ph_id:28s} {total / 1024:7.0f} KiB  by {authors}")
    return name, ph_id, authors


def main():
    only = set(sys.argv[1:])
    os.makedirs(OUT, exist_ok=True)
    credits = []
    for ph_id, name in MODELS.items():
        if only and name not in only and ph_id not in only:
            continue
        credits.append(fetch(ph_id, name))
    if not only:
        with open(os.path.join(OUT, "CREDITS.txt"), "w", encoding="utf-8") as f:
            f.write("3D models in this folder are CC0 1.0 (public domain) from Poly Haven, https://polyhaven.com.\n"
                    "Attribution is not required; it is given here anyway.\n\n")
            for name, ph_id, authors in credits:
                f.write(f"{name:20s} https://polyhaven.com/a/{ph_id}   {authors}\n")


if __name__ == "__main__":
    main()

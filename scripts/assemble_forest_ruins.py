"""Lay out the editable Light and Dark forest ruins in a schema-v2 level."""

import argparse
import json
from pathlib import Path
from random import Random


ROOT = Path(__file__).resolve().parents[1]
CELL, COLUMNS, ROWS = 64, 8, 4
ORIGIN_X = -256
WIDTH, HEIGHT = 20, 10
LABELS = (
    "Paving Island", "North End", "East End", "North-East Path", "South End",
    "North-South Path", "South-East Path", "East Junction", "West End",
    "North-West Path", "East-West Path", "North Junction", "South-West Path",
    "West Junction", "South Junction", "Crossroads",
    "Forest Floor", "Grass Tufts", "Wildflower Floor", "Mossy Floor",
    "Spire Tree", "Canopy Tree", "Boulders", "Bloom Cluster", "Ruined Pillar", "Broken Wall",
    "Portal Arch", "Spring Pool", "Wayside Shrine", "Trail Lantern", "Portal Seal", "Ferns",
)

# Trails share their ground plan so the player arrives at a recognizable place after swapping worlds.
TRAILS = (
    ((4, 0), (4, 6), (8, 6), (8, 4), (12, 4), (12, 2), (17, 2)),
    ((4, 2), (8, 2), (8, 4)),
    ((8, 6), (8, 7), (15, 7), (15, 4), (12, 4)),
    ((15, 4), (17, 4), (17, 2)),
)

# Landmark center, atlas index and world size.
LANDMARKS = (
    (160, 240, 27, 128), (256, 96, 27, 96), (496, 576, 28, 96),
    (416, 528, 24, 64), (576, 528, 24, 64), (540, 608, 25, 96),
    (208, 576, 25, 96), (720, 608, 24, 64), (724, 224, 27, 64),
    (816, 336, 25, 80), (592, 96, 24, 64), (432, 144, 25, 80),
    (102, 96, 29, 48), (108, 116, 23, 40), (-44, 192, 29, 48),
    (244, 360, 29, 48), (404, 288, 29, 48), (556, 220, 29, 48),
    (816, 192, 29, 48), (924, 208, 29, 48), (96, 428, 29, 48),
    (368, 512, 29, 48), (756, 472, 29, 48),
)


def trail_cells():
    cells = set()
    for trail in TRAILS:
        for (x1, y1), (x2, y2) in zip(trail, trail[1:]):
            assert x1 == x2 or y1 == y2
            cells.update((x, y) for y in range(min(y1, y2), max(y1, y2) + 1)
                         for x in range(min(x1, x2), max(x1, x2) + 1))
    return cells


def sprite(theme, tile):
    col, row = tile % COLUMNS, tile // COLUMNS
    left, right = col / COLUMNS, (col + 1) / COLUMNS
    top, bottom = 1 - row / ROWS, 1 - (row + 1) / ROWS
    asset = f"forest_ruins_{theme}"
    return {
        "width": CELL, "height": CELL,
        "texture": {"assetId": asset, "filepath": f"assets/sprites/{asset}.png",
                    "width": CELL * COLUMNS, "height": CELL * ROWS},
        "textureCoords": [{"x": x, "y": y} for x, y in ((right, top), (right, bottom), (left, bottom), (left, top))],
    }


def xyz(x, y, z):
    return {"x": x, "y": y, "z": z}


def assemble(scene, theme, paths, portal_sites):
    rng = Random(1977)
    objects = scene["objects"]
    next_id = 1 + max(uid for obj in objects for uid in
                      (obj["UniqueId"], *(component["properties"]["UniqueId"] for component in obj["components"])))

    def place(tile, x, y, size=CELL, layer=0, label=None):
        nonlocal next_id
        objects.append({
            "UniqueId": next_id, "name": label or LABELS[tile], "zIndex": layer,
            "transform": {"position": xyz(x, y, 0), "rotation": xyz(0, 0, 0), "scale": xyz(size, size, size)},
            "components": [{
                "type": "gamesync.components.SpriteRenderer",
                "properties": {"UniqueId": next_id + 1, "color": {**xyz(1, 1, 1), "w": 1},
                               "sprite": sprite(theme, tile)},
            }],
        })
        next_id += 2

    own_portal = portal_sites[scene["id"]]
    for portal, x, y in portal_sites.values():
        place(26, x-48, y-32, 128, -1, "Gate of Leaves" if x < 400 else "Gate of Echoes")
        if portal is own_portal[0]:
            renderer = next(c for c in portal["components"] if c["type"] == "gamesync.components.SpriteRenderer")
            renderer["properties"]["sprite"] = sprite(theme, 30)
        else:
            place(28, x-8, y-8, 48, 0, "Dormant Gate")

    for y in range(HEIGHT):
        for x in range(WIDTH):
            tile = rng.choices((16, 17, 18, 19), (5, 6, 2, 4))[0]
            if (x, y) in paths:
                tile = sum(bit for dx, dy, bit in ((0, 1, 1), (1, 0, 2), (0, -1, 4), (-1, 0, 8))
                           if (x + dx, y + dy) in paths or (x + dx, y + dy) == (4, -1))
            place(tile, ORIGIN_X + x * CELL, y * CELL, layer=-10)

    for x, y, tile, size in LANDMARKS:
        place(tile, x-size//2, y-size//2, size)

    for y in range(HEIGHT):
        for x in range(WIDTH):
            if (x, y) in paths:
                continue
            px = ORIGIN_X + x * CELL + 32 + rng.randint(-10, 10)
            py = y * CELL + 32 + rng.randint(-10, 10)
            if any(abs(px - lx) < size/2 + 25 and abs(py - ly) < size/2 + 25 for lx, ly, _, size in LANDMARKS):
                continue
            if any(abs(px - lx - 16) < 85 and abs(py - ly - 16) < 80 for _, lx, ly in portal_sites.values()):
                continue
            adjacent = any((x+dx, y+dy) in paths for dx in (-1, 0, 1) for dy in (-1, 0, 1))
            if x in (0, WIDTH-1) or y in (0, HEIGHT-1) or not adjacent and rng.random() < 0.62:
                tile = rng.choices((20, 21, 22), (6, 6, 2 if theme == "light" else 7))[0]
                size = rng.choice((64, 80, 96))
            elif rng.random() < 0.44:
                tile = rng.choice((22, 23, 31))
                size = rng.choice((32, 40, 48))
            else:
                continue
            place(tile, px-size//2, py-size//2, size)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    level = json.loads(args.source.read_text(encoding="utf-8"))
    worlds = {scene["name"]: scene for scene in level["scenes"]}
    themes = {"Light World": "light", "Dark World": "dark"}
    assert level["schemaVersion"] == 2 and all(worlds[name]["kind"] == "2d" for name in themes)
    portals = {}
    for name in themes:
        scene = worlds[name]
        for obj in scene["objects"]:
            for component in obj["components"]:
                if component["properties"].get("sprite", {}).get("texture", {}).get("assetId", "").startswith("forest_ruins_"):
                    raise ValueError(f"{name} already contains forest sprites; use the pre-assembly level as input")
                if component["type"] == "mario.components.ScenePortal":
                    if scene["id"] in portals:
                        raise ValueError(f"Expected one portal in {name}")
                    pos = obj["transform"]["position"]
                    portals[scene["id"]] = (obj, pos["x"], pos["y"])
        if scene["id"] not in portals:
            raise ValueError(f"Missing portal in {name}")

    paths = trail_cells()
    for name, theme in themes.items():
        if not (ROOT / "assets" / "sprites" / f"forest_ruins_{theme}.png").is_file():
            raise FileNotFoundError(f"Export the {theme} forest atlas in Blender first")
        assemble(worlds[name], theme, paths, portals)
    args.output.write_text(json.dumps(level, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    print(", ".join(f"{name}: {len(worlds[name]['objects'])} objects" for name in themes))


if __name__ == "__main__":
    main()

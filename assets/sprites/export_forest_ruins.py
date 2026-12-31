"""Build the editable atlas scenes and export PNGs with Blender 5.

Run: blender --background --python-exit-code 1 --python export_forest_ruins.py
"""

from math import cos, pi, sin
from pathlib import Path
from random import Random

import bpy


CELL, COLS, ROWS = 64, 8, 4
NAMES = (
    "Paving island", "North end", "East end", "North-east", "South end",
    "North-south", "South-east", "East junction", "West end", "North-west",
    "East-west", "North junction", "South-west", "West junction", "South junction",
    "Crossroads", "Forest floor", "Grass tufts", "Wildflower floor", "Mossy floor",
    "Spire tree", "Canopy tree", "Boulders", "Bloom cluster", "Ruined pillar",
    "Broken wall", "Portal arch", "Spring pool", "Wayside shrine", "Trail lantern",
    "Portal seal", "Ferns",
)
PALETTES = {
    "light": "29483a 355b43 47734b 679053 9db368 223b34 313d35 667064 "
             "8c9475 ada887 b6a478 d5be8d f3dca2 664436 7d8450 ffd571 fff4c4 407f79 78c2aa",
    "dark": "211e39 322645 473355 645078 956f9e 171528 211b33 4c3e62 "
            "74648c a38bb3 625773 817191 b39fc8 463044 634b79 63ddc3 d3fff0 284968 65acba",
}
KEYS = ("earth grass blade leaf tips shadow ink stone rim light sand road chips wood "
        "moss glow spark water ripple").split()


def linear(channel):
    value = int(channel, 16) / 255
    return value / 12.92 if value <= 0.04045 else ((value + 0.055) / 1.055) ** 2.4


def materials(theme):
    result = {}
    for key, rgb in zip(KEYS, PALETTES[theme].split(), strict=True):
        mat = bpy.data.materials.new(f"{theme.title()} / {key}")
        color = (*(linear(rgb[i:i + 2]) for i in (0, 2, 4)), 1.0)
        mat.diffuse_color = color
        mat.use_nodes = True
        nodes = mat.node_tree.nodes
        nodes.clear()
        emission = nodes.new("ShaderNodeEmission")
        emission.inputs["Color"].default_value = color
        mat.node_tree.links.new(emission.outputs[0], nodes.new("ShaderNodeOutputMaterial").inputs["Surface"])
        result[key] = mat
    return result


class Tile:
    def __init__(self, index):
        self.index = index
        self.layers = []
        self.rng = Random(2137 + index)

    def poly(self, color, *points):
        self.layers.append((color, points))

    def rect(self, color, x, y, w, h):
        self.poly(color, (x, y), (x + w, y), (x + w, y + h), (x, y + h))

    def oval(self, color, x, y, rx, ry, sides=12):
        self.poly(color, *((x + rx * cos(i * 2 * pi / sides), y + ry * sin(i * 2 * pi / sides))
                           for i in range(sides)))

    def diamond(self, color, x, y, w, h):
        self.poly(color, (x - w, y), (x, y - h), (x + w, y), (x, y + h))

    def add_mesh(self, scene, colors):
        x = self.index % COLS * CELL
        y = (ROWS - 1 - self.index // COLS) * CELL
        vertices, faces = [], []
        for layer, (_, points) in enumerate(self.layers):
            faces.append(tuple(range(len(vertices), len(vertices) + len(points))))
            vertices.extend((px, py, layer * 0.05) for px, py in points)
        name = f"{self.index:02} {NAMES[self.index]}"
        mesh = bpy.data.meshes.new(f"{scene.name} / {name}")
        mesh.from_pydata(vertices, [], faces)
        for color in colors.values():
            mesh.materials.append(color)
        for polygon, (key, _) in zip(mesh.polygons, self.layers, strict=True):
            polygon.material_index = mesh.materials.find(colors[key].name)
        obj = bpy.data.objects.new(name, mesh)
        obj.location = (x, y, 0)
        scene.collection.objects.link(obj)


def tuft(t, x, y, color="blade"):
    t.poly(color, (x-4, y+1), (x+1, y+3), (x+2, y+7), (x+4, y+4), (x+7, y+5), (x+4, y))


def flower(t, x, y, radius=2):
    t.rect("leaf", x, y-4, 1, 5)
    t.diamond("glow", x, y, radius + 1, radius)
    t.rect("spark", x, y, 1, 1)


def floor(t, variant):
    t.rect("earth", 0, 0, 64, 64)
    for _ in range(3 if variant == 3 else 6):
        x, y = t.rng.randrange(12, 52), t.rng.randrange(8, 56)
        t.oval("grass", x, y, t.rng.randrange(4, 12), t.rng.randrange(3, 8), 7)
    for _ in range(32):
        x, y = t.rng.randrange(3, 60), t.rng.randrange(3, 60)
        t.rect(t.rng.choice(("earth", "grass", "blade")), x, y, t.rng.randrange(1, 4), 1)
    if variant:
        for x, y in ((11, 12), (47, 21), (20, 45), (46, 50), (31, 31)):
            tuft(t, x, y)
            if variant == 2:
                flower(t, x+3, y+5)


def path(t, mask):
    floor(t, 0)
    for radius, color in ((25, "shadow"), (23, "sand"), (20, "road")):
        if mask & 1:
            t.rect(color, 32-radius, 32, 2*radius, 32)
        if mask & 2:
            t.rect(color, 32, 32-radius, 32, 2*radius)
        if mask & 4:
            t.rect(color, 32-radius, 0, 2*radius, 32)
        if mask & 8:
            t.rect(color, 0, 32-radius, 32, 2*radius)
        t.oval(color, 32, 32, radius, radius, 16)
    for _ in range(21):
        x, y = t.rng.randrange(3, 59), t.rng.randrange(3, 59)
        dx, dy = x-32, y-32
        if (dx*dx + dy*dy < 17*17 or abs(dx) < 16 and mask & (1 if dy > 0 else 4)
                or abs(dy) < 16 and mask & (2 if dx > 0 else 8)):
            t.rect(t.rng.choice(("chips", "sand")), x, y, t.rng.randrange(1, 5), 1)
    if mask == 0 or mask == 15:
        t.diamond("sand", 32, 32, 14, 14)
        t.diamond("chips", 32, 32, 10, 10)
        t.diamond("rim", 32, 32, 5, 5)


def tree(t, spire, dark):
    t.oval("shadow", 34, 9, 27, 8)
    t.poly("wood", (25, 7), (28, 26), (35, 29), (37, 10), (41, 5), (31, 7), (20, 4))
    t.poly("sand", (28, 9), (30, 26), (33, 25), (31, 10))
    if spire:
        for x, y, width, height in ((30, 19, 26, 27), (32, 29, 21, 25), (33, 39, 15, 23)):
            t.poly("shadow", (x-width, y), (x-7, y+height*0.6), (x, y+height),
                   (x+10, y+height*0.45), (x+width, y-2), (x+3, y-5))
            t.poly("blade", (x-width+4, y+2), (x, y+height-2), (x+width-4, y), (x, y-2))
            t.poly("leaf", (x-width+5, y+4), (x, y+height-2), (x-4, y+5))
            t.poly("tips", (x-width+7, y+5), (x-3, y+height-7), (x-9, y+7))
    else:
        t.oval("shadow", 31, 34, 28, 25, 10)
        for x, y, rx, ry in ((19, 35, 14, 13), (45, 37, 13, 16), (32, 48, 17, 14), (31, 29, 16, 11)):
            t.oval("blade", x, y-1, rx, ry, 8)
            t.oval("leaf", x-3, y+2, rx-4, ry-3, 8)
            t.oval("tips", x-5, y+5, rx/3, ry/3, 7)
    for x, y in ((18, 30), (29, 42), (41, 26), (34, 52), (13, 23), (46, 35)):
        if dark or x % 2:
            t.diamond("glow" if dark else "tips", x, y, 2, 1.5)


def stone(t, x, y, w, h, rune=False):
    t.poly("ink", (x, y+2), (x+3, y+h-4), (x+w-5, y+h), (x+w, y+h-5), (x+w-1, y), (x+4, y-2))
    t.poly("stone", (x+3, y+4), (x+5, y+h-3), (x+w-5, y+h-2), (x+w-3, y+5))
    t.poly("rim", (x+4, y+h-6), (x+5, y+h-3), (x+w-5, y+h-2), (x+w-7, y+h-6))
    t.poly("light", (x+4, y+5), (x+5, y+h-5), (x+7, y+h-6), (x+7, y+5))
    t.poly("moss", (x+5, y+h-3), (x+w*0.65, y+h-3), (x+w*0.47, y+h-7), (x+6, y+h-7))
    if rune:
        t.diamond("rim", x+w/2, y+h/2, w/5, h/6)
        t.diamond("glow", x+w/2, y+h/2, w/9, h/10)


def prop(t, index, dark):
    if index in (20, 21):
        tree(t, index == 20, dark)
    elif index == 22:
        t.oval("shadow", 32, 15, 29, 10)
        for x, y, w, h in ((23, 24, 26, 27), (5, 12, 25, 23), (36, 10, 23, 18)):
            if dark:
                t.poly("water", (x, y), (x+w*.15, y+h*.72), (x+w*.53, y+h+4),
                       (x+w*.84, y+h*.65), (x+w, y+3))
                t.poly("ripple", (x+w*.18, y+3), (x+w*.53, y+h+4), (x+w*.59, y+2))
                t.poly("glow", (x+w*.35, y+h*.7), (x+w*.53, y+h+4), (x+w*.73, y+h*.71), (x+w*.52, y+h*.66))
            else:
                stone(t, x, y, w, h)
    elif index in (23, 31):
        t.oval("shadow", 32, 17, 25, 10)
        for x, y in ((12, 20), (26, 17), (41, 19), (50, 25), (29, 31), (20, 29), (37, 40)):
            tuft(t, x, y-4, "leaf")
            if index == 23:
                flower(t, x+2, y+1, 4)
                t.diamond("tips", x-3, y+2, 2, 1)
            else:
                for step in (0, 3, 6):
                    t.diamond("tips", x-step/2, y+step, 4-step/3, 1.5)
    elif index in (24, 25, 28):
        t.oval("shadow", 32, 12, 28, 9)
        if index == 24:
            stone(t, 11, 10, 42, 13)
            stone(t, 20, 19, 24, 33, True)
            stone(t, 16, 49, 33, 10)
        elif index == 25:
            for x, y, w, h in ((10, 28, 22, 14), (33, 27, 17, 18), (5, 15, 23, 16),
                               (28, 13, 25, 17), (49, 11, 11, 10)):
                stone(t, x, y, w, h)
        else:
            stone(t, 6, 13, 52, 13)
            stone(t, 13, 21, 38, 13)
            stone(t, 21, 31, 22, 23, True)
            t.diamond("glow", 32, 55, 9, 5)
            t.diamond("spark", 32, 56, 4, 3)
    elif index == 26:
        t.oval("shadow", 32, 10, 30, 8)
        for x in (4, 47):
            stone(t, x-1, 8, 15, 11)
            stone(t, x, 18, 13, 16)
            stone(t, x+1, 33, 12, 13)
        for x, y, w, h in ((7, 42, 15, 12), (17, 48, 15, 10), (31, 48, 15, 10), (44, 42, 13, 12)):
            stone(t, x, y, w, h)
        t.diamond("glow", 32, 53, 6, 5)
        t.diamond("spark", 32, 53, 2, 3)
    elif index == 27:
        t.oval("shadow", 32, 29, 30, 22)
        t.oval("stone", 32, 31, 29, 21)
        t.oval("rim", 32, 33, 26, 18)
        t.oval("water", 32, 32, 23, 15)
        for x, y, w in ((14, 30, 7), (24, 40, 12), (39, 26, 9), (36, 36, 13), (22, 23, 10), (29, 33, 5)):
            t.rect("ripple", x, y, w, 1)
            t.rect("light", x+2, y-1, 3, 1)
        for x, y in ((8, 27), (19, 13), (48, 16), (52, 38)):
            tuft(t, x, y)
    elif index == 29:
        t.oval("shadow", 32, 13, 15, 7)
        stone(t, 19, 12, 26, 11)
        t.rect("wood", 28, 21, 8, 22)
        t.oval("sand", 32, 42, 15, 15)
        t.oval("glow", 32, 42, 10, 11, 8)
        t.diamond("spark", 32, 43, 5, 8)
        t.poly("stone", (19, 49), (32, 58), (45, 49))
        t.rect("ink", 19, 34, 26, 3)
    elif index == 30:
        t.oval("shadow", 32, 30, 30, 26, 8)
        t.oval("rim", 32, 32, 28, 25, 8)
        t.oval("glow", 32, 32, 24, 22, 8)
        t.oval("water", 32, 32, 21, 19, 8)
        t.diamond("ripple", 32, 32, 15, 16)
        t.diamond("spark", 32, 32, 7, 11)
        for x, y in ((14, 32), (50, 32), (32, 15), (32, 49)):
            t.diamond("spark", x, y, 2, 2)


def build_scene(theme):
    scene = bpy.data.scenes.new(f"{theme.title()} World - Forest Ruins Atlas")
    colors = materials(theme)
    for index in range(len(NAMES)):
        tile = Tile(index)
        if index < 16:
            path(tile, index)
        elif index < 20:
            floor(tile, index - 16)
        else:
            prop(tile, index, theme == "dark")
        tile.add_mesh(scene, colors)

    camera = bpy.data.cameras.new(f"{theme.title()} Atlas Camera")
    camera.type = "ORTHO"
    camera.ortho_scale = COLS * CELL
    camera.clip_end = 200
    scene.camera = bpy.data.objects.new(camera.name, camera)
    scene.camera.location = (COLS * CELL / 2, ROWS * CELL / 2, 100)
    scene.collection.objects.link(scene.camera)

    scene.render.engine = "BLENDER_EEVEE"
    scene.eevee.taa_render_samples = 16
    scene.view_settings.view_transform = "Standard"
    scene.render.resolution_x = COLS * CELL
    scene.render.resolution_y = ROWS * CELL
    scene.render.resolution_percentage = 100
    scene.render.film_transparent = True
    scene.render.image_settings.file_format = "PNG"
    scene.render.image_settings.color_mode = "RGBA"
    scene.render.filepath = f"//forest_ruins_{theme}.png"
    return scene


def main():
    output = Path(__file__).resolve().parent
    bpy.ops.wm.read_factory_settings(use_empty=True)
    default_scene = bpy.context.scene
    scenes = [build_scene(theme) for theme in PALETTES]
    bpy.context.window.scene = scenes[0]
    bpy.data.scenes.remove(default_scene)
    for screen in bpy.data.screens:
        for area in screen.areas:
            if area.type == "VIEW_3D":
                area.spaces.active.region_3d.view_perspective = "CAMERA"
                area.spaces.active.shading.color_type = "MATERIAL"
    bpy.context.preferences.filepaths.save_version = 0
    bpy.ops.wm.save_as_mainfile(filepath=str(output / "forest_ruins.blend"))
    for scene in scenes:
        bpy.ops.render.render(write_still=True, scene=scene.name)


if __name__ == "__main__":
    main()

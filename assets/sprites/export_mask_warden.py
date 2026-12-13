"""Render the Mask Warden's four-direction player sprite sheets in Blender."""

import array
import math
import os
import tempfile

import bpy
from mathutils import Vector


if not bpy.data.filepath or bpy.path.basename(bpy.data.filepath) != "mask_warden.blend":
    raise RuntimeError("Open mask_warden.blend before running this export script")

scene = bpy.data.scenes["MaskWarden"]
rig = bpy.data.objects["MaskWarden_Rig"]
camera = scene.camera
if camera is None:
    raise RuntimeError("MaskWarden scene has no camera")

size = 128
frame_count = 18
directions = {
    "down": (0.0, -1.0, 0.0),
    "up": (0.0, 1.0, 0.0),
    "right": (-1.0, 0.0, 0.0),
    "left": (1.0, 0.0, 0.0),
}
actions = {name.lower(): bpy.data.actions[name] for name in ("Idle", "Move")}
output_dir = os.path.join(os.path.dirname(os.path.dirname(bpy.data.filepath)), "sprites")

original_action = rig.animation_data.action
original_frame = scene.frame_current
original_camera_matrix = camera.matrix_world.copy()
original_camera_type = camera.data.type
original_ortho_scale = camera.data.ortho_scale
original_resolution = (scene.render.resolution_x, scene.render.resolution_y, scene.render.resolution_percentage)
original_render_path = scene.render.filepath
original_format = scene.render.image_settings.file_format
original_color_mode = scene.render.image_settings.color_mode
original_transparency = scene.render.film_transparent
sheet = None

try:
    bounds = []
    for action in actions.values():
        rig.animation_data.action = action
        for index in range(frame_count):
            scene.frame_set(1 + index * 90 // frame_count)
            depsgraph = bpy.context.evaluated_depsgraph_get()
            for obj in scene.objects:
                if obj.type == "MESH" and not obj.hide_render:
                    evaluated = obj.evaluated_get(depsgraph)
                    bounds.extend(evaluated.matrix_world @ Vector(corner) for corner in evaluated.bound_box)
    if not bounds:
        raise RuntimeError("No visible character meshes found")
    min_z = min(point.z for point in bounds)
    max_z = max(point.z for point in bounds)
    radius = max(math.hypot(point.x, point.y) for point in bounds)
    center = Vector((0.0, 0.0, (min_z + max_z) * 0.5))
    camera.data.type = "ORTHO"
    camera.data.ortho_scale = max(max_z - min_z, radius * 2.0) * 1.15
    scene.render.resolution_x = size
    scene.render.resolution_y = size
    scene.render.resolution_percentage = 100
    scene.render.image_settings.file_format = "PNG"
    scene.render.image_settings.color_mode = "RGBA"
    scene.render.film_transparent = True

    with tempfile.TemporaryDirectory(prefix="mask-warden-") as directory:
        for direction, offset in directions.items():
            camera.location = center + Vector(offset) * 10.0
            camera.rotation_euler = (center - camera.location).to_track_quat("-Z", "Y").to_euler()
            for name, action in actions.items():
                rig.animation_data.action = action
                pixels = array.array("f", [0.0]) * (size * frame_count * size * 4)
                for index in range(frame_count):
                    scene.frame_set(1 + index * 90 // frame_count)
                    scene.render.filepath = os.path.join(directory, "frame.png")
                    bpy.ops.render.render(write_still=True, scene=scene.name)
                    image = bpy.data.images.load(scene.render.filepath, check_existing=False)
                    try:
                        if tuple(image.size) != (size, size):
                            raise RuntimeError("Unexpected rendered frame size")
                        frame_pixels = array.array("f", [0.0]) * (size * size * 4)
                        image.pixels.foreach_get(frame_pixels)
                        for row in range(size):
                            source = row * size * 4
                            destination = (row * size * frame_count + index * size) * 4
                            pixels[destination : destination + size * 4] = frame_pixels[source : source + size * 4]
                    finally:
                        bpy.data.images.remove(image)
                sheet = bpy.data.images.new("Mask Warden Export", width=size * frame_count, height=size, alpha=True)
                sheet.pixels.foreach_set(pixels)
                sheet.filepath_raw = os.path.join(output_dir, f"mask_warden_{name}_{direction}.png")
                sheet.file_format = "PNG"
                sheet.save()
                print("Exported", sheet.filepath_raw, flush=True)
                bpy.data.images.remove(sheet)
                sheet = None
finally:
    if sheet is not None:
        bpy.data.images.remove(sheet)
    rig.animation_data.action = original_action
    scene.frame_set(original_frame)
    camera.matrix_world = original_camera_matrix
    camera.data.type = original_camera_type
    camera.data.ortho_scale = original_ortho_scale
    scene.render.resolution_x, scene.render.resolution_y, scene.render.resolution_percentage = original_resolution
    scene.render.filepath = original_render_path
    scene.render.image_settings.file_format = original_format
    scene.render.image_settings.color_mode = original_color_mode
    scene.render.film_transparent = original_transparency

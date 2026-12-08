"""Export the Lantern Seed Blender scene as a horizontal RGBA spritesheet."""

import array
import os
import tempfile

import bpy


scene = bpy.data.scenes.get("Lantern Seed - Idle")
if scene is None or not bpy.data.filepath:
    raise RuntimeError("Open lantern_seed.blend before running this export script")

width = height = 64
frames = range(scene.frame_start, scene.frame_end + 1)
frame_count = len(frames)
output = os.path.join(os.path.dirname(bpy.data.filepath), "lantern_seed_idle.png")

original_scene = bpy.context.window.scene
original_frame = scene.frame_current
original_path = scene.render.filepath
original_resolution = (
    scene.render.resolution_x,
    scene.render.resolution_y,
    scene.render.resolution_percentage,
)
original_format = scene.render.image_settings.file_format
original_color_mode = scene.render.image_settings.color_mode
original_transparency = scene.render.film_transparent
sheet = None

try:
    bpy.context.window.scene = scene
    scene.render.resolution_x = width
    scene.render.resolution_y = height
    scene.render.resolution_percentage = 100
    scene.render.image_settings.file_format = "PNG"
    scene.render.image_settings.color_mode = "RGBA"
    scene.render.film_transparent = True
    pixels = array.array("f", [0.0]) * (width * frame_count * height * 4)
    with tempfile.TemporaryDirectory(prefix="lantern-seed-") as directory:
        for index, frame in enumerate(frames):
            scene.frame_set(frame)
            scene.render.filepath = os.path.join(directory, f"frame-{frame:02d}.png")
            bpy.ops.render.render(write_still=True, scene=scene.name)
            image = bpy.data.images.load(scene.render.filepath, check_existing=False)
            try:
                if tuple(image.size) != (width, height):
                    raise RuntimeError(f"Unexpected rendered frame size: {tuple(image.size)}")
                frame_pixels = array.array("f", [0.0]) * (width * height * 4)
                image.pixels.foreach_get(frame_pixels)
                for row in range(height):
                    source = row * width * 4
                    destination = (row * width * frame_count + index * width) * 4
                    pixels[destination : destination + width * 4] = frame_pixels[source : source + width * 4]
            finally:
                bpy.data.images.remove(image)

    sheet = bpy.data.images.new("Lantern Seed Idle Export", width=width * frame_count, height=height, alpha=True)
    sheet.pixels.foreach_set(pixels)
    sheet.filepath_raw = output
    sheet.file_format = "PNG"
    sheet.save()
    print(f"Exported {frame_count} frames to {output}")
finally:
    if sheet is not None:
        bpy.data.images.remove(sheet)
    scene.frame_set(original_frame)
    scene.render.filepath = original_path
    scene.render.resolution_x, scene.render.resolution_y, scene.render.resolution_percentage = original_resolution
    scene.render.image_settings.file_format = original_format
    scene.render.image_settings.color_mode = original_color_mode
    scene.render.film_transparent = original_transparency
    bpy.context.window.scene = original_scene

import sys
sys.path.insert(0, "/opt/blender-python")

import bpy
import math
import os
import sys
from mathutils import Vector

ROOT = os.getcwd()
OUT = os.path.join(ROOT, "animation-review")
os.makedirs(OUT, exist_ok=True)

MODELS = [
    ("Миньон-мечник", "assets/models/Skeleton_Minion_v2.glb",
     [("Ходьба", "walking_a"), ("Быстрый шаг (B)", "walking_b"), ("Бег", "running_b")]),
    ("Танк", "assets/models/Skeleton_Tank.glb",
     [("Ходьба", "walking_a"), ("Быстрый шаг (B)", "walking_b"), ("Бег", "running_b")]),
    ("Арбалетчик", "assets/models/Skeleton_Crossbowman.glb",
     [("Ходьба", "walking_a"), ("Быстрый шаг (B)", "walking_b"), ("Бег", "running_b")]),
    ("Маг", "assets/models/Skeleton_Mage.glb",
     [("Ходьба", "walking_a"), ("Быстрый шаг (B)", "walking_b"), ("Бег", "running_b")]),
    ("Кавалерист", "assets/models/Skeleton_Cavalry_Rapier.glb",
     [("Шаг лошади", "mounted_walk"), ("Рысь", "mounted_trot"), ("Галоп", "mounted_gallop")]),
]

def clear_scene():
    bpy.ops.object.select_all(action="SELECT")
    bpy.ops.object.delete(use_global=False)
    for datablocks in (bpy.data.meshes, bpy.data.curves, bpy.data.cameras, bpy.data.lights, bpy.data.armatures, bpy.data.actions, bpy.data.materials, bpy.data.images):
        pass

def setup_camera(objects, tag):
    depsgraph = bpy.context.evaluated_depsgraph_get()
    points = []
    for obj in objects:
        if obj.type != "MESH":
            continue
        evaluated = obj.evaluated_get(depsgraph)
        for corner in evaluated.bound_box:
            points.append(evaluated.matrix_world @ Vector(corner))
    if not points:
        center = Vector((0, 0, 1))
        size = 2.0
    else:
        minimum = Vector((min(p[i] for p in points) for i in range(3)))
        maximum = Vector((max(p[i] for p in points) for i in range(3)))
        center = (minimum + maximum) * 0.5
        size = max(maximum[i] - minimum[i] for i in range(3))
        size = max(size, 1.0)

    bpy.ops.object.camera_add(location=center + Vector((size * 1.5, -size * 2.8, size * 0.85)))
    camera = bpy.context.object
    direction = center - camera.location
    camera.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()
    camera.data.type = "ORTHO"
    camera.data.ortho_scale = size * 1.75
    bpy.context.scene.camera = camera

    bpy.ops.object.light_add(type="AREA", location=center + Vector((size, -size * 1.5, size * 2.5)))
    light = bpy.context.object
    light.data.energy = 1700
    light.data.shape = "DISK"
    light.data.size = size * 2.0
    light.rotation_euler = (center - light.location).to_track_quat("-Z", "Y").to_euler()

def choose_action(actions, wanted):
    aliases = {
        "walking_a": ("movementbasic_walking_a", "walking_a", "walk_a"),
        "walking_b": ("movementbasic_walking_b", "walking_b", "walk_b"),
        "running_b": ("movementbasic_running_b", "running_b", "run_b"),
        "mounted_walk": ("mounted_walk", "mount_walk", "horse_walk"),
        "mounted_trot": ("mounted_trot", "mount_trot", "horse_trot"),
        "mounted_gallop": ("mounted_gallop", "mount_gallop", "horse_gallop"),
    }
    for alias in aliases[wanted]:
        for action in actions:
            if alias in action.name.casefold():
                return action
    return None

def render_one(model_name, model_path, label, key, index):
    clear_scene()
    bpy.ops.import_scene.gltf(filepath=os.path.join(ROOT, model_path))
    imported = list(bpy.context.scene.objects)
    armatures = [obj for obj in imported if obj.type == "ARMATURE"]
    actions = list(bpy.data.actions)
    action = choose_action(actions, key)
    actual_name = action.name if action else "АНИМАЦИЯ НЕ НАЙДЕНА"
    if action and armatures:
        for arm in armatures:
            arm.animation_data_create()
            arm.animation_data.action = action
        start = int(action.frame_range[0])
        end = int(action.frame_range[1])
        frame = max(start, min(end, start + max(0, end - start) // 2))
        bpy.context.scene.frame_set(frame)
    else:
        bpy.context.scene.frame_set(1)

    setup_camera(imported, model_name)
    scene = bpy.context.scene
    scene.render.engine = "BLENDER_WORKBENCH"
    scene.render.resolution_x = 640
    scene.render.resolution_y = 640
    scene.render.resolution_percentage = 100
    scene.render.image_settings.file_format = "PNG"
    scene.render.film_transparent = False
    scene.display.shading.light = "STUDIO"
    scene.display.shading.studio_light = "paint.sl"
    scene.display.shading.color_type = "MATERIAL"
    scene.display.shading.background_type = "WORLD"
    scene.display.shading.show_shadows = True
    scene.display.shading.show_cavity = True
    scene.display.shading.cavity_type = "BOTH"
    scene.world.color = (0.035, 0.035, 0.045)
    scene.render.filepath = os.path.join(OUT, f"{index:02d}.png")
    bpy.ops.render.render(write_still=True)
    with open(os.path.join(OUT, "animation_report.txt"), "a", encoding="utf-8") as report:
        report.write(f"{model_name} | {label} | {model_path} | {actual_name}\n")
    print(f"RENDERED {model_name} / {label} / {actual_name}")

if __name__ == "__main__":
    for model_name, model_path, clips in MODELS:
        if not os.path.isfile(os.path.join(ROOT, model_path)):
            print(f"MISSING MODEL: {model_path}")
            continue
        for clip_index, (label, key) in enumerate(clips):
            render_one(model_name, model_path, label, key, MODELS.index((model_name, model_path, clips)) * 3 + clip_index + 1)

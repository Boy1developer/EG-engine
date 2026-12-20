#!/usr/bin/env python3
"""Writes the reference benchmark projects (S1-S5) and their camera paths.

The scene documents follow the current scene format (version 11) exactly as
SceneSerializer.cpp reads it, and the manifests follow the project format
(version 2). Everything is generated deterministically so the files can be
reviewed as a diff and regenerated after a format change:

    python scripts/make_bench_scenes.py

Outputs (committed):
    tests/bench/S1.egproj ... tests/bench/S5.egproj
    tests/bench/S1.camera.json ... tests/bench/S5.camera.json

Reference scenes (integration plan, section 2.2):
    S1  empty scene
    S2  100 cubes + one shadowed directional light
    S3  500 cubes + eight shadowed directional lights
    S4  advanced materials: transparent, clear coat, parallax, triplanar
    S5  S4 plus eight shadowed lights (the plan's S5 keeps the model import
        preview open; that preview target belongs to the deferred window
        work, so S5 approximates it with doubled load for now)

Known gap: the repository has no heavy FBX asset, so the scenes use only
engine primitives; drop a real model into a bench project when one is
available.
"""

from __future__ import annotations

import json
import math
from pathlib import Path

SCENE_FORMAT_VERSION = 11
PROJECT_FORMAT_VERSION = 2
BENCH_DIR = Path(__file__).resolve().parent.parent / "tests" / "bench"


def material(**overrides: object) -> dict:
    """One material with every field the serializer requires at v11."""
    value: dict = {
        "baseColor": [0.8, 0.8, 0.8],
        "metallic": 0.0,
        "roughness": 0.5,
        "emissive": [0.0, 0.0, 0.0],
        "normalScale": 1.0,
        "occlusionStrength": 1.0,
        "albedoMap": "",
        "normalMap": "",
        "ormMap": "",
        "emissiveMap": "",
        "sourceFile": "",
    }
    value.update(overrides)
    return value


def scene_object(object_id: int, type_name: str, name: str,
                 position: tuple = (0.0, 0.0, 0.0),
                 rotation: tuple = (0.0, 0.0, 0.0),
                 scale: tuple = (1.0, 1.0, 1.0),
                 surface: dict | None = None,
                 light: dict | None = None) -> dict:
    entry = {
        "id": str(object_id),
        "templateId": "0",
        "type": type_name,
        "name": name,
        "parentId": "0",
        "transform": {
            "position": list(position),
            "rotation": list(rotation),
            "scale": list(scale),
        },
        "material": surface if surface is not None else material(),
        "modelPath": "",
        "modelHash": "0",
        "materialSlots": [],
        "castShadow": True,
        "receiveShadow": True,
    }
    if light is not None:
        entry["directionalLight"] = light
    return entry


def directional_light(intensity: float = 1.0) -> dict:
    return {
        "enabled": True,
        "color": [1.0, 0.96, 0.9],
        "intensity": intensity,
        "shadowsEnabled": True,
        "shadowStrength": 1.0,
        "shadowBias": 0.002,
        "showShadowVolume": False,
    }


def scene_document(objects: list) -> str:
    document = {
        "format": "eg-engine-scene",
        "version": SCENE_FORMAT_VERSION,
        "objects": objects,
        "templates": [],
        "hemisphereLights": [],
    }
    return json.dumps(document, separators=(",", ":"))


def project_manifest(name: str, scene: str) -> dict:
    return {
        "format": "egproject",
        "formatVersion": PROJECT_FORMAT_VERSION,
        "name": name,
        "activeScene": 0,
        "scenes": [{"name": "Scene 1", "document": scene}],
    }


def camera_path(seconds: float, radius: float, height: float) -> dict:
    samples = []
    count = 8
    for index in range(count + 1):
        angle = 2.0 * math.pi * index / count
        position = [math.cos(angle) * radius, height, math.sin(angle) * radius]
        forward = [-position[0], -height * 0.25, -position[2]]
        samples.append({
            "time": round(seconds * index / count, 3),
            "position": [round(value, 3) for value in position],
            "forward": [round(value, 3) for value in forward],
        })
    return {"samples": samples}


def grid(count: int, spacing: float = 2.5, columns: int = 10) -> list:
    objects = []
    for index in range(count):
        column = index % columns
        row = (index // columns) % columns
        layer = index // (columns * columns)
        objects.append(scene_object(
            index + 1, "cube", f"Cube {index + 1}",
            position=(column * spacing, 0.5 + layer * spacing, row * spacing)))
    return objects


def scene_s1() -> list:
    return []


def scene_s2() -> list:
    objects = grid(100)
    objects.append(scene_object(101, "directionallight", "Sun",
                                rotation=(-45.0, 30.0, 0.0),
                                light=directional_light()))
    return objects


def scene_s3() -> list:
    objects = grid(500)
    for index in range(8):
        objects.append(scene_object(
            501 + index, "directionallight", f"Sun {index + 1}",
            rotation=(-30.0 - index * 5.0, index * 45.0, 0.0),
            light=directional_light(0.5)))
    return objects


def scene_s4() -> list:
    surfaces = [
        material(opacity=0.45, surfaceType=1),           # transparent
        material(clearCoat=1.0, clearCoatSmoothness=0.9), # clear coat
        material(heightMap="", heightScale=4.0),          # parallax settings
        material(triplanar=True, triplanarSharpness=8.0),
        material(metallic=1.0, roughness=0.2),
    ]
    objects = []
    for index in range(20):
        objects.append(scene_object(
            index + 1, "cube" if index % 2 == 0 else "sphere",
            f"Material {index + 1}",
            position=((index % 5) * 3.0, 1.0, (index // 5) * 3.0),
            surface=surfaces[index % len(surfaces)]))
    objects.append(scene_object(21, "directionallight", "Sun",
                                rotation=(-45.0, 30.0, 0.0),
                                light=directional_light()))
    return objects


def scene_s5() -> list:
    objects = scene_s4()
    for index in range(8):
        objects.append(scene_object(
            100 + index, "directionallight", f"Sun {index + 1}",
            rotation=(-30.0 - index * 5.0, index * 45.0, 0.0),
            light=directional_light(0.5)))
    return objects


SCENES = {
    "S1": (scene_s1, camera_path(4.0, 8.0, 4.0)),
    "S2": (scene_s2, camera_path(6.0, 16.0, 8.0)),
    "S3": (scene_s3, camera_path(6.0, 24.0, 12.0)),
    "S4": (scene_s4, camera_path(6.0, 12.0, 5.0)),
    "S5": (scene_s5, camera_path(6.0, 12.0, 5.0)),
}


def main() -> int:
    BENCH_DIR.mkdir(parents=True, exist_ok=True)
    for name, (build, path) in SCENES.items():
        objects = build()
        manifest = project_manifest(name, scene_document(objects))
        (BENCH_DIR / f"{name}.egproj").write_text(
            json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
        (BENCH_DIR / f"{name}.camera.json").write_text(
            json.dumps(path, indent=2) + "\n", encoding="utf-8")
        print(f"{name}: {len(objects)} object(s)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

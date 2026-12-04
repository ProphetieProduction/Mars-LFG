"""Regenerate every MegaJam2026 3D asset (textures, GLBs, previews).
Usage: blender --background --python build_all.py [-- SM_Name ...]"""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mjlib
import assets_places, assets_capsule, assets_ships, assets_hub, assets_vehicles, assets_props, assets_ops  # noqa: F401 (register assets)

if __name__ == "__main__":
    mjlib.run(mjlib.cli_names())

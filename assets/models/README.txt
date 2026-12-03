# Open-Strike models

Third-person/world weapon meshes use the CC0 models under `external/`.
First-person placeholder arm/knife viewmodels were removed. The client now uses an
actual CC0 weapon mesh as a first-person weapon without fake hands or arms until a
production arm rig is authored.

Blockout props live under `blockout/` and `assets/props/`.

The viewmodel GLB exporter remains at `tools/blender/export_viewmodel.py`; there is
currently no shipped first-person arm source asset.

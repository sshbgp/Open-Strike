# Open-Strike props

`crate.gltf` is an original, procedurally generated blockout crate (CC0-1.0). It
uses an embedded binary buffer so it can be loaded without external files.

Runtime maps reference props with a `prop_static` object:

```json
{"kind": "prop_static", "model": "assets/props/crate.gltf",
 "x": 0, "y": 0, "z": 0, "angle": 0, "scale": 1}
```

The current glTF loader imports positions, normals, UVs, indices, node transforms
and PBR base-colour factors. Image textures are not uploaded to the GPU yet.

# Open-Strike

Open-source competitive tactical FPS built on an original C++26/Vulkan engine.
No Valve code, maps or assets are used.

## Build

Windows defaults to the Direct3D 11 renderer (feature level 11.0+); Linux uses Vulkan.

```powershell
.\scripts\build_windows.ps1
```

Optional backend override:

```powershell
cmake --preset windows-gcc-debug -DOS_RENDERER_BACKEND=vulkan
```

## Run

```powershell
.\build\windows-gcc-debug\game\client\openstrike.exe
.\scripts\run_wrench.cmd
```

## Compile maps to BSP

```powershell
.\build\windows-gcc-debug\tools\bsp_compiler\openstrike_bsp_compiler.exe `
  assets\maps\de_foundry.wmap assets\maps\de_foundry.bsp
```

Open-Strike `.bsp` is the original OSBSP1 package (validated map JSON, brush BSP
tree, checksums). It is not a Valve/Source BSP file.

## Validate content

```powershell
.\build\windows-gcc-debug\tools\asset_validator\openstrike_asset_validator.exe assets
```

## Docs

- `ENGINE_STATUS.md`
- `ARCHITECTURE.md`
- `IMPLEMENTATION_ROADMAP.md`
- `ENGINEERING_LOG.md`
- `docs/ASSET_AUDIT.md`
- `docs/MOVEMENT.md`
- `docs/CHARACTER_RENDERING.md`
- `docs/UI.md`
- `THIRD_PARTY_ASSETS.md`
- `docs/BSP_FORMAT.md`
- `docs/CONTENT_WORKFLOW.txt`
- `docs/WRENCH.txt`

## License

Apache-2.0. See `LICENSE` and `NOTICE`.

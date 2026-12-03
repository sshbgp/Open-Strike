# Open-Strike

Open-source competitive tactical FPS built on an original C++26/Vulkan engine.
No Valve code, maps or assets are used.

## Build

```powershell
.\scripts\build_windows.ps1
```

## Run

```powershell
.\build\windows-gcc-debug\game\client\openstrike.exe
.\scripts\run_wrench.cmd
```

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
- `docs/CONTENT_WORKFLOW.txt`
- `docs/WRENCH.txt`

## License

Apache-2.0. See `LICENSE` and `NOTICE`.

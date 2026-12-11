<p align="center">
  <h1>Open-Strike</h1>
  <p>Open-source competitive tactical FPS<br>Own engine · Own tools · Own formats</p>
</p>

<p align="center">
  <a href="LICENSE">License</a> ·
  <a href="AGENTS.md">Build</a> ·
  <a href="AGENTS.md">Docs</a> ·
  <a href=".github/CONTRIBUTING.md">Contribute</a>
</p>

---

**Open-Strike** is a competitive tactical FPS built on **Briscard**, a custom C++26 engine.
It aims for the feel of modern tactical shooters while using only original code, models, maps and file formats.

| | |
|---|---|
| Language | C++26 |
| Renderer | Direct3D 11 |
| Platform | Windows 10/11 |
| Tick rate | 128 Hz |
| License | Apache-2.0 |

## Features

- Authoritative 128 Hz server with client prediction and lag compensation
- Competitive rules (MR12, bomb, economy, buy menu)
- Original weapons, viewmodels and HUD
- **Wrench** map and weapon editor
- Deterministic movement and collision

## Quick start

```powershell
powershell -ExecutionPolicy Bypass -File scripts/setup_windows.ps1
powershell -ExecutionPolicy Bypass -File scripts/build_windows.ps1
.\build\windows-gcc-debug\game\client\openstrike.exe
```

Full instructions: [AGENTS.md](AGENTS.md)

## Documentation

Start here:

- [Building](AGENTS.md)
- [Architecture](AGENTS.md)
- [Standards](AGENTS.md)
- [Wrench](AGENTS.md)

All guides: [AGENTS.md](AGENTS.md)

## Contributing

Contributions are welcome. All content must be original or permissively licensed.  
See [.github/CONTRIBUTING.md](.github/CONTRIBUTING.md).

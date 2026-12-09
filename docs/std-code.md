# Code Organization

## Ownership

| Folder | Owns |
|--------|------|
| `engine/core` | math, log, clock |
| `engine/renderer` | rendering |
| `engine/console` | console |
| `game/viewmodel` | viewmodel skeleton, controller, and first-person presentation |
| `game/ui` | HUD and menus |
| `editor/wrench` | editor |

## Rules

- One responsibility per file
- Prefer `.h` + `.cpp`
- Dependencies only flow game → engine
- Keep files small and focused

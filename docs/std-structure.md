# Project Structure

## Layout

```
assets/          runtime content
cfg/             configs
docs/            documentation
engine/          core engine
game/            gameplay
editor/          Wrench
server/          dedicated server
tools/           utilities
tests/           tests
```

## Rules

- `engine/` does not depend on `game/`
- Only ship final assets in `assets/`
- Keep the root clean
- Use short, clear file names

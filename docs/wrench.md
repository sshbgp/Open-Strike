# Wrench — the Briscard editor

Wrench is the editor of **Briscard**, the engine Open-Strike runs on. It edits maps and weapons. Its workflow is inspired by
Hammer and Unreal's level editor, but the code and formats are original.

```powershell
.\scripts\run_wrench.cmd                       # opens the Project Hub
.\scripts\run_wrench.cmd --inspect assets\models\viewmodels\ak47.glb   # Model Inspector
.\scripts\run_wrench.cmd assets\maps\default.wmap
```

Always launch from the repository root (the script does this) so `assets/` resolves.

## Window layout

Panels dock like in Unreal or Blender: drag a panel's tab to move it, drop it on another panel
to stack them as tabs, or drag the edges between panels to resize. **View > Reset Layout**
restores the default. The layout is saved in `wrench_layout.ini`.

| Area | Purpose |
|---|---|
| Menu bar | File, Edit, View, Map, Tools, Help |
| **Toolbar** (top) | Save, Open, Undo/Redo, 2D / 3D / First-person view, Snap, Validate, and **Playtest** (right) |
| **Tools** (left) | Tool palette with icons and shortcuts, grid/zoom settings, map actions |
| **Viewport** (centre) | 2D top view, 3D fly camera, or first-person walk |
| **Inspector** (right) | Selected object's properties, faces, map properties, outliner, visgroups, layers |
| **Assets** (bottom right) | Asset browser with thumbnails or type icons, filters and drag-and-drop |
| Status bar | Tool, object count, selection, cursor position, zoom, snap, last message |

## Viewports

| Mode | Key | Controls |
|---|---|---|
| First Person (default) | F4 | Mouse captured automatically. WASD move, Space jump, Ctrl crouch, Shift walk. Uses the game's real movement and collision. Esc releases the mouse; click to recapture. |
| 3D Fly | F5 | Hold RMB to look, WASD to fly, Q/E down/up, Shift boost, Ctrl slow, wheel changes speed, F focuses the selection. |
| 2D Top (XY) | F3 toggles 2D/3D | Wheel zooms smoothly toward the cursor; middle-drag or Space+drag pans. All brush-editing tools work here. |

## Tools

| Tool | Key | Use |
|---|---|---|
| Select | 1 | Click to select; Shift/Ctrl add or toggle; drag empty space to marquee; drag selection to move. |
| Block | 2 | Drag in the 2D view to create a box brush. |
| Vertex Edit | Shift+V | Select a brush first. Drag its corner handles (2D view) to reshape it — wedges, ramps, angled walls. Moves that would make the brush flat or inside-out are ignored. |
| Clip | Shift+X | Select brushes, then drag a line across them in the 2D view. Each brush is split into two along a vertical plane through the line. |
| Attacker / Defender Spawn | 3 / 4 | Click to place a spawn (origin at the feet; set `Angle` for facing). |
| Bombsite A / B, Buy Zone | 5 / 6 / 7 | Click to place a trigger volume, then resize it in the Inspector. |
| Light | 8 | Point light with colour, intensity and radius. |
| Prop | 9 | glTF/GLB model; set `Model`, `Angle` and `Scale`. |
| Practice Bot | 0 | Aim-training target (`static` or `strafe`). |

## Brushes

A brush is either a **box** (position + size) or a **convex solid** (a set of planes).
Vertex Edit and Clip turn a box into a convex solid automatically. Both kinds can be
moved, resized, copied and saved; convex solids keep their shape when resized because
their planes are stored relative to the brush's bounding box.

**Blockout CSG** (Map menu): *Hollow* turns a box into walls of a chosen thickness;
*Subtract* carves the selected cutters out of a target box.

### Per-face textures

Select a brush and open **Faces** in the Inspector.

- Box brushes share one material. Press **Make Faces Editable** to give each face its
  own (sloped boxes keep their slope).
- Pick a face from the **Face** list (labelled `top`, `+X`, `angled`, …), then set its
  **Face Material**, **Shift**, **Scale** and **Rotation**.
- **Apply To All Faces** copies the current face's settings to every face; **Reset Face**
  returns it to the brush material with default alignment.

Textures are **world-aligned**: one tile covers 64 units and is projected along the
face's dominant axis, so neighbouring brushes line up without manual alignment.
Face textures follow their faces when the brush is reshaped or clipped.

### Materials

The material lists contain the built-in materials (`concrete`, `brick`, `metal`,
`wood`, `floor`, `trim`, `glass`, `dev_grey`, `dev_orange` and the photo materials) plus
every image in `assets/materials/`. `dev_grey`/`dev_orange` are measurement textures for blockouts.
Add a texture by dropping a JPG/PNG into `assets/materials/` (see
[content-pipeline.md](content-pipeline.md)).

## Interface design

Wrench's look is defined in one file, `editor/wrench/theme.h`; change colours there, never
inline. The rules:

- **Neutral graphite surfaces** so textures and lighting in the viewport read true. Depth comes
  from small lightness steps, not heavy borders.
- **Blue means interactive** (focus, checkboxes, sliders, selected list rows).
  **Orange means selected object** in the viewports — nothing else uses it.
- **Status colours never change meaning.** Text contrast meets WCAG AA (primary ~13:1,
  secondary ~6:1).
- 4 px spacing grid, 4 px corner radius, Inter 15 px font.
- **Icons** come from the Lucide icon font (`assets/fonts/lucide.ttf`), listed by name in
  `editor/wrench/icons.h`; browse more at <https://lucide.dev/icons>. Every tool shows its
  icon, label and shortcut, with a tooltip on hover.
- **Motion is short and purposeful:** tool rows fade their hover highlight and grow an accent
  bar when chosen; notifications (bottom right) slide in, stay 4 s and fade out. Their colour
  follows the status colours (green done, amber warning, red error, blue info).
- The **status bar** shows tool, object count, selection, cursor position, zoom and snap.

| Role | Colour | Hex |
|---|---|---|
| Canvas / panels / inputs / hover / pressed | graphite scale | `#141517` `#1C1D20` `#25272A` `#2E3034` `#383B40` |
| Text / secondary / disabled | | `#E3E5E8` `#9DA1A8` `#5F636A` |
| Accent (interactive, focus) | blue | `#3D8BFD` |
| Selected object | orange | `#FF9F1A` |
| Success / warning / error / info | green / amber / red / blue | `#3FB950` `#D29922` `#F85149` `#58A6FF` |
| Axes X / Y / Z | red / green / blue | `#E5484D` `#46A758` `#3E7BFA` |

Map objects in the 2D view:

| Object | Colour | Hex |
|---|---|---|
| Brush | grey | `#8B9099` |
| Attacker spawn | coral | `#F07167` |
| Defender spawn | blue | `#4C9AFF` |
| Bombsite | red (translucent) | `#E5484D` |
| Buy zone | green (translucent) | `#46A758` |
| Light | yellow | `#F5D90A` |
| Prop | teal | `#12A594` |
| Practice bot | purple | `#A371F7` |

Brushes are drawn without labels; entity labels appear when zoomed in (0.6 px/unit or more)
or when the object is selected.

## Organising a map

- **Outliner:** every object, with filter, hide/lock and layer assignment.
- **Layers:** add, rename, remove, toggle visibility/lock; new objects go to the active layer.
- **Visgroups:** show/hide objects by kind.
- **Prefabs:** **Map > Create Prefab from Selection** saves a `.wprefab` (stairs, doorways, catwalks and more
  ship in `assets/prefabs/`); double-click one in the asset browser to place it.
- **Asset browser:** models, materials, maps, weapons, prefabs and audio, with
  thumbnails. Double-click or drag to place/apply. Right-click to open a model in
  Blender, a texture in its default editor, or reveal the file.

## Validating, compiling and playtesting

- **Validate Map** reports missing spawns, bombsites or buy zones, bad volume sizes,
  missing prop files and spawns stuck inside brushes.
- **Map > Playtest Map** saves, compiles to `.bsp`, starts a local dedicated server
  with the map and launches the client connected to it.
- Headless, for scripts and CI:

```powershell
wrench.exe --validate assets\maps\default.wmap
wrench.exe --compile  assets\maps\my_map.wmap assets\maps\my_map.osmap
```

## Weapon Maker

**Tools > Weapon Maker** edits `.osweapon` files: damage, fire rate, magazine and
reserve, reload time, deploy (draw) time, accuracy and spread, recoil recovery, penetration, hit-group
multipliers, pellets and a visual recoil-pattern editor. The game reads weapon data
from the catalog; Weapon Maker does not hot-reload a running game yet.

## Saving and recovery

- Ctrl+S saves; saves are atomic (written to a temporary file, then renamed).
- Wrench autosaves to `assets/maps/wrench_autosave.wmap` and offers recovery after a crash.
- Undo/redo keeps 128 named steps and restores the selection.

## Model Inspector

Double-click a model in the Assets panel (or start with `--inspect <model.glb>`). It shows size,
triangles, materials (with normal/ORM maps), the skeleton, sockets (`socket_*` bones with their
position at the current frame) and every animation clip with play/pause, loop, a time scrubber and
a speed slider.

Viewmodels (`assets/models/viewmodels/*.glb`) open in **First person (as in game)**: the same
camera mapping, FOV and offset rules the game uses (shared code: `to_first_person_view`), so what
you see here is what players see. `viewmodel_fov` and `viewmodel_offset_x/y/z` sliders preview the
player settings; untick it to orbit the model instead.

### Checks and textures

The inspector runs the asset validator on the open model (**Checks**: required clips, sockets,
skinning, budgets) and lists each material's base / normal / ORM texture files (**Textures**).

## Movement Lab (Tools > Movement Lab)

Sliders for gravity, accelerate, friction and air accelerate, auto-bunnyhop and the speed cap,
with CS2 / Surf / Climb presets. **Launch test game** starts the game on a map with the control
port open; every change is then applied live, and the panel shows the player's speed and top
speed as you move.

### Grip editor (Hands)

For viewmodels the inspector has a **Hands (grip editor)** section: right/left hand and shoulder
offsets in centimetres (view space: X right, Y forward, Z up). **Save** writes
`assets_src/viewmodel_holds/<weapon>.json`; **Save & Rebuild in Blender** also runs the installed
Blender in the background (`build_ak47.py -- viewmodel` for the AK, otherwise
`build_defaults.py -- viewmodel <weapon>`) and exports. The AK arms are placed by
`build_fp_arm.py` from the gun's named parts and do not need the MPFB add-on. Other viewmodels are
still posed by `fp_arms.py`, which does. The inspector reloads the result automatically.

### Blender round trip

- **Open in Blender** (Model Inspector button, or right-click an asset > Open in Blender) opens
  the editable source `assets_src/**/<name>.blend` when it exists (`ak47_dropped` maps to `ak47`);
  otherwise it starts Blender with an empty scene and imports the exported `.glb`. Wrench uses
  its bundled Blender, else the newest one installed under Program Files.
- Export again from Blender (Open-Strike panel > Export). The Model Inspector notices the new
  file within half a second and reloads it, keeping the selected clip and time. The game does the
  same for the viewmodel you are holding (checked once a second; the log says
  `Reloaded viewmodel ...`).

## Command line

| Argument | Effect |
|---|---|
| `<file>.wmap` or `--map <file>` | Open a map |
| `--weapon <file>` | Open a weapon in Weapon Maker |
| `--template` | Open the two-bombsite blockout template |
| `--export-template` | Write the template to `assets/maps/default.wmap` and exit |
| `--2d` / `--3d` | Start in the 2D or 3D viewport |
| `--validate <file>` | Validate a map and exit (non-zero on errors) |
| `--compile <in> <out>` | Compile a map package and exit |

## Shortcuts

| Key | Action |
|---|---|
| 1, 2, 3–0 | Select, Block, entity tools |
| Shift+V / Shift+X | Vertex Edit / Clip |
| F3 / F4 / F5 | Toggle 2D/3D, First Person, 3D Fly |
| G | Toggle grid snap |
| Ctrl+Z / Ctrl+Y | Undo / redo |
| Ctrl+C / Ctrl+V / Ctrl+D | Copy / paste / duplicate |
| Delete | Delete selection |
| Ctrl+N / Ctrl+O / Ctrl+S | New / open / save |
| Ctrl+Shift+O / Ctrl+Shift+S | Open dialog / Save As |

## Current limitations

- Vertex Edit moves corners in the top view (X/Y); height changes use the Inspector.
- Clip makes vertical cuts and keeps both halves.
- Light baking, visibility (PVS) and navmesh baking are not implemented yet.
- Prefabs are copied on placement; there are no linked prefab instances yet.

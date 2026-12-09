# Documentation

This index is the entry point for project documentation. Keep one authoritative guide per
topic; put implementation detail next to its subsystem guide rather than duplicating it in
roadmaps or audit snapshots.

## Standards (read first for new work)

| Document | Use it for |
|---|---|
| [Standards index](std.md) | Overview of all standards |
| [Project structure](std-structure.md) | Folders, naming, layout, security |
| [Code organization](std-code.md) | Module ownership, file rules, maintainability |
| [Console](std-console.md) | Commands, colors, output rules |
| [Config system](std-config.md) | Config files and load order |
| [Viewmodel](std-vm.md) | Viewmodel space, offsets, rebuild target |

## Start here

| Document | Use it for |
|---|---|
| [Building](building.md) | Toolchain, builds, tests, running the game and tools |
| [Architecture](architecture.md) | Repository modules, dependencies and data flow |
| [Automation](automation.md) | Local game and Wrench control ports |
| [Coding conventions](code.md) | C++ style and test expectations |
| [Technical decisions](decisions.md) | Decisions that constrain implementation |
| [Development roadmap](roadmap-core.md) | Current confirmed priorities and remaining gaps |

## Game and tools

| Document | Use it for |
|---|---|
| [Wrench](wrench.md) | Editor workflow, tools and shortcuts |
| [Map formats](map-format.md) | `.wmap`, OSBSP1 `.bsp` and map conventions |
| [Map visibility & PVS](pvs.md) | Current BVH evaluation, OSBSP1 v2 compiled PVS and occlusion culling design |
| [Content pipeline](pipeline.md) | Asset layout, materials, Blender, prefabs and audio |
| [3D production architecture](3d.md) | Rig and runtime details for models and viewmodels |
| [Weapon gold standard](weapon-std.md) | Reference, trace, validation and export requirements |
| [Weapon references](weapon-refs.md) | Reference sources and weapon trace status |
| [Weapon playbook](weapon-playbook.md) | Step-by-step agent workflow for weapon work |
| [Viewmodel arms worklist](todo-vm.md) | Remaining first-person arms and hand tasks |
| [Viewmodel arms research](vm-research.md) | Grip references and measurements |
| [Movement](movement.md) | Movement measurements and independent reference model |
| [Developer tools](tools.md) | Labs, network simulator and utility executables |
| [Console](console.md) | Console commands, bindings, config and launch options |
| [Console reference](console-ref.md) | Generated command and cvar listing |

## Operations and policy

| Document | Use it for |
|---|---|
| [Linux server](server.md) | Dedicated-server deployment and systemd |
| [Performance](performance.md) | Benchmarks, instrumentation and known performance gaps |
| [Online play](online.md) | Self-hosted online-play plan |
| [Steam integration](steam.md) | Steamworks plan |
| [Third-party assets](third-party.md) | Asset provenance and licences |
| [Shot security implementation](implementation/STAGE_1_SHOT_SECURITY.md) | Server-authoritative shooting design |
| [Shot security test report](implementation/STAGE_1_TEST_REPORT.md) | Historical verification evidence for that implementation |

## Keeping docs current

- Update the relevant subsystem guide when behavior, formats or workflows change.
- Keep roadmap entries to work that is still open; put implementation history in commit history
  or a focused design note, not a second roadmap.
- Do not add a dated audit snapshot as a second source of current status.
- Link generated references to their generator and do not hand-edit generated output.

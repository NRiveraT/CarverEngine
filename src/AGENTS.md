# Carver source

Apply the relevant [engineering rules](../ENGINEERING.md). Check the actual checkout before assuming a planned API exists.

- `engine/scene/LevelKey.h` defines identity. Keep kind and ID together. When adding a placeable behavior, first check existing actor assets and components in `game/`. Preserve saved component IDs and serialized keys.
- `engine/Paths.cpp` can resolve a Preview directory as the project. Verify the selected root before writes. `carver/LevelFiles.cpp` owns paired level I/O. Keep terrain inputs and recovery generations consistent with the scene.
- The workflows in `live/` and `carver_ui/` own selection, permissions and history. Inspecting or browsing must not dirty or rewrite an asset. A failed load must leave a coherent previous selection, save target and retry path.
- Keep runtime paths buildable with `CAVE_TOOLS=OFF`. A renderer or terrain change must account for collision, streaming and base-quality behavior where affected. Keep the automation guard enabled.

# Where the moves come from

`library.json` names the source of every move in its `source` and `licence` entries.

| Source in `library.json` | From | Licence |
|---|---|---|
| `Rocketbox <take>` | https://github.com/microsoft/Microsoft-Rocketbox, folder `Assets/Animations` | MIT, Copyright (c) 2020 Microsoft. The notice must ship with every game that uses the move; its text is in [THIRD_PARTY_NOTICES.md](../../THIRD_PARTY_NOTICES.md) |
| `Mesh2Motion <clip>` | https://github.com/Mesh2Motion/mesh2motion-app | Animations are CC0 |
| `Quaternius <clip>` | Universal Animation Library by Quaternius, https://quaternius.com | CC0 |
| `Carver` | Made for Carver: poses written in `tools/characters/moves.json`, some on top of one moment of another move | own work, same terms as Carver. `idle_hips`, `salute` and the others that start from `idle` still contain its Rocketbox pose, so the MIT notice covers them too |

All captured clips were cut, moved to the bones of the `game_engine` rig, freed of their forward travel and, for loops, closed, by
`tools/characters/moves.py`. Some were changed further (bent back for `walk_old`, held arms for `carry_walk`); `moves.json` says how.

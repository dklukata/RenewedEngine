# Notes for AI agents

- **To add or change an engine**, follow [docs/AI_ENGINE_GUIDE.md](docs/AI_ENGINE_GUIDE.md). Engines, exhaust lines
  and cars are data (`data/`, one folder per pack): no C++ change is needed for them.
- Every field is described in [docs/DATA_FORMAT.md](docs/DATA_FORMAT.md). How the plugin works, with the game's
  addresses, is in [docs/HOW_IT_WORKS.md](docs/HOW_IT_WORKS.md).
- **Build:** Visual Studio 2022, 32-bit only:
  ```
  cmake -S . -B build -A Win32
  cmake --build build --config Release
  ```
- **Check offline:** `build/Release/RenewedEngineTest data <car> out full|city|drive|idle|pops|lift|limit` writes a WAV and a CSV
  (`RE_PACK=Vanilla` for that pack).
  The last line must end with `finite`. You cannot hear the result, so ask a human to listen in game before you
  call a sound done.
- **After a data change:** `python tools/tidy_data.py`, then `python tools/doc_tables.py` (the tables of the docs).
- **Rules of the project:**
  - Everything is in English.
  - No code or recordings are taken from other mods.
  - A sound problem is solved in the simulation, never with a filter or a tone curve: they hide the defect, and it stays. Correct the size that is
    wrong, or simulate what is missing. (The Vanilla pack's tone curves are its purpose: the tone of the original sounds.)
  - The game thread must never wait on the audio thread.
  - Every game address is for `gta_sa.exe` 1.0 US.

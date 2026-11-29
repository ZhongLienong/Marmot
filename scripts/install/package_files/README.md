# Marmot

`bin` holds `marmot`, the project tool, with the `marmotc` compiler and the
`marmotvm` VM it drives. `MarmotPrelude` contains `IO` and the other prelude
modules that the compiler loads by name.

Run the setup script once from this folder, then open a new terminal:

- Linux: `./install.sh`, and add the line it prints to your shell profile.
- Windows: `powershell -ExecutionPolicy Bypass -File install.ps1`

It puts `bin` on `PATH` and `MarmotPrelude` on `MARMOT_PATH`. After moving the
folder, run it again.

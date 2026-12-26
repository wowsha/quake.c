# quake.c

A Quake-compatible engine written from scratch in portable C99. MIT licence.

- Software renderer (multithreaded), and hardware renderers for OpenGL 2.1, OpenGL ES 3.0 (Android) and Metal (macOS)
- Linux, macOS and Windows through SDL2; [porting guide](docs/PORTING.md) for anything else
- Plays the shareware and registered game data (the remaster is not supported)
- Modern or classic status display
- Single player only: no network play

No game data is included.

## Play

1. Get a build from the Actions tab (artifacts) or the Releases page. macOS builds are made
   only for releases or when the "macOS" workflow is run by hand.
2. Put `pak0.pak` (and `pak1.pak` for the full game) in the `id1` folder beside the program.
3. Run `quake`.

WASD moves, Space jumps, Ctrl or left click fires, **Shift walks** (you run by default),
`~` opens the console. Options also has the HUD style and an FPS counter. Everything can be rebound in Options.

| Option | Meaning |
| --- | --- |
| `-gl` / `-soft` / `-metal` | choose the renderer (also in Options) |
| `-width N -height N`, `-fullscreen`, `-window` | video mode |
| `-basedir DIR` | the folder that holds `id1` |
| `-game DIR`, `-hipnotic`, `-rogue` | add a mod or mission pack directory |
| `+map e1m1` | run any console command at start |

`timedemo demo1` in the console measures frame rate.

## Build

    cmake -B build -DQUAKEC_FETCH_SDL=ON    # or without it, to use the system's SDL2
    cmake --build build --config Release

On Linux and macOS `make` also works if SDL2 is installed.

To publish a release, open Actions, pick **release**, press **Run workflow** and type a tag such as `0.1.0`; a tag with a suffix, such as `0.1.0-alpha`, is marked as a pre-release.

Downloaded releases check GitHub for a newer version at start and ask before
installing it (this needs `curl` and `tar`, which Windows, macOS and most Linux
systems have). Turn it off with **Check for updates** in Options or start the
game with `-noupdate`. Builds you compile yourself never check.

## LibreQuake

No Quake data? [LibreQuake](https://github.com/lavenderdotpet/LibreQuake) is a
free replacement. Download `full.zip` from its releases, unpack it, and point
the engine at the folder that holds `id1`:

    quake -basedir path/to/full

Full screen is under Options, on Alt+Enter, or `-fullscreen`.

## Saving

Besides the save slots, the game saves on its own when a level starts and every
two minutes of play after that, at moments that are safe to come back to. It is
the last row of the Load menu (`load auto` in the console). **Autosave** in
Options changes how often, or turns it off.

## Android

Install `quake.c-android.apk` from a release, open it and add your `pak0.pak`
(the launcher has a button for that). Move with the left side of the screen,
look around with the right; there are buttons for fire, jump, next weapon and
the menu. Move and size them under Options, **Touch controls**. It draws with OpenGL ES; the software renderer can be picked in
Options.

To build it yourself, with the Android SDK installed:

    android/get_sdl.sh
    gradle -p android assembleRelease

Released versions look for a newer release when the launcher opens, ask before
downloading it and let Android install it. The launcher has a switch for this.
Android asks once whether quake.c may install apps.

### The signing key

A phone only installs an update over an app signed with the same key, so
releases are refused until the repository has one. Make it once:

    sh tools/make_android_key.sh ~/quakec-key

and add the two files it writes as repository secrets (Settings, Secrets and
variables, Actions) under the files' names without `.txt`. Keep a private backup
and never commit them: whoever has the key can sign updates, and if it is lost,
installed copies cannot be updated.

## Tests

`make check` runs the unit tests and then the engine against
[LibreQuake](https://github.com/lavenderdotpet/LibreQuake), free game data it
downloads for the purpose: every level, demos, saving and loading, menus and
a few hundred deliberately damaged files. GitHub Actions does this on every
build, with memory checkers, and puts frame rates from `tests/bench.py` in the
run's summary.

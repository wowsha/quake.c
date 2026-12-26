# Porting quake.c

The engine in `src/` is plain C99 and uses only the C library. A port is one file
implementing `src/platform.h`, plus a `main()` that calls `quake_main()`.

Start from `platform/headless.c`, which runs with no window, sound or input:

    cc -std=c99 -O2 -Isrc src/*.c platform/headless.c -lm -o quake-headless
    ./quake-headless -basedir DIR -frames 100 -screenshot out.tga +map start

Then fill in, in this order:

1. `plat_set_video`, `plat_get_size`, `plat_present`: show a 32-bit image. The software
   renderer needs nothing else.
2. `plat_poll`, `plat_mouse_capture`: keys use lower-case ASCII and the `K_` names.
3. `plat_audio_*`: a queue of 16-bit stereo frames, filled from the main thread.
4. `plat_threads`, `plat_parallel`: optional; a plain loop is valid.
5. `plat_gl_proc`, `plat_gl_swap`: optional, for the OpenGL 2.1 renderer (build with
   `-DQUAKEC_GLES` for an OpenGL ES 3.0 context instead). `plat_metal_layer`: optional,
   for Metal. `plat_set_video` returns false for the kinds a port does not have. Another
   graphics API is a new backend for `src/gpu.h`.
6. `plat_update_asset` and the `plat_run_*` functions: only for ports with downloads on the
   releases page. Return NULL from `plat_update_asset` and the game never looks for updates.

Data is read byte by byte as little-endian, so big-endian machines need no changes to
loading.

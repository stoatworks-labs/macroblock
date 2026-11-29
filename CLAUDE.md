# macroblock

Chroma and luma subsampling as an FFGL effect for Resolume Arena/Avenue and an
OpenFX effect for Resolve/Nuke/Natron. C++/GLSL, CMake MODULE → universal
`.bundle` (macOS) + Windows `.dll`. Public MIT repo.

Read `AGENTS.md` before changing the lattice, the reduction, or the audio rules.

## Commands (CMake)
- Configure: `cmake -B build -DCMAKE_BUILD_TYPE=Release`
- Fast dev build: add `-DCMAKE_OSX_ARCHITECTURES=arm64`
- Build: `cmake --build build`
- Install to Resolume: `cmake --install build`
- Render a frame offline: `./build/mbtest --out /tmp/frame.png`
- List parameters: `./build/mbtest --list`
- Render footage: `ffmpeg ... -f rawvideo - | ./build/mbtest --pipe --size WxH --script cue.txt --spectrum s.txt | ffmpeg ...`
- A spectrum from a track: `python3 tools/spectrum.py track.wav --fps 60 -o s.txt`

## OpenFX build
Built by default; copy `build/Macroblock.ofx.bundle` to `/Library/OFX/Plugins`.
Disable with `-DBUILD_OFX=OFF`.

## Verify
- Everything: `tools/verify.sh`
- The lattice partitions the axis: `./build/mbtest --partition`
- A block carries its own box mean: `./build/mbtest --mean`
- Resolume and Resolve agree: `./build/mbtest --cpu`
- An instant drawn three times is an instant drawn once: `./build/mbtest --repeat`
- Grown buffers give the picture exact ones did: `./build/mbtest --buffers`
- No dead controls: `python3 tools/sweep.py`
- The demo has not drifted: `python3 demo/tools/check_shaders.py`
- Resolume's preset menu is current: `python3 tools/arena_presets_table.py --check`,
  then the kit's `build . --check` (verify.sh runs both; the second is skipped
  without the stoatworks-backend checkout)

## Presets in Resolume's own menu
From 0.1.5 the plugin writes twelve presets into
`Documents/Resolume Arena/Presets/Video Effects/SW Macroblock/` on first load in
Arena or Avenue: the ten rows of `source/Presets.h`, plus Chunky Pixels and
Broadcast Smear from `presets/arena-extra.json`.
- Change a row in `Presets.h` or an extra, then:
  1. `python3 tools/arena_presets_table.py` regenerates `presets/arena.json`
     from `source/Presets.h` plus `presets/arena-extra.json`.
  2. `python3 ~/Projects/infrastructure/stoatworks-backend/resolume-presets/arena_presets.py build .`
     writes `presets/arena/**.xml`, which CMake compiles in
     (`arena_presets_embed(macroblock_core … MB01)` in `CMakeLists.txt`).
  3. `tools/verify.sh` checks both are current.
- `source/ArenaPresets.{h,cpp}` and `cmake/ArenaPresets.cmake` are vendored from
  the kit: fix the master and re-run `resolume-presets/sync.sh`, never the copy.
  `installBundled` is called in the constructor; it never deletes and
  never overwrites a file it didn't write, and keeps its ledger in Application
  Support / %APPDATA%. `STOATWORKS_ARENA_PRESETS=off` stops it.
- `keep` in arena.json is the whole audio group, Show Grid, Mix and Arena's
  Opacity. The kit writes every control it isn't told to keep at its default,
  so anything the Preset control leaves alone must be in `KEEP` in the table
  script.
- A colon can't be in a file name: the ratio rows are filed as `4-2-0` and so
  on, and still set the Preset choice to `4:2:0`. The extras set it to Custom.
- In Arena 7.29 on macOS every one is listed and recalls exactly what arena.json
  asks for (`arena_presets.py check`). On Windows: in Arena 7.27.1 in a virtual machine with no graphics card, the CI build loads with all 31 controls as they should be, draws, and lists all twelve presets, each recalling exactly.

## Notes
- **The reduction is separable, and that is load-bearing.** Reduce X reads every
  source pixel exactly once; reduce Y finishes the column. Total work is O(W·H)
  at every block size, so the effect costs the same at 2 px and at whole-canvas
  and there is no quality control to offer. Gathering the block in one pass is
  the same total and puts eight million taps in one fragment.
- **`blockRange` must partition the axis.** Every pixel in exactly one cell, at
  any real block size. `mbtest --partition` is the only thing checking it.
- **A cell's end is `(cell+1)*size`, never `cell*size + size`.** Equal in
  arithmetic, not in float; the two disagree in the last bit and a pixel lands
  in two blocks.
- **`cells` is not `ceil(span/size)`** — that counts a trailing cell owning no
  pixel, which then steals one from its neighbour.
- **The block-size control is absolute below 64 px** and relative to the frame
  above it. That is what makes a format preset that format at every raster.
  Powers of two land on exact twelfths of the travel.
- **Row 0 is the BOTTOM** in `render::apply`, matching GL and OpenFX. The
  lattice is anchored there, so flipping it moves the runt block to the other
  edge and Resolume and Resolve stop agreeing.
- **The box mean is alpha-weighted**, over unpremultiplied colour. Averaging
  premultiplied colour darkens every block on a transparent edge.
- **The composite bypasses exactly** when neither lattice is active, so
  `--identity` is a bit-exact test rather than a tolerance.
- **`render::apply` is the OpenFX renderer**, not a test double. `--cpu`
  comparing it to the GPU is "the two shipping builds agree".
- **Audio runs before the lattice**, every frame. The other order costs a frame
  of latency between the hit and the blocks.
- **Resolume draws each instant several times** (preview, output, thumbnails)
  with the same SetTime. `Clock::Repeated()` flags a step under
  `kRepeatSeconds` (0.5 ms), at most `kMaxRepeats` (8) in a row; past that the
  clock is stuck and every draw counts as the shortest frame, so a host whose
  clock never moves still animates. On a repeat the analyser isn't called at
  all. Until 0.1.5 each repeat stepped every timer by 1/240 s.
- **No time passed is no step.** `coefficient( 0, tau )` returns 0, not 1. It
  used to return 1, which dropped every falling envelope to its target on a
  repeated draw.
- **Rows buffers and Blocky grids grow** (`PassBuffer::Reserve`, grow-only, to
  powers of two across) and are drawn into the corner. **Smooth's grids stay
  exactly sized** (`Ensure`): they are read bilinearly on normalised
  coordinates, and the same position rescaled into a larger texture is not the
  same bilinear weight to the bit. `mbtest --buffers` found it, and
  `SetExactBuffersForTest` keeps the old policy to measure against.
- `smooth` is a GLSL interpolation qualifier — the uniform is `Reconstruct`. The
  matrix uniform is `Space` for the same class of reason.
- `SetParamInfo` clamps a STANDARD default into 0..1 before `SetParamRange` can
  widen it; options are exempt.
- Override `SetTextParameter` to return FF_SUCCESS for the About block, or no
  host can instantiate the plugin at all.
- `macroblock_core` and `macroblock_dsp` are OBJECT libraries, and an OBJECT
  library's objects do **not** travel transitively through a second one — every
  final target names `macroblock_dsp` itself.
- macOS build must be universal. Verify with `lipo`, never the build log.
- Public repo. "Commit" = commit **and** push.

## Diagnostics

`source/Diag.{h,cpp}` — log file only, no crash handler (this runs inside
Resolume), no bundle command. It exists for the one failure that actually
happens: a shader that will not compile, which otherwise looks like "the effect
does nothing" with no message anywhere. `~/Library/Logs/macroblock/`.

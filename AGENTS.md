# macroblock — orientation for another LLM (or a newcomer)

Chroma subsampling at any level, as an FFGL effect for Resolume and an OpenFX
effect for Resolve.

`CLAUDE.md` is the command reference. This file is the *why*.

---

## The one idea

**This is a sampling lattice, not a mosaic filter.**

Everything on the screen is the consequence of one decision: the picture is
split into a channel that carries detail and two that carry colour, the colour
channels are sampled on a coarser grid than the picture, and the picture is put
back together from what survived. That is what 4:2:0 is. This plugin makes the
grid arbitrary — from the two-pixel pair a codec uses up to the entire canvas —
and then does the same thing to luma on a second, independent grid, which no
sampling format has ever offered.

If you are ever tempted to draw a block, stop. A block is not drawn; it is what
you see when a colour is only sampled once per block. The distinction is not
pedantry, and two things follow from it that a mosaic filter does not get:

- **Luma detail survives completely.** Subsample chroma to a single value for
  the whole frame and every edge, every line pair, every bit of texture is still
  exactly where it was. A mosaic destroys detail; this does not touch it. The
  Fine detail clip on the demo page is the one-click demonstration.
- **The artefacts land in the right places.** A saturated red against blue gets a
  column of mixed blocks at the seam because the sampling grid straddles it, and
  that is the artefact real video has. Nothing draws it.

The rule is made arithmetic in one place, and it is load-bearing:
`sampling::blockRange` must **partition** the axis. Every source pixel belongs to
exactly one cell, none is counted twice and none is missed, for any real block
size including all the ones that do not divide the frame. Everything else is a
consequence of that being true.

---

## The shape of it

```
ProcessOpenGL:
  1 clock.Update( hostTime )        ms/seconds auto-detect; dt clamped;
                                    a repeated instant flagged, not clamped
  2 analyser.Update( fft, dt )      64 bins -> per-band envelope, onset, gate
                                    (not called at all on a repeated instant)
  3 controls::settings( ... )       0..1 -> a lattice, modulated by 2
  4 sampling::grid( ... )           block sizes and cell counts, per component
  5 reduce X   source -> (cells x height)   every pixel read ONCE
  6 reduce Y   that   -> (cells x cells)
  7 (5 and 6 again for luma, unless the two lattices are identical)
  8 composite  source + grids -> the host's framebuffer
```

Steps 5–7 are skipped whenever the corresponding lattice is inactive, which for
luma is the default.

### Why the reduction is separable

A box mean over a B×B block is separable, and here that is not a micro-
optimisation — it is the difference between the effect being usable and not.

Gathering the block in one pass costs B² taps per output texel. The output grid
shrinks as B grows, so the frame's **total** is W·H taps either way; but the
*worst fragment* does B² of them, and at a block covering a 4K frame that is
eight million taps in one invocation. Separated, the frame's total is still W·H
— every source pixel is read exactly once in reduce X — and no fragment does
more than B.

The consequence worth remembering: **this effect costs the same at every block
size.** A two-pixel chroma block and a whole-canvas one read the frame the same
number of times. There is no quality control to offer and no reason to want one.

### Directories

- `source/Sampling.{h,cpp}` — the colour matrices and the lattice. The one place
  either is defined.
- `source/Render.{h,cpp}` — the whole effect on the CPU. **This is the OpenFX
  renderer**, not a test double; see below.
- `source/shaders/` — the GPU. `Convert.cpp` mirrors Sampling.cpp in GLSL and
  says so in both directions.
- `source/Audio.{h,cpp}` — spectrum in, one number per band out. No GL, no FFGL.

---

## Traps

Ordered by how much time they will cost you.

### `blockRange` is the whole interface — read `Sampling.h` first

Two bugs lived in eight lines of it, and `mbtest --partition` found both:

**A cell's end must be `(cell + 1) * size`, never `cell * size + size`.** They
are the same number in arithmetic and not in float. This cell's end and the next
cell's start have to be the *same expression* or they disagree in the last bit —
at a block size of 10.1 that happens somewhere around cell 15 — and one pixel
lands in two blocks. The symptom is a single column that is subtly the wrong
colour on some block sizes and not others.

**`cells` is not `ceil(span / size)`.** That counts a trailing cell containing no
pixel centre at all whenever the size very nearly covers the frame: 64 pixels in
blocks of 63.9 gives two cells, of which the second is empty. An empty cell has
to get its value from somewhere, so the clamp makes it steal the last pixel from
its neighbour. `sampling::cells` counts the cells that own a pixel instead, which
is the same inequality `blockRange` resolves.

### The block-size control is deliberately in two segments

It is absolute in pixels below 64 of them and relative to the frame above. That
looks like an odd compromise and it is the only mapping that gets both of the
things that have to be true:

- **a format preset is that format at every raster.** A single geometric run
  from one pixel to the whole canvas — the obvious mapping, and what this had
  first — makes "four pixels" four pixels only at the raster it was measured at:
  three at 192 wide, five at 4K. `mbtest --presets` found it by rendering 4:1:1
  and 4:1:0 identically on a small frame, which is what happens when both have
  collapsed onto the same size.
- **the end of the travel is the whole canvas at every raster**, which is the
  headline and cannot be a nominal number.

The kink where the two meet is at the point where the control stops being about
a sampling format and starts being about a mosaic. It is not worth hiding.

Powers of two land on exact twelfths of the travel. That is what makes
`Presets.h` readable, and it is why the preset table is written as `2.0f / 12.0f`
rather than as a decimal.

### Row 0 is the BOTTOM, and that is not arbitrary

`render::apply` takes premultiplied float RGBA with **row 0 at the bottom**,
which is what GL and OpenFX both already are. The lattice is anchored at row 0,
so a block size that does not divide the frame leaves its runt block at
whichever edge row 0 is.

Anchor the CPU render at the top instead and the runt lands at the opposite edge
from the GPU's. `mbtest --cpu` then fails at every non-dividing size, and — much
worse — the same preset lands differently in Resolume and in Resolve.

### `render::apply` is a shipping renderer, not a model of one

It is what the OpenFX plugin renders with. That is why it follows the GPU chain
pass for pass, including the parts that only exist because of how a GPU works:
the same two-stage reduction, means carried with their mean weight rather than
sums, the same partition.

Writing it the obvious way — one loop, gather the block, divide — is perfectly
correct arithmetic and would make `--cpu` useless, because the two would then
differ in the last bits everywhere and the tolerance needed to pass would be
wide enough to hide a real fault.

Means and not sums, specifically: the vertical pass would otherwise be summing
numbers already as large as the frame is tall, and at 4K that is fifteen million
in a 16-bit float whose ceiling is 65504.

### The box mean is alpha-weighted, over unpremultiplied colour

An encoder never sees alpha, so what belongs in the average is the
unpremultiplied colour — weighted by alpha, so a transparent pixel contributes
its area and not its colour, which after unpremultiplying is whatever was in the
buffer.

Average the premultiplied colour instead and every block touching a transparent
edge darkens towards black, which reads as a shadow the plugin invented.
`mbtest --alpha` measures exactly that.

### The exact bypass is what makes `--identity` a real test

When neither lattice is active the composite returns the host's own texel
untouched rather than converting to Y'CbCr and back. Not an optimisation: the
round trip is a matrix and its inverse in float and lands within about 1e-7 of
where it started, and "within 1e-7" is not the same claim as "this effect at
zero is a no-op".

A tolerance wide enough to absorb a matrix round trip is wide enough to hide a
typo in the matrix.

### The audio side cannot be measured from a picture, mostly

`sweep.py` needs `--tone`, which pushes a synthetic spectrum in through the same
call the host makes and drives the clock from a frame counter. Without it all
nine audio controls read dead and the test is right to say so.

Two things about that stimulus are load-bearing and neither is obvious:

- **The three bands must not do the same thing.** Each band is normalised
  against its own recent peak, so a spectrum whose bands rise and fall together
  produces three identical modulation values and the Band dropdowns read dead.
- **The threshold is adaptive**, a multiple of the band's own running flux. A
  train of identical clicks in silence drags the reference down with it and
  fires at every setting, so Sensitivity reads dead. Only a stimulus that is
  always doing something gives the multiplier anything to decide.

And one that is a property of the effect rather than of the test: **Sensitivity
in Step mode cannot be seen in a rendered frame at all.** The latched value is a
running maximum, so as long as the loudest hits fire at every threshold — they
do — changing the threshold only decides whether the quiet ones also fire, and
the maximum is the same either way. `sweep.py` sweeps it in Gate mode;
`mbtest --audio` counts onsets, which is the only place that job is measured.

### Resolume draws the same instant several times

It draws each frame for its preview, its output and its thumbnails, calling
SetTime with the **same** time before every one (measured in Arena 7.29).
Anything that steps per call rather than per unit of time runs fast there, and
faster the more places the layer is on screen. Until 0.1.5 the clock clamped a
zero step up to its shortest frame, so every repeat moved every envelope, the
peak, Step's hold and the onset refractory timer on by 1/240 s.

The fix is in two places, and both are needed:

- **`Clock::Repeated()`** reports a step under `kRepeatSeconds` (0.5 ms) instead
  of clamping it, and `ProcessOpenGL` doesn't call the analyser on one. The
  lattice is built from what the instant's first draw measured.
- **A step with no time in it applies no coefficient.** `coefficient( 0, tau )`
  used to return 1, the same as a time constant of zero, so a zero-length frame
  dropped every falling envelope, the peak and a latched Step value straight to
  their targets. It returns 0 now, and the zero test comes first so a Hold of
  zero still lasts its frame when the frame is drawn twice.

The other half of the rule: a clock that **never** moves is stuck, not
repeating. After `kMaxRepeats` (8) repeats in a row every draw counts as the
shortest frame again, so a host without a working clock still animates.
`mbtest --repeat` checks both halves, on a stimulus built so each timer has
something to get wrong; 16 of its 24 frames differed on the old code.

### Bilinear filtering is not bit-stable across texture sizes

With audio driving the block size the lattice changes nearly every frame, and
until 0.1.5 every change destroyed and recreated two to four framebuffers. The
rows buffers, and the grids under Blocky, now grow (`PassBuffer::Reserve`,
grow-only) and the passes draw into the corner of the larger buffer. That is
safe because only `texelFetch` reads them, by integer texel against the
lattice's own size, so nothing outside the lattice is ever read or needs
clearing.

**Smooth's grids can't do that, and stay exactly sized** (`Ensure`). They are
the one buffer read through the sampler, bilinearly, on normalised coordinates,
and the same coordinate rescaled into a larger texture does not reach the
filter as the same sub-texel position. On Apple silicon, even with a
power-of-two buffer (so the rescale is exact in float), the edge texel copied
outwards and the coordinate marked precise, four Smooth lattices in five came
out with a few dozen pixels a bilinear weight step away from the exactly-sized
render. Not visible, but not the same picture, and an in-shader bilinear would
be a different picture everywhere. The rows buffers are the large ones (cells
across by the whole frame height), and they grow under Smooth too.

`mbtest --buffers` is what found it: 536 lattices against an exactly-sized
render (the old policy, kept behind `SetExactBuffersForTest`), 0 differ, and an
audio-driven run with the allocations down at least tenfold (Blocky: 394 to 6
over 300 frames).

### GLSL reserved words

`smooth` is an interpolation qualifier, so the reconstruction uniform is
`Reconstruct`. `matrix` is close enough to the sort of word that turns out to be
reserved on somebody's driver, so the colour space uniform is `Space`. Shader
errors surface only at **runtime**, as "the effect does nothing", with a line
number in a file that does not exist.

The GLSL literals are also copied verbatim into a JS template literal by the
demo, so **no backtick and no `${` may appear in them** — including in comments.
`demo/tools/check_shaders.py` says so if one does.

### The SDK's traps, all still live

- `ffglex::ScopedFBOBinding` restores the framebuffer and **not** the viewport.
- Every `ffglex::Scoped*` binding **clears to 0** rather than restoring, so
  allocating an FBO silently unbinds your input texture. Every `Ensure()` is
  called before anything is bound, and `PassBuffer::Ensure` also saves and
  restores `GL_TEXTURE_BINDING_2D` so that stops being a thing an edit can undo
  by moving one line.
- `FFGLScopedFBOBinding.h` is not in the umbrella header.
- `SetParamInfo` clamps a default into 0..1 *before* `SetParamRange` can widen
  it — but only for `FF_TYPE_STANDARD`.
- A display-only TEXT parameter **without** a `SetTextParameter` override makes
  `FF_INSTANTIATE_GL` fail for the whole plugin. The About block is exactly
  that.
- `macroblock_core` is an **OBJECT** library, because `CFFGLPluginInfo`
  registers itself from a file-scope constructor nothing references by name.
- An OBJECT library's objects do **not** travel transitively through a second
  OBJECT library. `macroblock_dsp` is named again on every final target, and
  leaving it off gives a pile of undefined symbols at the last step of an
  otherwise clean build.

### The demo's parameters come through accessors, not properties

`params` in the kit's `render()` is a `Params` instance. Reading
`params.chromaH` off it gives `undefined`, which propagates as NaN into every
block size, makes every lattice inactive, and renders the input untouched with
no error anywhere on the page. It looks exactly like an effect that is switched
off. Use `params.get(id)` and `params.option(id)`.

---

## Relationship to the siblings it sounds like

| sibling | what it is | why this is not it |
|---|---|---|
| **old-cathode** | an analogue television signal path — composite encode, damage, decode | old-cathode's chroma damage is a *consequence* of a subcarrier: bandwidth, cross-colour, dot crawl. This is a **sampling lattice**, which is the digital answer to the same problem and produces blocks rather than smears |
| **regauss** | convergence and geometry errors on a shadow-mask tube | that is a misregistration of three beams. This does not move anything; it reduces how often colour is measured |
| **asciify** | replaces blocks of the picture with glyphs | asciify's blocks are a *rendering* grid, and it destroys the detail inside them. Here the detail is untouched and only the colour is on a grid |

---

## Checking your work

`tools/mbtest` drives the real plugin class through the real FFGL sequence in a
headless CGL 4.1 core context. Time comes from a frame counter, so every run is
deterministic.

| flag | what it proves | what it cannot |
|---|---|---|
| `--partition` | the lattice partitions the axis at 154 size and span combinations. **The test everything else assumes.** | anything about colour |
| `--matrix` | every space's matrix and its inverse are an identity | that the GLSL copy matches — read the `//= mirrored` marks |
| `--mean` | a block's value is the box mean of that block, computed a third way | that the block is in the right place |
| `--cpu` | Resolume and Resolve render the same picture | that both are not wrong the same way |
| `--identity` | the effect at zero is **bit-identical** to its input | that the input really is premultiplied |
| `--constant` | a flat colour survives every lattice and both reconstructions | — |
| `--alpha` | the mean is alpha-weighted, and alpha itself is untouched | — |
| `--full` | the end stop is one chroma value for the whole canvas, and it is the frame's own mean | — |
| `--audio` | silence stays silent, bands are separate, Step latches, Gate snaps, Sensitivity moves the threshold | that any of it feels musical |
| `--presets` | every preset is alive, distinct, and lands on the same block size at 720p, 1080p, 1440p and 4K | that any of them looks good |
| `--repeat` | an instant drawn three times leaves the analyser, the lattice and the picture where one draw does, and a clock that never moves still animates | how many times Resolume really draws on a given machine |
| `--buffers` | grown buffers give the same picture, to the bit, as exactly sized ones across 536 lattices, with the allocations down at least tenfold | that the GPU in Arena filters the way this one does |
| `tools/sweep.py` | every parameter changes the output | that it changes it *correctly* |
| `demo/tools/check_shaders.py` | the demo runs the plugin's own GLSL | that the demo's *ported* arithmetic still agrees |
| `tools/arena_presets_table.py --check`, kit `build . --check` | Resolume's preset menu matches `Presets.h`, and the compiled-in XML matches that | that Arena recalls them (that is `arena_presets.py check`, run against a live Arena) |

`mbtest --pipe` is not a test — it is how footage is rendered. Frames in as raw
RGBA on stdin, out on stdout, with `--script` for a cue sheet of parameter moves
and `--spectrum` for a per-frame spectrum from `tools/spectrum.py`.

`--spectrum` is worth knowing about even if no video is ever cut. It pushes a
real analysis of real music in through `SetParamElementValue`, which is the
identical call the host makes, so it is the only way short of Arena to watch the
audio path do its job. Keying the block size in the cue sheet to land on the
beats would look the same in the finished video and would demonstrate nothing.

`sweep.py` is the only thing that catches a mistyped uniform name, since
`glGetUniformLocation` returns -1 and `glUniform(-1)` is a documented no-op — so
a control can be stone dead while everything compiles, links, loads and renders.

---

## Resolume's own preset menu, from 0.1.5

The plugin carries twelve Arena-native presets and writes them into
`Documents/Resolume Arena/Presets/Video Effects/SW Macroblock/` (Avenue's own
folder in Avenue) on first load: the ten rows of `source/Presets.h`, plus two
the Preset control doesn't have, from `presets/arena-extra.json`.

```
source/Presets.h  +  presets/arena-extra.json
        │  tools/arena_presets_table.py
        ▼
presets/arena.json
        │  arena_presets.py build .   (stoatworks-backend/resolume-presets)
        ▼
presets/arena/Video Effects/SW Macroblock/*.xml
        │  arena_presets_embed(macroblock_core … MB01)   CMakeLists.txt
        ▼
compiled in; installBundled( &macroblock::diag::info ) in the constructor
```

`tools/verify.sh` checks both arrows are current. The kit lives outside this
repo, so a machine without the stoatworks-backend checkout skips the XML half.
`source/ArenaPresets.{h,cpp}` and `cmake/ArenaPresets.cmake` are vendored: fix
the master and re-run `resolume-presets/sync.sh`.

The installer runs once per process and only in Arena or Avenue. It keeps a
ledger (key MB01) in Application Support / %APPDATA%, never deletes, and never
overwrites a file it didn't write or one the user has edited since.
`STOATWORKS_ARENA_PRESETS=off` stops it writing anything.

Traps:

- **`keep` is what a preset must not reset.** The kit writes every control it
  isn't told to keep at its default. `KEEP` in the table script is the whole
  audio group (Audio, Audio Mode, both amounts and bands, Attack, Release,
  Sensitivity, Hold), Show Grid and Mix, plus Arena's own Opacity, which Arena
  adds to every effect. Picking 4:2:0 is a statement about the lattice, not
  about whether the effect is listening.
- **A colon can't be in a file name**, and Arena lists a preset by its file
  name. The ratio rows are filed as `4-2-2`, `4-2-0`, `4-1-1 (DV)` and
  `4-1-0 (Video CD)`; the Preset choice they set keeps the colon, since that is
  the plugin's own option name. The kit drops commas and refuses colons.
- **Choices are written by option name.** The table looks the row's number up
  in `presets/arena-schema.json`'s `values`, never as a position in the list, so
  reordering a list can't shift a preset onto the wrong option. The schema is
  harvested from Arena itself.
- **The extras don't set Preset**, so it is written at its default, Custom.
  That is right: they aren't in the Preset control's table.
- **The installer never removes a preset you drop.** Remove a row and its file
  stays on every machine that already has it.

What the host has checked: in Arena 7.29 on macOS every one of the twelve is
listed in the preset menu and recalls exactly the values `presets/arena.json`
asks for (`arena_presets.py check`). That check sets values and reads them
back over REST; it never looks at the picture. On Windows: in Arena 7.27.1 in a virtual machine with no graphics card, the CI build loads with all 31 controls as they should be, draws, and lists all twelve presets, each recalling exactly.

---

## What is genuinely verified, and what is assumed

**Verified**, by `tools/verify.sh` on one M4 Max:

- Every invariant in the table above.
- The macOS bundles are universal (checked with `lipo`, not the build log) and
  export `plugMain` / `OfxGetPlugin`, with the registration surviving the link.
- The demo page runs the plugin's shaders character for character.
- Resolume's preset menu matches `Presets.h`, and the compiled-in XML matches
  that (when the stoatworks-backend checkout is there).

**Verified in the host:** v0.1.5 has been loaded in Arena 7.29 on macOS, and
every preset in Resolume's own menu is listed and recalls exactly the values
`presets/arena.json` asks for (`arena_presets.py check`). The controls and
their dropdown options are as Arena lists them: `presets/arena-schema.json` is
harvested from it. That check sets values and reads them back; it never looks
at the picture. v0.1.5 on Windows: in Arena 7.27.1 in a virtual machine with no graphics card, the CI build loads with all 31 controls as they should be, draws, and lists all twelve presets, each recalling exactly.

**Assumed, and not yet checked:**

- **Nobody has looked at its picture in Resolume.** The parameter groups, what
  Arena's FFT buffer carries and Arena's real texture sizes are unconfirmed.
  The repeat-draw and buffer fixes are proved in `mbtest`, not in Arena.
- **The audio side has been driven by real music, but not by Resolume's
  spectrum.** `tools/spectrum.py` analyses an audio file and `mbtest --pipe
  --spectrum` pushes the result in through `SetParamElementValue` — the same
  call the host makes — so the analyser, the onset detector and the envelopes
  have all been exercised on real audio, and the lattice demonstrably collapses
  on a kick and recovers between them.

  What that does **not** settle is the mapping. `Audio.cpp` splits the bands by
  bin *index*, and nothing here knows what Resolume's 64 bins mean in hertz;
  `spectrum.py` had to assume one (linear to about 2.7 kHz, which is what a
  1024-point FFT at 44.1 kHz gives) and says so at length. If Arena's mapping
  differs, Low/Mid/High will pick different content there than they do here and
  the fix is the ranges in `Audio.cpp`. **That is now the single biggest open
  question in the repo**, and it is a much smaller one than "does any of this
  work".
- **Never opened in an OpenFX host.** Resolve, Nuke and Natron have all not seen
  it. The renderer is verified against the GPU pixel for pixel, so what is
  unknown is the glue: the parameter definitions, the preset handling, and
  whether a host hands over the premultiplication state this expects.
- **Whether the input is genuinely premultiplied.** The chain divides alpha out
  on the way in, and opaque footage looks right either way.
- The Windows build: no earlier release was run, and v0.1.5 on Windows:
  in Arena 7.27.1 in a virtual machine with no graphics card, the CI build loads with all 31 controls as they should be, draws, and lists all twelve presets, each recalling exactly.
- No performance figure comes from anything but reasoning about tap counts.

---

## Things deliberately not done

Bit-depth reduction on the chroma channels — banding is an amplitude artefact
and this is a spatial one, and the two want separate controls to be legible. A
studio-range clip, which does nothing to content that was already legal. A real
MPEG-2 upsampling FIR rather than bilinear. Per-channel independent lattices
(three grids, and nobody could say what they were looking at). A microphone-
driven demo page, which would need the analyser ported to JS with nothing
checking the port.

---

## Conventions

Tabs. British spelling in prose. Comments explain *why*, and especially what
goes wrong — a comment that restates the code earns nothing. Public MIT repo:
"commit" means commit **and** push.

## Notes

`docs/NOTES.md` carries this repo's working notes — current status, decisions
already made, and the traps that have actually bitten. Read it before changing
anything non-obvious. Cross-cutting fleet knowledge lives in
[fleet-notes](https://github.com/stoatworks-labs/fleet-notes).

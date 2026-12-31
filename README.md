# BloodDraw

A hand-drawn whiteboard in the style of Excalidraw. It is one native program, written in
[Blood](https://github.com/anomalyco/blood) 0.0.28. It reads and writes `.excalidraw` files.

![BloodDraw](assets/screenshot.png)

## Install

macOS 15 or later on Apple Silicon, and Linux on x64 or ARM64:

```sh
curl -fsSL https://raw.githubusercontent.com/capybara-brain346/blood-excalidraw/main/install.sh | sh
```

Windows 10 or 11, in PowerShell:

```powershell
irm https://raw.githubusercontent.com/capybara-brain346/blood-excalidraw/main/install.ps1 | iex
```

Run the command again to update. Each file is checked against `SHA256SUMS.txt` before it is installed.
You can also download the files from the
[releases page](https://github.com/capybara-brain346/blood-excalidraw/releases/latest):

| System | File | Needs |
|---|---|---|
| macOS, Apple Silicon | `blooddraw-macos-arm64.tar.gz` | macOS 15 |
| Linux x64 | `blooddraw-linux-x64.tar.gz` | glibc 2.34 (Ubuntu 22.04), a Vulkan driver |
| Linux ARM64 | `blooddraw-linux-arm64.tar.gz` | glibc 2.34 (Ubuntu 22.04), a Vulkan driver |
| Windows x64 | `blooddraw-windows-x64.zip` | Windows 10 or 11, Direct3D 12 |

The programs are not signed by Apple or Microsoft. The install commands do not cause a warning on a
Mac, but a file that you download with a browser does.

To remove it: `install.sh --uninstall`, or set `$env:BLOODDRAW_UNINSTALL = '1'` before the PowerShell
command. Drawings stay.

## Build and run on a Mac

You need macOS 15 or later on Apple Silicon, and Xcode Command Line Tools 16.3 or later.

```sh
xcode-select --install                               # skip this if you have the tools
curl -fsSL https://blood-lang.org/install.sh | sh    # installs Blood
cd blood-excalidraw
blood build blooddraw.main -o blooddraw
./blooddraw                                          # a new drawing
cp tests/fixtures/neural-search-qa.excalidraw sample.excalidraw    # it saves itself, so use a copy
./blooddraw sample.excalidraw
```

The program finds its fonts in `assets/fonts` beside the program or in the current folder. To keep
them in another place, set `BLOODDRAW_FONTS`.

```sh
blooddraw FILE --export OUT.svg          # or OUT.png; add --dark or --no-background
blooddraw --bench 10000                  # a scripted camera tour with frame times
blooddraw --bench 10000 --crowded        # the same with all the shapes on the screen at once
blood test .                             # all tests; the picture tests use the GPU
```

On Linux you also need the packages that `ui` lists: Clang 19, `wgpu-native` 29 and a Vulkan driver.
Linux has no file panels here: Save writes to the current folder. Give the file to open on the
command line.

## Keys

Use Ctrl in place of Cmd on Linux.

| Key | Action |
|---|---|
| `1` or `V` | Select. Drag on empty page to select an area |
| `2` `3` `4` or `R` `D` `O` | Rectangle, diamond, ellipse. Shift keeps the sides equal |
| `5` or `A` | Arrow. It attaches to a shape when an end is near it |
| `6` or `L` | Line. Click for each point, then Enter or Esc |
| `7` or `P` | Pencil |
| `8` or `T` | Text. Double-click a shape to write in it |
| `H`, or hold Space | Move the page |
| `Q` | Keep the tool after each shape |
| Cmd+scroll, Cmd+`+` `-` `0` | Zoom, 10% to 1000%. `Shift+1` shows all |
| Cmd+Z, Cmd+Shift+Z | Undo, redo |
| Cmd+C, X, V, D | Copy, cut, paste, duplicate |
| Cmd+G, Cmd+Shift+G | Group, ungroup |
| Cmd+`]` `[` | Forward, backward. Shift goes to the front or the back |
| Cmd+N, O, S, Shift+S | New, open, save, save as |
| Cmd+E, Cmd+Shift+E | Export SVG, export PNG. With a selection, only the selection |
| Cmd+`.` | Dark or light page. `--light` starts with the light one |
| Cmd+P | Frame times |

## Saving

A drawing with a name saves itself two seconds after the last change, and when the program closes.
A drawing without a name goes to `~/.blooddraw/draft.excalidraw` and opens again at the next start.
An older draft is never written over: it becomes `older-draft.excalidraw` beside it. The program
keeps the fields of a file that it does not know.

## The look

The design follows [blood-lang.org](https://blood-lang.org/): an ink-black page, bone and gray text in
the site's own typeface (OpenMono), thin lines and flat square panels. Red is rare. It marks the tool
in use, a chosen setting, unsaved work, the opacity, and it is the color of the default ink.

Where there is blood, it is a lit liquid. A fragment shader works it out for each pixel on the GPU:

```
 shape, time, light          height of        slope
 (one 64-byte      --> GPU:  the liquid  -->  (normal)  --+--> absorption: deep is dark, thin is red
  instance)                                               +--> glow on the side away from the light
                                                          +--> Fresnel reflection of a dark room
                                                          '--------------> pixel
```

- A film spreads from the middle when you choose a tool, and settles.
- Red ink is wet when you let go, and dries in about three seconds. It keeps some of its shine.
- The light on the controls leans with the pointer.
- At rest, the blood asks for no new frames.
- Ink in any other color is flat. So is red ink in an SVG file, which has no shaders. PNG has the light.
- The file keeps the true colors, so Excalidraw shows them on its own page.

Blood's `ui` package has no way to add a shader. `vendor/ui` is a copy of it from v0.0.28 with
these changes, each marked "BloodDraw" in the code:

- The stroke shader has four more kinds.
- A canvas with 256 strokes or more takes one draw band, not a search for each stroke.
- On the Mac, a stroke is drawn in a tight box along its length, and the letter cache starts over before
  it is full.
- The precompiled Mac shaders are gone. They did not match the changed source, so nothing used them.

`vendor/ui/blood.shader` is the source, and
`tools/shader.py` writes it into the Vulkan, Metal and Direct3D files. The tests, the examples and the
Android, web and terminal parts are left out of the copy.

## How it works

```
 mouse, keys                                              .excalidraw file
      |                                                          ^
      | ui.InputEvent                                            | JSON text
      v                                                          v
+------------+  Msg   +-------------+  edits   +----------+   +-------+
| app/window | -----> | core/editor | -------> | core/doc |<->| codec |
+------------+        +-------------+          +----------+   +-------+
                                                    | elements + boxes
                                                    v
                      +--------------+  layers  +------------+
     GPU  <---------- |  app/paint   | <------- | core/scene |
        strokes, tris +--------------+          +------------+
                                                    ^ strokes, cached by element revision
                                                    |
                                      +----------------------------+
                                      | core/rough, core/geometry  |
                                      +----------------------------+
```

- `core/` has no files, clock, window or FFI. All tests of the editor run there without a screen.
- `core/rough.blood` is a port of Rough.js. Its output equals the original to 1e-6 for the same seed,
  so a shape does not shimmer, and a file looks the same here and in Excalidraw.
- Pan, zoom and move never build strokes again. They only change the camera or an offset.
- The GPU paints all fills, then all strokes, then all text. `core/scene.blood` puts shapes that
  overlap on different layers, so the z-order stays correct with few draw calls.
- Shapes under 8 points are one line. Shapes under 40 points lose the second pen pass, and pieces of
  them that make a straight line are drawn as one.
- `app/wet.blood` fills the instances of the blood shader and keeps the time of its motion.
- `app/glyphs.blood` cuts letters into triangles for turned text, because the `ui` package turns
  text only on Android.

## Make a release

There is no CI. Build the files, then publish them:

```sh
sudo tools/release/setup.sh                 # once, on x86-64 Ubuntu 24.04
tools/release/build.sh linux-x64            # also linux-arm64 and windows-x64
tools/release/build.sh macos-arm64          # on a Mac; copy the file into dist/
tools/release/publish.sh                    # tags the version in app/main.blood and uploads dist/
```

## Known limits

- **Pinch does not zoom.** The Mac window code in Blood's `ui` package does not report the pinch
  gesture. Use Cmd+scroll.
- Images, frames and embeds show as a crossed box. The file keeps them.
- Elements that Excalidraw marks as deleted are not kept in the saved file.
- Text from an input method shows only after you confirm it.
- See-through shapes are darker where their two pen passes cross.
- Letters that a font file does not have show as an empty box when the text is turned.

## Credits

Rough.js (MIT) and perfect-freehand (MIT) are the sources of the two ported algorithms. Fonts:
Excalifont and Nunito (SIL Open Font License 1.1), Comic Shanns (MIT). The sources and licences of
the sample drawings are in `tests/fixtures/SOURCES.md`.

# BloodDraw

A hand-drawn whiteboard in the style of Excalidraw. It is one native program, written in
[Blood](https://github.com/anomalyco/blood) 0.0.28. It reads and writes `.excalidraw` files.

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
| Cmd+`.` | Dark or light |
| Cmd+P | Frame times |

## Saving

A drawing with a name saves itself two seconds after the last change, and when the program closes.
A drawing without a name goes to `~/.blooddraw/draft.excalidraw` and opens again at the next start.
An older draft is never written over: it becomes `older-draft.excalidraw` beside it. The program
keeps the fields of a file that it does not know.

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
- Shapes under 8 points are one line. Shapes under 40 points lose the second pen pass.
- `app/glyphs.blood` cuts letters into triangles for turned text, because the `ui` package turns
  text only on Android.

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

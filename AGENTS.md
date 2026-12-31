# BloodDraw

A native whiteboard in the style of Excalidraw, written in Blood 0.0.28. Read `README.md` for the architecture, keys and known limits.

- Build: `blood build blooddraw.main -o blooddraw`
- Test: `blood test .` (the picture tests use the GPU)
- Frame times: `blooddraw --bench 10000`
- The program saves to the file it opens. Never open a file in `tests/fixtures/` directly: use a copy.
- `core/` has no files, clock, window or FFI. Put those in `app/`.
- `core/rough.blood` must give the same output as Rough.js to 1e-6 for the same seed.
- Pan, zoom and move must not build strokes again.

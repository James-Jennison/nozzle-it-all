# Description

Adds **AI auto-paint**, an object right-click action that suggests which filament each part of a model's surface should be painted with, for multi-filament printers.

How it works:
1. The object's surface is split into numbered segments (region growing on face normals, small regions merged, at most 32).
2. Six rendered views (front, back, left, right, top, isometric) are drawn with each segment tinted and numbered.
3. The user sees **exactly these images** in a dialog. Nothing is sent until they press the send button.
4. An AI model gets the images, a text description of every segment (size, position, facing) and the filament list (colour and type), and answers with a segment → filament map.
5. The suggestion fills one dropdown per segment. The user can change any of them, then applies it as a single undoable paint step (`mmu_segmentation_facets`).

Providers (neither is required for anything else in Orca):
- **Command**: any program that reads the prompt on stdin and prints the answer. The default is Claude Code in print mode, which uses the user's own Claude login. Images are written to a temp folder and listed in the prompt.
- **OpenAI-compatible endpoint**: base URL, model and optional API key (kept in the system keychain only if the user asks). Works with OpenAI, Ollama, LM Studio, vLLM, OpenRouter and similar.

Privacy: the feature does nothing in the background. It is only reached from the object menu, and images leave the machine only when the user presses send, to the provider they chose.

Limits: works on one object at a time (multi-part objects are handled together); asks before replacing existing colour painting; needs at least two filaments.

# Screenshots/Recordings/Graphs

<!-- attach: the dialog with the six views; the painted locomotive in the 3D view and in the slice preview -->

# Tests

- 8 new unit test cases in `tests/libslic3r/test_semantic_paint.cpp` (segmentation of a cube into 6 segments, rendering and PNG encoding, base64, colour names, prompt building, command and OpenAI request/reply handling, assignment parsing).
- Built from current `main` (fd28f6c189) on Linux; full `libslic3r_tests` pass (1467 cases).
- Run end to end in the GUI (Linux, Xvfb): object menu entry, preview dialog, both providers, per-segment edit, apply, then slice and export. A painted four-filament model sliced with all four filaments in the G-code.
- Not tested: Windows, macOS, and any real hosted or local model other than Claude Code. The OpenAI-compatible path was tested against a stub server that checks the request shape.

# AI assistance

This change was written with the help of Claude (Anthropic); the author reviewed and tested it.

# NIA's look

How every window Nozzle It All (NIA) adds to the app is laid out. Orca's own windows keep Orca's look; this guide is
for NIA's windows and panels. The values come from the Compose app's design tokens (`design/tokens/nozzle.tokens.json`
in the NIA repository), which Desktop, Android and the web share; the colours are in `src/slic3r/GUI/NIATheme.hpp`.
The pieces are in `src/slic3r/GUI/NIALook.hpp`, so a window gets this look by using them, not by setting colours,
fonts and margins of its own. Words follow `docs/nia-voice.md`.

## One thing first

- A window opens with one short sentence of what it is for. How it works, what is sent and what is not counted go in
  a note under it, in the muted colour, or next to the control they are about. No paragraph at the top.
- What the person came for is the largest thing in the window: the figures of a comparison, the answer of an AI
  service, the list of prints. Everything else is smaller or muted.

## Group with cards

- Things that belong together sit in one card: a raised surface with a hairline edge and rounded corners
  (`NIALook::card`). A card has a short heading when the window has more than one.
- Cards separate by tone and a hairline, not by shadows or boxes inside boxes. No card inside a card.
- A comparison is a row of cards, one per thing compared, side by side (`NIALook::CardRow`); never a spreadsheet of
  labels and cells. When the cards do not fit, the row scrolls sideways and the window stays on the screen.

## Figures

- A key figure has its name above it, small and muted, the figure large, and at most one line under it
  (`NIALook::figure`): "Print time", "3h 19m 26s", "36 min shorter".
- Better and worse are said in words and shown in colour: the ready colour for better, the heat colour for worse.
  Colour is never the only signal.
- The best of a comparison carries a chip: "Fastest", "Cheapest", "Least material" (`NIALook::chip`).
- A figure nobody has is not shown: no row of "Not reported", no "0.00 g" for a filament that is not used. Say once,
  in a note, what is not known.

## Text by role

| Role | Use | Font |
|---|---|---|
| Title | at most one per window | Head 18 |
| Heading | a card's name | Head 14 |
| Body | ordinary text | Body 14 |
| Note | secondary text, muted | Body 13 |
| Figure label / Figure | a key figure's name / the figure | Body 12 muted / Head 20 |
| Good / Warn / Danger | better, worse, failed | Body 13 in the ready, heat, danger colour |

Text sizes follow the app's text-size setting; nothing is fixed in pixels.

## Space

- 4 px base, 8 px rhythm: 4 inside a control, 8 between related things, 16 inside a card and around a window's
  content, 24 between groups. Values in DIP (`FromDIP`).
- A list is as tall as its items up to a limit, then scrolls; no empty band under a short list.
- Every window fits a 960×640 screen at 150 % text: content that can grow (a comparison, a long text) scrolls inside
  the window, and the buttons stay in view.

## Buttons

- Orca's widgets (`Button`, `CheckBox`, `ComboBox`, `TextInput`, `SpinInput`) and `DialogButtons` for the bottom row,
  as the Orca GUI rules require.
- One primary (confirm-styled) button per state of a window. An action that belongs to one card is on that card, at
  its foot: "Use this goal" on the goal's card.

## Themes

- Both themes, always. A window calls `NIALook::retheme(this)` last in its constructor and again from
  `on_sys_color_changed()`; pieces made with `NIALook` are recoloured by it.
- Long read-only text (what is sent, an answer) sits in a sunken box (`NIALook::text_box`).

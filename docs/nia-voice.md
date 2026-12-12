# NIA's voice

How every string Nozzle It All (NIA) adds to the app is written: notices, errors, dialogs, buttons, Tippy and the
answers framed around Ask Tippy. Orca's own strings keep Orca's wording, so their translations stay valid; this guide
is for the strings NIA writes. The voice is plain, warm, a little dry and never chatty.

## Say only what is known

- Say what happened, what it means for the person and, when there is one, what to do next. In that order, and stop.
- Every claim comes from something measured or recorded, and a notice names its source: "From Print history.",
  "Times from the printer's own history.", "This comes from your spool list and does not stop the print."
- When something is not known, say so ("not known", "the printer did not say") instead of guessing. Never "should",
  "probably" or "may have" about a fact NIA could have checked.
- An estimate says it is one: "about", "estimated", "by the slicer's estimate".

## Plain

- Short sentences and everyday words. One idea per sentence.
- The words the person sees elsewhere in the app: printer, print, plate, filament, spool, slot, toolhead, nozzle.
- Numbers with their units: "30 g", "1h 20m", "43%", "210 °C".
- No jargon or codes on their own; a printer's own message may follow, quoted, after NIA's sentence.

## Warm

- The person is capable and in charge. Tell them, do not scold: "That address does not answer." rather than
  "You entered an invalid address."
- Nothing is the person's fault by default. A failure says what failed, not who.
- No pleading and no cheering: no "Please", no "Oops", no exclamation marks, no "successfully" (say what is now
  true instead: "Settings copied.").

## A little dry, never chatty

- No greetings, jokes, emoji or filler ("Note:", "Simply", "Just", "Easy").
- One line when it matters; nothing when it does not. A notice the person can do without has "Don't tell me this
  again".
- NIA does not say "we". Tippy may say "I" only inside an answer the person asked for.

## Form

- Sentences end with a period. Labels, headings and buttons have none and use sentence case ("Show what will be sent").
- Buttons name the action ("Send", "Print again", "Close"), not "OK" or "Yes" where a verb fits.
- A menu item or button that opens a window ends with "..." (Orca's `dots`); text that says something is under way
  ends with "…" ("Checking the printer…").
- American spelling, as most of Orca's English: color, center, gray. One exception: "cancelled", the word Klipper
  printers report and NIA's notices already use.
- "NIA" in running text; "Nozzle It All" (or "Nozzle It All Desktop") in window titles and where the product is
  introduced.

## Translation rules (Orca's, always)

- One translatable string per whole sentence, with placeholders (`%1%`, `%2%`) for what changes; never sentences
  built from pieces.
- A count takes a plural form (`_L_PLURAL`).
- A `// TRN` comment above a string whose placeholders are not obvious.
- A new source file with strings is listed in `localization/i18n/list.txt`.

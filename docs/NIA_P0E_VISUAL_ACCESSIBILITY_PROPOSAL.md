# P0-E visual and accessibility proposal

**Status:** planning artifact, 2026-10-20. Planning visual direction accepted in the [Owner record](handover/NIA_P0_OWNER_APPROVAL_2026-10-20.md); detailed per-state visual acceptance and installed accessibility/runtime proof remain open. The [local wireframe prototype](wireframes/nia-p0e.html) uses illustrative data and placeholders. It sends no printer command, contacts no service, and does not prove an installed app or accessible production UI.

## Review surface

Open the HTML file locally and choose a screen and preview size. The selector offers 30 populated or adverse states. The `Narrow / enlarged text` option exercises a 360 px mobile frame or 780 px desktop frame at 112% text size; it is **not** a 200% text/reflow test. The desktop narrow preview stacks its content deterministically inside the frame. The browser's light or dark setting drives the color scheme. The [render manifest](wireframes/nia-p0e-render-manifest.json) records the exact HTML hash, browser version and hashes for nine current-source captures: Jobs, active job, Slice, narrow active job, narrow Send, Materials, fleet, dark active job and full narrow active job. They are static visual evidence of this proposal only.

| Area | Screen IDs in the selector | Decision and acceptance focus |
| --- | --- | --- |
| Job lifecycle | `jobs`, `ready`, `clean`, `active`, `camera`, `cameragrid`, `outcome` | Jobs-first mobile navigation; Review and Start precedes a distinct Start; blocked and clean readiness; alert before print detail; preview/camera switch; persistent actions; separate machine completion and physical outcome. |
| Desktop job workspace | `prepare`, `slice`, `send`, `monitor`, `versions` | Persistent stage bar and sidebar, plate strip, Z timeline, expanded blocking issues, selected job switcher, recovery comparison. |
| Projects and materials | `projects`, `quota`, `materials`, `autopaint` | Project versus Ready file, desktop-preparation explanation, local Save on quota denial, spool estimate and dryer record, before/after editable AI paint proposal. |
| Environment and alerts | `environment`, `alerts`, `collector` | Linked readings and unplaced markers, actionable-first alerts, acknowledged ongoing condition, stopped-collector coverage gap. |
| Printer, setup and recovery | `fleet`, `onboarding`, `recovery` | Attention-first fleet, routine/unsupported controls, Add printer/Open project, connection failure and guided checks inside the selected job. |
| Failure and combined states | `empty`, `loading`, `permission`, `missing`, `offline`, `unknown`, `conflict`, `combined` | Setup choices, bounded loading, permission recovery, missing prepared file, stale printer, command OutcomeUnknown, preserved conflicting drafts, independent offline and quota failures. |

The HTML selector is a review aid, not functional app navigation. Most buttons are nonfunctional illustrations of placement and labels. Only the preview/camera/grid selectors and the planning Cancel dialog change the mockup. Camera return uses one illustrative selected job (Gear housing); preservation of arbitrary job identity remains an installed-UI acceptance test. No underlying API, printer, account, project or sensor behavior is simulated. The visible values, jobs and model/camera areas are fictitious and must not be read as telemetry.

## Traceability and remaining visual work

The screens sample all ten layout journeys in [interaction design](NIA_INTERACTION_DESIGN_AND_ACCEPTANCE.md), U01–U10. The 27-to-30 addition is exactly `fleet`, `onboarding` and `recovery`: bounded U05/U08/U06 examples whose complete multi-step behavior remains an installed-UI gate. The desktop AI Auto-paint proposal and full slicer tool inventory are specified in [desktop slicer scope](NIA_DESKTOP_SLICER_SCOPE_AND_ACCEPTANCE.md), not exhaustively drawn here. Q1–Q40 remain the governing product baseline; these sample screens do not narrow them.

P0-B's distinct local/hosted/project states appear in Projects, quota and conflict views. P0-C's explicit Start, stale-command prohibition and unknown-command outcome appear in readiness, offline and unknown views. P0-D's proposed quota/collector numbers and labels appear only as examples pending F2 and F6. Printer capabilities, accessible controls, live cameras, hardware images, command results, sync races, retained history, exact storage policy and current vendor contracts require implementation and separate evidence.

## Acceptance for the visual proposal

1. Owner reviews the 30 states at default and narrow/enlarged sizes and either accepts the direction or names changes. Acceptance is recorded separately; opening or rendering the file is not acceptance.
2. Every adverse state identifies the affected object, reported time/source when relevant, the safe next action, and whether Start or physical controls are unavailable. Color is supplementary to text.
3. On mobile, job details precede expandable environment/equipment, the warning remains above details when camera replaces the preview, and the bottom actions remain reachable. The camera grid returns to the selected job.
4. On desktop, the stage bar, plate context, principal canvas/preview and printer context remain available by scrolling at the narrow review width. Sidebar buttons have full `aria-label` names; a visual full-name tooltip appears on focus or hover. Actual keyboard and screen-reader traversal remains a later test.
5. Production UI later needs measured keyboard traversal and focus return, semantic live updates, contrast checks in both themes, 200% text and viewport reflow, screen-reader labels for actual readings/images, and automated plus human assistive-technology checks. Static HTML rendering is not that evidence.

## Verification performed

On 2026-10-20, local headless Chromium rendered all 30 unique selector states without a script/render failure after the three added states and navigation/layout corrections. Embedded JavaScript syntax passed `node --check`. Nine current-source captures were regenerated and hash-recorded in the manifest; Jobs, active job, Slice, narrow active job, narrow Send, Materials, fleet and dark active-job layouts were visually inspected, including a full narrow active-job view showing the separate action and navigation bars. This is bounded mockup validation, not an automated accessibility audit or production interaction test. The Owner visual review, implementation, device accessibility, actual camera behavior and live command safety remain open gates.

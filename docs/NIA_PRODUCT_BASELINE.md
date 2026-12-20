# NIA approved product planning baseline

Owner approved all 40 decisions on 2026-10-19 (America/Los_Angeles): “Approved. Preserve all 40 decisions and use them as the baseline for architecture and implementation planning. Planning only—do not begin implementation yet.”

This is a requirements baseline, not a claim of implemented capabilities. No implementation, migration, build, installation or release is authorized by this approval. Architecture and implementation plans must trace to Q1–Q40; alternatives must not silently replace requirements. Implementation requires further owner approval.

## Approved decisions

1. **Job-first organization:** prepare → slice → send → monitor, with printers and environment supporting each job. Existing features are not authorized for removal.
2. **Job overview landing:** show active prints, unfinished preparation and a clear New job action; choose which job to enter.
3. **Compact visual cards:** one per job with a small model preview, printer, progress, ETA and clear status; selection opens details.
4. **Unified job workspace:** persistent stage bar, stage-specific main view and visible job/printer context; earlier stages remain accessible. Sending/starting is not automatic.
5. **Compact context plus full views:** selected printer and linked environmental summary beside the job; expand into equipment overlays/trends, with a separate workshop-wide Environment view.
6. **Saved printer links plus per-job equipment:** confirm sensor-to-printer links once, inherit them for jobs and optionally reference shared equipment such as the S4.
7. **Positionable markers:** recognizable U1 and Centauri Carbon imagery, with markers placed once to match actual sensor locations. Until positioned, show readings beside the image without implying location.
8. **Refined technical styling:** compact layouts, restrained borders, clear typography, precise charts, realistic equipment imagery and subtle accents.
9. **Desktop creation, phone companion:** this finalized choice supersedes the earlier shared-workflow/adaptive-layout selection. Desktop is the primary creative/production workspace for model preparation, editing, painting, slicing, project management and advanced configuration. Mobile provides full supported printer movement, temperature, extrusion and operational commands; start/pause/resume/cancel; queues/history; live status, progress, temperatures/cameras; environmental monitoring/alerts; filament inventory, spool tracking and material management; notifications, warnings and error recovery; synchronized projects/prepared print files; and multi-printer management. Mobile need not reproduce full modeling, painting or slicing workspaces. Both applications share a unified backend, synchronized state, accounts, device configurations and project data. Mobile remains independently useful without desktop being open. Do not artificially restrict printer controls because mobile is a companion. Detailed architecture, protocols, connectivity, security and implementation choices belong to planning, not further product-wizard gates unless they materially affect requirements.
10. **Progressive disclosure:** common preparation/slicing settings first; advanced groups expandable in place, remembering open groups. All settings remain accessible.
11. **Exception-first readiness review:** compact job/printer/material summary, expanded detected issues, and blocking incompatibilities distinguished from acknowledgeable warnings. Applies to both platforms; explicit Start remains required.
12. **Manual queue release:** next job becomes Ready with notification; wait for explicit Start. Queue order does not prove a clear bed or readiness.
13. **Tiered notifications:** routine events in activity feed with optional notifications; actionable faults/configured environmental alerts remain visible until acknowledged or resolved. Per-printer/event preferences. Connection loss is not confirmed print failure.
14. **Reusable alert profiles with overrides:** user-defined temperature/humidity ranges for equipment/materials assigned to sensors/groups, with individual overrides. Notifications, not equipment-control commands.
15. **Sustained conditions:** alert after a configurable duration out of range; brief crossings appear live without notification. Missing/stale data cannot prove continued violation or recovery.
16. **Visible status plus optional loss alerts:** immediately mark missing/stale readings and group coverage; notify after configurable outage duration only when enabled. Data gaps are not healthy conditions.
17. **Individual spools with estimated usage:** track material, color and remaining amount, assign to jobs, estimate consumption from prepared files and allow weighing/actual-usage corrections. Distinguish measured from estimated quantities on both platforms.
18. **Explicit locations and confirmed moves:** storage, dryer position or printer slot; quick move recording and confirmation before hardware-reported changes. Never infer location solely from nearby environmental readings.
19. **Explicit drying sessions:** select spools/dryer, start/end a record, link available environmental history and allow notes/corrections. Neither dryer control nor certification that chamber humidity proves dry filament.
20. **Reusable projects, distinct jobs:** editable project is source; each job records prepared file, settings and spool assignments. Reprinting creates a new job without overwriting history. Mobile accesses synchronized projects/files without replicating editing.
21. **Reuse with review:** copy prior file/assignments into a new job; confirm printer/material/spools and highlight changes. Prior record stays unchanged and readiness review still applies.
22. **Guided recovery with direct controls:** explain reported faults, show checks and supported actions, require explicit choices and retain advanced controls. Acknowledgment never automatically resumes a print.
23. **Status-first fleet:** compact printer cards with availability, current job, progress and key conditions; status/location filters and full controls/cameras on opening. Job overview remains landing screen on desktop/mobile.
24. **On-demand feeds:** camera action on job/printer cards; live video in selected view, optional multi-camera view. Applies to supported/configured feeds; unavailable video does not imply print failure.
25. **Task-focused controls:** Motion, Temperature and Filament groups with printer state and relevant warnings alongside; advanced commands expandable. Mobile retains all supported controls.
26. **Risk-based confirmations:** routine adjustments execute directly with clear feedback; disruptive actions such as cancellation or homing during a job require confirmation. Unsupported/known-unsafe actions unavailable. Explicit Start and no resume on acknowledgment remain required.
27. **Last-known state with clear limits:** timestamped readings/progress, prominent disconnected status, disabled commands, automatic reconnection and refreshed actual state. Never replay pending motion/heating/print commands; loss of connection does not prove stopped/failed printing.
28. **Automatically tracked external jobs:** overview/history with clear origin labels and optional project/spool links. Distinguish printer-reported data from unavailable information; never invent missing details.
29. **Separate machine status and outcome:** record reported completion immediately; non-blocking Success / Partial success / Failed assessment with optional notes/photos. Unreviewed remains unreviewed; machine completion does not prove a usable part.
30. **Preferred printer first:** default to project's saved printer, check readiness/compatibility, suggest alternatives only when unavailable/unsuitable. Distinguish verified compatibility from unknowns; changing printer may require re-slicing. Never automatically send/start.
31. **One project, multiple plates:** independent preparation/printing and assignments/attempts, with overall progress distinguishing completed machine cycles from accepted physical results. Preserve earlier history.
32. **Preset updates offered for review:** retain project settings; identify newer printer/material/slicing presets for explicit inspection/application. Historical jobs retain settings actually used.
33. **Automatic recovery plus explicit saves:** continuously checkpoint model edits, painting, layout/settings; Save creates the intended retained project version. Offer newer unsaved recovery on reopening; do not alter historical jobs.
34. **Contextual tool panels:** model/plate central, consistent side panel for selected tool, compact common-action toolbar. Advanced tools remain accessible.
35. **Summary-first sliced preview:** estimated time/material usage and detected issues beside preview, with readily accessible layer scrubbing and feature/speed/material coloring. Preview does not approve/start printing.
36. **Short setup and contextual discovery:** add printer or open project first; introduce inventory/sensors/overlays when relevant, setup always accessible later. Environmental monitoring remains optional without required manufacturer/service.
37. **Explicit AI assistance with preview:** invoke for a task, inspect changes, accept/adjust/discard; accepted edits undoable. AI not required for core workflows; suggestions never automatically command printers.
38. **Dedicated care view:** printer maintenance records and supported calibration routines, with contextual readiness reminders rather than job-card clutter. Distinguish manufacturer guidance, user schedules and estimates; overdue maintenance alone never silently blocks printing.
39. **Curated defaults with practical customization:** panel resizing, section collapse, card ordering and saved filters; consistent navigation/core status placement, clear printer identity/warnings and live/stale/estimated distinctions.
40. **Job-first foundation leads roadmap:** establish job overview, unified desktop workspace and project/job records first; then independent mobile operations and supporting workshop features. All accepted requirements remain in scope; sequencing does not authorize implementation.

## Additional owner constraints retained

The later owner-selected [interaction design and acceptance](NIA_INTERACTION_DESIGN_AND_ACCEPTANCE.md) and [desktop slicer scope and acceptance](NIA_DESKTOP_SLICER_SCOPE_AND_ACCEPTANCE.md) refine the approved baseline. They are planning documents, not amendments to Q1–Q40 or implementation authorization.

Owner clarification during architecture planning: “The companion app should work similar to how Bambu Handy works.” Use Bambu Handy as the operational-companion UX reference for Q9: quick printer status, controls, monitoring, prepared-print access and materials. This does not silently replace the approved job-overview landing, require Bambu services/hardware, add a marketplace or cloud slicer, change manual queue release, or authorize implementation. Preserve all 40 decisions.

- Optional Environmental Monitoring must mix supported manufacturers, without requiring Govee, SONOFF, ESPHome, Home Assistant or any other manufacturer/service.
- The owner's S4 is an initial hardware-validation target, not a product requirement. Preserve its compact recognizable dryer overlay, live actual-position corner readings, group averages, ranges and trends. U1 and Centauri Carbon overlays follow Q7.
- Sensor replacement research must verify sustained operating conditions and humidity accuracy at 70°C, not just maximum ratings. Purchase recommendations precede implementation; no purchase or integration is approved here.
- Explicitly started desktop monitoring continues across app switching/minimizing. Android background monitoring remains outside current authorization (owner said desktop only). Independent mobile operation does not silently authorize a particular background service.
- Preserve user data. Previously authorized Play/Razr verification remains separate and is not evidence that future requirements are implemented.

## Planning handoff

### Accepted architecture directions

**D7 Pilot primary file storage:** owner selected existing server disk for the pilot, conditional on qualification of free space, isolation and recovery. Revisit object storage before expansion. This does not select a host, prove spare capacity, approve disk upgrades, remove independent backups or authorize infrastructure changes.

**D6 Region placement:** owner selected “Same region as the application host; qualify the host before choosing the exact region.” Co-locate the dedicated NIA database with the qualified application host. No exact region or host is selected by this decision; no infrastructure changes are authorized.

**D5 Private-pilot database:** owner selected a new dedicated 2 GB UpCloud PostgreSQL service for the private pilot. Include storage, 30-day recovery and a production upgrade gate in the costed plan. This selects a planning direction only: do not create services, migrate data or change infrastructure. Q1–Q40 and D1–D4 remain unchanged. Exact disk allocation, backup implementation, region and spending ceiling remain proposed until approved.

**D5 recovery clarification accepted:** “Daily snapshots are acceptable for the private pilot; retain the production upgrade gate.” Plan daily snapshot recovery beyond UpCloud's native three-day point-in-time window, retaining the 30-day recovery window. This explicitly accepts approximately 24-hour recovery-point granularity for older snapshots in the private pilot, not continuous 30-day PITR. Backup failures may worsen coverage and must remain visible. It does not approve a production RPO reduction, the spending envelope, backup-provider selection or infrastructure creation.

The owner separately accepted D1–D4 after Q1–Q40. These supplement, not replace, the numbered product decisions. Planning only remains authorized.

- **D1 Hosted-first:** managed shared backend, supported local access and an optional independent workshop connector. Preserve boundaries suitable for future self-hosting without promising it at launch.
- **D2 Optional independent collection:** explicitly enabled collector capability belongs in the roadmap; app-only monitoring remains supported and no collector is required for core NIA. This does not authorize Android background BLE or automatic equipment control.
- **D3 Single-owner first:** multiple paired devices per owner; design for future workshop sharing without promising it at launch. Pairing, revocation, authorization and audit remain required.
- **D4 Bounded hosted storage:** published quotas, configurable retention by data type, usage warnings/export and no video recording by default. No silent project/job deletion or deletion of local data when hosted limits are reached. Exact quotas, durations, backup windows, relay allowances and pricing require a costed proposal, not an assumed approval.

Use Q1–Q40 as stable traceability identifiers. For each, architecture and implementation planning must identify current capability evidence, gaps, proposed components, dependencies, acceptance criteria and milestone coverage. Separate proposed technical choices from approved requirements; preserve unresolved owner choices and material dissent.

Lead with the job-first foundation while accounting for Q9's shared backend and independently useful mobile application from the outset. Do not defer those constraints into an incompatible desktop-only architecture. Later milestone scope must retain every accepted decision.

Architecture analysis should cover domain ownership, account/security boundaries, connectivity, synchronization/conflicts, storage/versioning, device capability contracts and deployment options. D5 selects dedicated 2 GB UpCloud PostgreSQL for the private pilot; protocols, migration and security details remain planning proposals. Present a traceable architecture and milestone plan, validation strategy, risks and unresolved decisions before requesting implementation approval.

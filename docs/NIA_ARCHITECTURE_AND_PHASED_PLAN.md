# NIA architecture and phased implementation plan

**Current milestone status (2026-10-21):** The Owner deferred cloud work and
directed the [local-first P0 transition](handover/NIA_P0_LOCAL_FIRST_TRANSITION_2026-10-21.md).
P0 is closed for local P1/P2 development entry. The earlier cloud-inclusive
gates below remain requirements for affected hosted, remote and release work;
they are not prerequisites for reversible local job or desktop code. Historical
planning-only statements below describe the earlier scope and date.

Historical status (2026-10-19): PROPOSED ARCHITECTURE — planning only. Requirements authority: [all 40 approved decisions and accepted D1–D4](NIA_PRODUCT_BASELINE.md). That earlier planning approval did not authorize implementation, migrations, services, builds, purchases or deployment. The later local-first transition permits reversible local P1/P2 code only. Detailed proposals: [P0 design](NIA_P0_DETAILED_PLAN.md) and [storage and cost model](NIA_STORAGE_COST_PROPOSAL.md). D1–D4 are accepted; numerical policies and technical contracts retain their separately recorded status.

## Recommendation

Owner decision D5 now selects a dedicated 2 GB UpCloud PostgreSQL service for the private pilot; do not reuse either existing application's database. Continue qualifying existing UpCloud compute for the API and backup worker. No DigitalOcean deployment is proposed. See the [pilot cost and recovery plan](NIA_UPCLOUD_PILOT_COST_AND_RECOVERY.md), which governs the current deployment scenario over earlier reuse-only/benchmark text. Q1–Q40 and D1–D4 remain unchanged. No infrastructure may be created by this planning approval.

Evolve the existing Kotlin applications and adapters rather than replace them. Introduce a shared, versioned application/domain layer and a modular backend, with independent desktop and mobile clients. Preserve canonical 3MF and the native slicing boundary. Keep environmental monitoring a separately enabled subsystem. Establish job/project contracts first, deliver the desktop job-first foundation next, and then activate synchronized independent mobile operations and workshop capabilities.

“Shared backend” means one logical authority for synchronized records and policy, not that geometry editing, slicing, camera decoding or every sensor packet must transit a cloud server. The mobile app must never depend on the desktop process for normal printer control.

### Bambu Handy companion reference

Owner clarification: the companion should work similarly to Bambu Handy. Treat this as an interaction reference, not a license to substitute Bambu's ecosystem or architecture for NIA's requirements. Bambu's official [June 2026 announcement](https://forum.bambulab.com/t/bambu-handy-update-next-gen-ui-smarter-controls-and-filament-inventory/254777) emphasizes immediate printer/progress/temperature visibility, prominent frequent controls and a filament hub. Those patterns fit Q9/Q23/Q25; they do not revise Q1/Q2's job-first landing.

The later [owner-selected interaction design](NIA_INTERACTION_DESIGN_AND_ACCEPTANCE.md) fixes mobile bottom navigation at **Jobs, Printers, Environment, Materials, Projects**, with account/settings secondary. Jobs remains the landing view. The selected printer page prioritizes status/progress/ETA, explicit on-demand camera, temperatures, task-focused controls and loaded materials, with faults and connection state always clear. Detail actions should not require navigating through desktop creation stages.

The Handy reference does not import automatic next-print execution, automatic spool-location acceptance, camera autoplay, model-store browsing, vendor exclusivity, copied branding/assets or a compulsory cloud-slicing path. Q12 manual release, Q18 confirmed moves, Q24 on-demand cameras, full supported controls, manufacturer-neutral sensors and desktop-independent operation remain governing. P0 mobile wireframes and P3 usability acceptance must include quick status-check, camera-open, temperature/control, fault-recovery, prepared-file start and reviewed reprint journeys, with desktop absent. Any desired change to an approved landing or control policy requires an explicit amendment, not inference from the comparison.

## Current source evidence and gaps

Inspection anchor: commit `5d0a0cba568a2cdaf154bf86ce4ba03894a2b030` plus existing documentation-only changes. These are source observations, not new runtime tests.

| Existing seam | Evidence | Planning consequence |
| --- | --- | --- |
| Kotlin desktop, Android, domain, printer adapters and project modules | `settings.gradle.kts` | Reuse current platforms; no framework rewrite proposed |
| Vendor-neutral sessions, capabilities, upload and guarded actions | `printer-api/.../DeviceAdapter.kt` | Retain adapters; introduce shared application policies above them |
| Desktop owns queue and history storage | `desktop/.../Fleet.kt` uses `queue/` and `history.json` | Extract records behind interfaces before synchronizing; do not merely upload mutable files |
| Desktop canonical project files | `desktop/.../projects/ProjectLibrary.kt` | Preserve portable 3MF; retain recoverable deletion semantics |
| Project identity/revision, plates, materials, settings, unknown-field preservation | `project-format/.../ProjectManifest.kt` | Extend compatibly; local printer IDs are explicitly not portable identities |
| Android local project entities | `app/.../project/Project.kt` | Map existing local identities through migration, not wholesale replacement |
| Separate environment API/core, observations, placements and provider descriptors | `environment-api/.../Contracts.kt`, `environment-core` | Build mixed-provider contracts on existing boundaries; hardware qualification is separate from display support |
| Current cameras render in printer cards | `desktop/.../screens/FleetScreen.kt`, `app/.../PrinterTiles.kt` | Q24 requires a deliberate move to on-demand sessions, not just new labels |

Existing environmental architecture notes contain historical statements: modules described as proposed now exist; foreground-only desktop shutdown wording is superseded by the owner's desktop app-switch requirement. Do not copy those passages into new acceptance criteria. A complete backend/account/sync implementation has not been established by this bounded inspection; inventory it in P0 before claiming reuse or absence.

Superseded-statement register for subsequent phase documents:

| Historical statement | Replacement authority |
| --- | --- |
| Environmental API/core modules are only proposed (`ENVIRONMENT_MONITORING_ARCHITECTURE.md`, current-assessment section) | Current `settings.gradle.kts` and module source establish their existence; design intent is not implementation evidence |
| Closing the last visible foreground environmental session always stops collection (same document, lifecycle section) | Owner's desktop-only app-switch/minimize requirement; C4 tests desktop and Android separately |
| Shared full desktop/phone workflow was selected at Q9 | Final Q9: desktop creation, independently useful full-control mobile companion |
| Earlier handover notes say wizard questions are pending | Approved Q1–Q40 baseline governs product direction; historical release evidence remains historical |

## Component and data boundaries

```text
Desktop creation UI                 Mobile operations UI
        |                                   |
        +----- shared application contracts--+
        |                                   |
Local project/recovery cache          Local operational cache
        +------ versioned sync API ----------+
                        |
             Modular shared backend
 Accounts/access | Projects/jobs | Fleet/queue | Inventory/care
 Alerts/activity | Artifact index | Equipment/placement metadata
                        |
         authorized execution route per printer
       direct LAN OR independent connector OR supported vendor route
                        |
                Existing printer adapters

Optional environment collectors -> validated observation store -> summaries/rules
Camera sessions are on-demand and separate from job state and control commands.
```

Proposed backend starts as a modular monolith: transactional boundaries and domain interfaces without premature independently deployed microservices. Proposed central storage is a transactional relational database plus content-addressed artifact storage; provider and deployment choices remain open. Existing local storage remains behind repositories during transition. This does not require all clients to use the same database engine.

### Domain ownership

- **Project / ProjectRevision / Plate:** editable source and explicit saved revisions. Recovery checkpoints are local drafts, not silent saves or published revisions. Plate IDs must be stable independently of display order/index.
- **PreparedArtifact:** immutable file digest, project revision/plate, engine build, target profile, preset revisions, overrides and estimates. A changed input invalidates readiness and requires a new artifact, never mutation of one already used.
- **PrintJob / Attempt:** a selected artifact and assignment snapshot plus observed machine lifecycle. Each reprint is a new job linked to its source. External jobs have origin and nullable provenance, not fabricated project records. Reconnection reconciliation uses source identity and observation evidence, not filename alone.
- **OutcomeAssessment:** separately versioned user assessment, notes/photos and audit history. Machine completion is independent of success/partial/failure assessment.
- **Printer / Capabilities / Connection:** stable global identity with local route mappings. Availability, job state and camera availability are separate. Versioned capabilities feed both UI and command policy.
- **QueueEntry:** ordered reference to a job and target printer; Ready is distinct from authorized execution. Concurrent reorders/retargets require revision checks. Completion events drive the queue coordinator to mark the next eligible entry Ready and emit a notification, never a Start command. No auto-start scheduler.
- **Spool / Residence / Consumption / DryingSession:** explicit movements and linked sessions. Estimates carry provenance and must not decrement inventory twice on duplicate completion. Corrections preserve prior facts. A spool cannot silently occupy conflicting exclusive positions.
- **Environment:** provider-neutral sensor identity, readings with units and provenance, observed/received/measured times, freshness, equipment positions, calibration and qualification. Group statistics show coverage and exclusions; no interpolation across unknown gaps presented as measured truth.
- **PresetRevision / MaintenanceRecord / AlertRule / Activity:** explicit versioning and ownership. Runtime alerts are separate from acknowledgement and resolution. Care reminders do not become safety interlocks.

### Synchronization and conflicts

Propose versioned HTTPS resource APIs plus resumable event delivery. Persistent entity IDs and revision preconditions prevent last-writer-wins corruption. Client outboxes may queue metadata edits, never physical control commands. Duplicate deliveries are deduplicated by immutable event IDs. Cursor expiry triggers bounded resynchronization.

Concurrent project saves create recoverable revision branches with explicit user resolution; no automatic binary mesh/paint merge. Concurrent spool moves, queue edits and printer assignments return conflicts and retain both intents for review. Presets are pinned until reviewed. Telemetry is append-only, source-tagged and deduplicated; stale/out-of-order packets cannot regress live state. Cross-device wall-clock time alone is not authority for ordering or alert duration.

Large projects/artifacts use resumable, checksum-verified transfers; publish a revision only after its required blobs are complete. Never place printer credentials in project archives, synchronized public metadata or logs. Sync exclusions, retention and deletion/tombstone rules need explicit design before data migration. Recovery of local work must function during backend outages; synchronized state may be pending, never falsely current.

Proposed API surface includes project/revision listing, revision manifest retrieval, authorized project/archive and prepared-artifact download, artifact upload-session creation/finalization, and changes/snapshot retrieval. Mobile fetches already synchronized content directly from backend storage access, never through a running desktop. Unsynchronized desktop-only work is explicitly unavailable remotely, not advertised as synchronized. Default mobile review uses stored previews/manifest metadata; full 3MF download is available without requiring a desktop-scale interactive editor.

Propose bounded streaming HTTPS artifact downloads with range/resume against an immutable digest, and staged resumable uploads finalized by checksum. Access grants are scoped, short-lived and excluded from logs. Exact paths and transport details are P0 contracts; bandwidth cannot have a guaranteed throughput independent of the user's network. Test bounded memory, cancellation/resume and responsive controls under slow links. Use a coherent API compatibility envelope with separately versioned resource schemas where necessary; independent major URLs for every module are not required merely because the backend is modular.

### Commands, connectivity and cameras

Maintain one authorized execution route for each command attempt, with request identity, expiry and an execution fence. Revalidate printer identity, live connection, capability, state, user rights and confirmation at dispatch—not only when a button was drawn. If acknowledgement is lost after send, mark outcome unknown, read actual state and require deliberate recovery. Do not retry a side-effecting command merely because a network operation timed out. Vendors lacking deduplication cannot support a universal exactly-once promise.

Direct LAN mobile control can operate with desktop closed. Offsite control of LAN-only printers requires a separately running connector or a supported vendor route; a cloud backend cannot by itself reach private LAN equipment. Accepted D1 selects hosted-first plus supported local access and an optional independent connector. No incoming router port exposure is proposed. The P0 threat model specifies pairing/revocation, encrypted transport, scopes, audit and update trust; it still requires approval before implementation.

Opening a camera creates a bounded session; closing it releases transport/decoder resources. Multi-camera view gets explicit concurrency limits and individual pause controls. No camera recording by default. Camera permission and failure do not grant commands or alter print status. Vendor protocol/browser/Android background constraints need current primary-document validation during P0; this plan makes no compatibility guarantee for untested routes.

### Optional monitoring and alerts

Keep environment collection outside printer/Fleet construction. Disabled monitoring performs no scan, subscription, permission prompt or automatic history migration. Discover and Start are distinct explicit actions. Desktop collection survives window focus/minimize; Android background BLE collection remains unapproved. Remote observations require an independently active, consented collector—not a claim that a suspended phone keeps sampling.

Evaluate sustained thresholds over contiguous valid observations with configured cadence/gap limits. A gap interrupts proof of sustained violation/recovery; loss alerts have their own timers. Deduplicate notifications across devices and retain acknowledgement separately from resolution. Health/accuracy and sensor operating limits stay visible; no group average certifies filament dryness or equipment safety.

Equipment assets need provenance/license review, preserved aspect ratio and normalized marker coordinates. Name matches may suggest printer links but require Q6 confirmation; exact placement is user supplied. S4 four-position presentation is a template, not a schema limit. Other sensor counts and mixed manufacturers must work without S4 hardware or any named service.

## Delivery phases and gates

P0 local-first planning is closed for P1/P2 development entry by the later Owner direction. Dependencies describe logical order, not proof of completed implementation. Cloud-dependent P3 and hosted P4 work remain deferred; calendar estimates remain conditional on migration and route qualification.

The later [desktop slicer scope](NIA_DESKTOP_SLICER_SCOPE_AND_ACCEPTANCE.md) sets a separate complete-slicer acceptance gate. P2's prepare/slice/review job-flow exit gate below does not mean every selected advanced slicer capability has passed acceptance. Place those capabilities in milestones after the job/project foundation without dropping them from the completion definition.

| Phase | Dependencies | Deliverable | Exit gate |
| --- | --- | --- | --- |
| P0 Architecture and evidence contracts | Approved baseline; D1–D4 recorded | Current capability inventory, draft cloud/schema/API/state-machine designs, threat model, migration fixture specifications, visual wireframes, traceability and effort estimates | Local-first planning closure recorded in the 2026-10-21 transition for P1/P2 entry only. Hosted/account/sync, cost/provider/relay, detailed visual and physical-command qualifications remain explicit affected-work gates; no runtime proof is implied. |
| P1 Shared job foundation | P0 local-first entry | Project revisions, stable plates, prepared artifacts, jobs/attempts/outcomes, local data-only queue records and recovery repositories; future sync adapter seam without hosted implementation | Import copies of existing desktop/Android data without loss; historical jobs immutable; stable identities, interrupted saves and no-dispatch boundary tested; no hardware commands |
| P2 Desktop job-first experience | P1 | Job overview, unified stages, context/tool panels, presets review, previews, recovery, preferred printer, external jobs | Representative existing projects reopen unchanged; complete prepare/slice/review flow; usability/visual acceptance; existing features remain reachable; no auto-start |
| P3 Shared state and independent mobile foundation | P1/P2 foundation; D1–D4 resolved for affected contracts | Accounts/access, durable sync/artifacts, Q9 backend interfaces, independent connection routes, mobile control foundation, hosted queue/history/recovery, on-demand camera | Duplicate/reordered hosted events and partition/conflict/unknown-command cases pass. Desktop process off: declared supported control routes verified; remote auth/revocation tested; explicit owner-authorized hardware acceptance. Q9 remains partially delivered until P4/P5; this is not approval to ship a narrowed companion |
| P4 Workshop environment and materials | P3 sync contracts; D4 before hosted history rollout | Mixed sensors, equipment links/overlays, profiles/alerts, spools/residence/drying records; notifications integrated | Feature-disabled zero-I/O test; mixed-provider fixture; physical qualified-hardware tests separately; no false continuity across gaps; no duplicate spool consumption; correct marker placement/coverage |
| P5 Product completion and release qualification | P2–P4 | Care view, contextual onboarding, customization, AI review workflow and full cross-platform polish | All 40 acceptance rows pass or have explicit owner disposition; backup/restore, accessibility, performance, security, licensing and upgrade gates satisfied; owner authorizes each release/install |

For the current local-first P1 lane, queue records are local data only, with
no command-dispatch path. Q9 backend interfaces and duplicate/reordered
hosted-event tests belong to the deferred P3/cloud lane.
Local P1 completion uses the identity, import, immutable-history,
interrupted-save and no-dispatch tests in the
[transition record](handover/NIA_P0_LOCAL_FIRST_TRANSITION_2026-10-21.md).
The original cloud-inclusive P1 row is superseded for local development entry;
its hosted requirements are retained in P3, not treated as complete.
The older P4 sentence below that presumes all data contracts were frozen in
P0 is also historical; those contracts must be reviewed before the affected
P3/P4 synchronized work, not before local P1/P2 code.

P1/P2 establish the foundation before P3 expands mobile. Existing environmental and mobile features remain supported throughout; phase ordering is not permission to remove them. P4 data contracts are designed and frozen in P0, then validated through P1 contracts so P3 does not invent incompatible synchronization. Work packages may overlap only after shared interfaces and dependencies are frozen; delivery order remains Q40.

Design Q36 onboarding and Q39 preferences in P0 and introduce contextual setup with each feature in P2/P3/P4; P5 is final cross-feature acceptance, not their first design. P4 can be split into local equipment/material views (after P2) and synchronized views/alerts (after P3), without delaying or removing existing monitoring. Any public partial milestone requires separate owner release approval and an explicit incomplete-requirements list. Q28/Q29 model fixtures are P1/P2 evidence; live external-print reconnect reconciliation is additional P3 evidence, not replaced by mocks.

P2 includes Q5's context-panel shell and existing linked summaries; P4 completes equipment linking/overlay expansion. Define Q13's activity/notification contract before P2 so Q12 Ready notifications already use it; P4 adds environmental rule producers and cross-device delivery. No second incompatible notification implementation is planned.

### Mandatory architecture freeze gates

The following is the earlier cloud-inclusive architecture checklist. Under the 2026-10-21 transition, freeze versioned spool/residence/drying and environment synchronization contracts before their **affected synchronized implementation**, rather than before local P1/P2 development. P3 delivers the mobile control/synchronization foundation; Q9 is not completely accepted until its inventory/environment/care dependencies are delivered and tested in P4/P5.

P3 account/access and remote-route implementation is gated on the reviewed threat model under accepted D1/D3. Sync activation is additionally gated on numerical D4 policies, explicit archive/deletion/tombstone lifetimes, cursor expiry and full-resync rules. A returning stale client cannot resurrect deleted entities; expired cursors require full reconciliation with deletion authority, while unsynchronized user work is preserved as a recoverable draft. Historical jobs are not casually deleted with a source project.

Proposed command states are Requested → Validated → Dispatching → Acknowledged or OutcomeUnknown → Reconciled. Pre-dispatch expiry is Rejected, not sent. The route authority grants a monotonically fenced per-printer control epoch; expiry/revocation disallows new dispatch but never proves an already dispatched action failed. An unknown attempt prevents a competing equivalent action until evidence or explicit recovery resolves it. Direct LAN and connector failover must share or transfer authority safely; uncoordinated partitions must fail closed for conflicting actions. Safe read-only status and explicitly designed emergency actions must not be blocked by a generic lock. External controls outside NIA cannot be fenced by NIA; observations must reconcile their effects. P0 must specify each adapter's limitations, not assert universal exactly-once execution.

Freeze a command × printer/model/firmware × route × desktop-off/online/offline matrix. Every supported cell needs physical or protocol-backed evidence and explicit unsupported reasons; lack of a test does not mean unsupported. Owner approves release scope, and mobile capability parity cannot be silently narrowed. Include competing-client dispatch, lost acknowledgement after send, stale epoch, revoked credentials, connector crash and route failover tests; assert NIA does not dispatch a duplicate, not that every external vendor guarantees exactly-once actuation.

Migration must be atomic per store or resumable with durable checkpoints. Before cutover, validate the complete new store against the preserved source. On failure, retain the original active store or enter explicit read-only recovery; never use partially migrated mutable state. Rehearse failure before/after commit and artifact publication, and recovery without duplicate events or consumption. No automatic destructive rollback or unsupported binary downgrade.

P0 also fixes numerical camera/memory/responsiveness budgets on the supported device matrix. Camera acceptance must test the maximum limit, refusal above it, cleanup and control responsiveness under load. Collector suspension/resume and machine sleep must produce stale coverage, not a false recovery notification or fabricated continuous history.

### Proposed consistency rules to elaborate in P0

- Commit queue order/target changes under one queue revision; snapshot a job's artifact and assignments atomically. Exclusive spool moves close the prior residence and open the next in one transaction. Consumption has one uniquely keyed posting per attempt and accounting category, with explicit compensating corrections rather than destructive edits. Cross-store operations publish via a transactional outbox, never an untracked dual write.
- Artifact fingerprint includes canonical geometry/paint/layout inputs for the selected plate, explicit preset revisions and overrides, material/tool mappings, target slicing profile and engine build/configuration. Keep dynamic printer readiness (connection, loaded material, machine state) separate from slice validity: a reconnect does not require re-slicing, while geometry or slicing-input changes do. Missing blobs mean unavailable, not valid. Define canonical serialization and a shared evaluator before P1.
- Sync envelopes carry event ID, entity ID/type, committed entity revision, source and server cursor. Apply committed revisions monotonically; a consistent snapshot establishes a cursor boundary, after which only newer events apply. Telemetry separately uses collector/session/sequence provenance. New sessions cannot be ordered solely by device wall clocks. Offline metadata conflicts remain explicit proposals, not forced commits.
- Alert states distinguish Normal, PendingViolation, ActiveViolation, PendingRecovery and Unknown; loss status and acknowledgement are independent. A gap resets pending continuity but does not resolve an active violation. Late samples may enrich history but cannot retroactively assert a current recovery. Group-rule evaluation needs configured coverage; missing members cannot silently satisfy an all-position rule. Freeze cadence/tolerance and notification dedupe rules before P4.
- Import dedupe uses source installation identity plus original entity ID/version; identical file hashes alone never collapse distinct user projects/jobs. Stage and validate references before promotion; unresolved links become explicit unknown references retaining original provenance. Capture originals, stage, validate, promote, and retain recovery metadata; restart must be deterministic.
- Unknown command outcomes remain unknown until adapter-supported evidence or explicit user recovery resolves them; timeout alone never means failed. Record command identity, dispatch epoch, capability/state revision and redacted outcome evidence. Physical emergency-stop semantics require a separate adapter-specific safety design, not a generic retry exception.

These are proposed, unvalidated architectural invariants, not schema/code changes. The detailed P0 document now supplies contract tables, a threat model, migration fixture specifications and failure cases. Machine-readable schemas, exact vendor matrices, numerical policy approval and visual design acceptance remain freeze gates. No migration script or runtime result is represented as delivered.

Conflict records retain entity identity, base/current revisions, both intents, source identities, timestamps and resolution state. Explicit resolution creates a new audited revision; unresolved intent is not silently dropped. Capabilities declare command-specific deduplication/outcome-query support and firmware scope, not a universal Boolean promising idempotency. Such support does not override Q27's prohibition on replaying pending commands after reconnection.

P1 adds a desktop-free contract conformance client using only shared repositories/API contracts, with no imports of Desktop UI/Fleet or knowledge of its legacy file layouts. This is early structural evidence for Q9, not a substitute for P3 physical mobile acceptance. Backend-dependent estimates and gates remain conditional on P0's source inventory and must be re-baselined if it discovers existing incompatible services.

Proposed event identity uses a durable installation namespace plus operation UUID, with server-committed entity revisions as ordering authority for shared records. Reinstallation never reuses an old sequence namespace. Shared consumption accounting is committed by the backend, uniquely keyed by attempt/category; offline clients display pending estimates rather than decrementing committed balances independently. Local-only mode must retain the same operation identity for later import. Fence authority persists across restarts; loss of its durable epoch or unproven route transfer disables new conflicting dispatch until reconciliation. Exact lease/clock-skew semantics and offline authorization policy are P0 security contracts.

Camera resources belong to an explicit viewing session. Backgrounding/closing revokes local viewing; process death or network loss causes bounded connector/server session expiry, with cleanup deadlines defined and tested per platform. This must not stop unrelated printer observations or explicitly started desktop environmental monitoring.

### Interaction and accessibility gates

P0 wireframe artifacts must cover desktop stage navigation, mobile operational navigation/deep links, context restoration, keyboard focus order, confirmations, unknown outcomes, disconnected states and warning acknowledgement. These are explicit next planning artifacts, not screenshots claimed to exist today. Mobile need not expose desktop editing stages; parity applies to supported operations and records, not identical layouts.

P2/P3 components must be keyboard-accessible where applicable, expose meaningful native accessibility semantics for names/roles/status/progress, restore focus after dialogs and never communicate faults/freshness solely by color. Use Android's 48dp interactive-target guidance and scalable text; validate with TalkBack on Android and the supported desktop assistive technology. Adopt WCAG AA contrast principles as design criteria, not an untested legal conformance claim or a requirement for web-only tooling against native Compose. Readiness blockers use text/icons as well as color and are enforced by application policy, not only a disabled-looking button. Acknowledged warnings reference the current job/printer revision so changed conditions trigger review again. Final P5 audits do not defer these foundational gates.

Proposed visual fixture sizes for P0 ratification: desktop 1280×800, 1440×900 and 1920×1080 logical pixels; mobile 360×800 and 412×915 dp, plus actual supported-device sizes, landscape and enlarged text. Pass criteria include no clipped values/overlapping controls, reachable actions, visible focus, non-color status labels and contrast checks. Proposed measurable contrast target: WCAG 2.2 AA criteria 1.4.3 and 1.4.11 where applicable (4.5:1 normal text, 3:1 large text and required non-text visual information); this is not a claim of complete native-app WCAG conformance. These criteria apply to Q8 and P2/P3 components and the P5 audit. Owner visual acceptance remains a separate legitimate aesthetic gate, not something an automated test may override. Q40 audit checks every Q/C identifier has a phase, evidence reference and disposition; all P1/P2 release gates precede any claim of full broader delivery.

On Android suspend, local live data becomes stale when freshness expires; relaunch reconciles before commands become available. Remote notifications may be delivered by an independently authorized backend/collector where available, not by pretending a suspended local socket remained live. No foreground service, battery exemption or Android background BLE is authorized here. Such a mechanism would need explicit owner scope and platform validation if later proposed.

Environmental storage is excluded from automatic general migration while disabled. Explicit history-view/import/migration is a separately scoped user action, not implied by enabling monitoring or synchronizing projects; it must not start collection. Tests cover disabled upgrades with existing environmental files and assert those stores remain unopened/unchanged until an authorized action. Project/queue migration may not pull environmental history into shared storage opportunistically.

## Requirement acceptance matrix

Each row is a proposed objective acceptance test, not a reported PASS.

All rows are **UNTESTED future implementation acceptance**. Planning review and document-format checks cannot change that state. Each future phase gate requires a dated artifact index with exact source revision, test/fixture identifiers, device model where relevant, result and limitations. No phase passes on this prose alone.

| IDs | Phase | Acceptance evidence |
| --- | --- | --- |
| Q1 | P2 | Prepare → slice → send → monitor is navigable without feature loss; no navigation dispatches commands |
| Q2 | P2 | Landing overview displays active and unfinished jobs and New job; each opens correct identity |
| Q3 | P2 | Compact cards show correct model, printer, progress, ETA and status in populated/error/empty states |
| Q4 | P2 | Stage bar retains job context; moving backward preserves work and invalidates dependent artifacts when needed |
| Q5 | P2 partial; P4 complete | P2 shows selected printer and available existing linked environmental summaries, not an empty placeholder. P4 builds on that panel with saved equipment links and full overlay/trend expansion; workshop Environment remains independently reachable. Regression-check P2 context when integrating P4 |
| Q6 | P4 | Confirmed sensor links inherit into jobs; per-job shared equipment does not overwrite saved printer links |
| Q7 | P4 | Unplaced U1/Carbon markers imply no position; positioned markers survive resize/restart and image revision handling |
| Q8 | P2/P5 | Owner-reviewed populated/empty/stale/error screenshots at agreed desktop/mobile sizes; no clipped values or overlapping labels; keyboard/screen-reader checks |
| Q9 | P3 partial; P4/P5 complete | P3 is not Q9 closure. Isolated-profile mobile-only onboarding with desktop never running, restart/suspend/relaunch and backend-outage cases cover the P0 command × model/firmware × route × desktop-off/online/offline matrix. Full acceptance also requires P4/P5 inventory/environment/care and synchronized projects; no desktop editor replication |
| Q10 | P2 | Every advanced setting reachable; expanded group preference survives restart |
| Q11 | P2/P3 | Compact review expands issues; blocking conflicts cannot be acknowledged away; warnings require explicit acknowledgement where configured |
| Q12 | P2/P3 | Completion advances next job to Ready and notifies but never starts it; concurrent queue edits preserve order |
| Q13 | P4 | Routine/actionable notification preferences work per printer/event; duplicate delivery does not duplicate alerts; acknowledgement is not resolution |
| Q14 | P4 | Profile range/assignment/override changes are versioned; changing a profile never actuates equipment |
| Q15 | P4 | Brief crossings do not notify; sustained contiguous evidence does; gaps and suspended collectors cannot prove recovery |
| Q16 | P4 | Stale status and coverage update without new samples; opt-in loss alert fires only after configured timeout |
| Q17 | P4 | Measured/estimated quantities are distinguished; retrying completion cannot double-consume a spool |
| Q18 | P4 | Explicit and hardware-proposed moves require correct confirmation; conflicting exclusive locations cannot silently coexist |
| Q19 | P4 | Explicit drying session retains spool/equipment/readings/notes; no automatic dryer command or dry-filament certification |
| Q20 | P1/P2 | Saved project revisions and immutable job snapshots remain distinct through edit, delete/archive and reprint |
| Q21 | P2 | Reprint creates a new identity; copied assignments and changed conditions are reviewable; old history unchanged |
| Q22 | P3 | Supported recovery actions and advanced controls are reachable; alert acknowledgement never resumes printing |
| Q23 | P3 | Fleet availability/current job/progress/conditions and filters agree with source observations, including disconnected state |
| Q24 | P3 | No feed opened by overview alone; explicit open/full view/multi-view lifecycle tested; camera failure leaves job status independent |
| Q25 | P3 | Motion/Temperature/Filament grouping exposes every supported mobile/desktop command and expandable advanced controls |
| Q26 | P3 | Routine/disruptive/unsafe command classes enforced at dispatch; changed state invalidates stale confirmation |
| Q27 | P3 | Disconnection disables commands and timestamps last state; reconnect refreshes without replay; lost-ack and competing-controller tests pass |
| Q28 | P1/P2 | External print gets one origin-tagged record across reconnect; unavailable provenance stays unknown |
| Q29 | P1/P2 | Machine completion does not set physical success; non-blocking assessment remains optional and separately auditable |
| Q30 | P2 | Saved preferred printer is evaluated first; alternatives appear only when unsuitable/unavailable; unknown compatibility is explicit |
| Q31 | P2 | Plates retain stable identity and independent assignments/attempts; aggregate progress distinguishes physical assessments |
| Q32 | P2 | New preset version is offered as a reviewable diff; no silent changes to saved settings or prepared/queued/historical files |
| Q33 | P2 | Crash recovery preserves edits/paint/layout/settings; recovered draft does not replace explicit Save or history |
| Q34 | P2 | Tools use consistent side panel and central plate; all existing advanced actions remain discoverable |
| Q35 | P2 | Summary exposes estimates/issues and readily accessible layer/feature/speed/material inspection without dispatch |
| Q36 | P5 | First-run paths reach printer/project quickly; inventory/environment setup remains optional and accessible later |
| Q37 | P5 | Explicit AI invocation previews changes; accept/adjust/discard work; undo after acceptance restores original geometry/paint/settings separately from discarding preview; no-AI/provider-outage paths complete |
| Q38 | P5 | Care records/calibration/reminders are printer-specific, provenance-labeled and nonblocking for overdue maintenance alone |
| Q39 | P5 | Resizing/collapse/reorder/filters persist without hiding identity, warnings or freshness; restore defaults available |
| Q40 | All | Milestone acceptance shows P1/P2 foundation before broader delivery; no requirement disappears into an untracked backlog |

## Migration and release evidence

Retained constraints have their own acceptance gates in addition to Q1–Q40:

| ID | Phase | Acceptance evidence |
| --- | --- | --- |
| C1 Optional mixed manufacturers | P4/P5 | No-sensor startup has zero environmental I/O; mix two provider fixtures in one group without requiring a vendor account, Home Assistant, MQTT or another named service |
| C2 Equipment visualization | P4 | Compact S4 live corners/averages/ranges/trends verified; arbitrary position counts supported; U1/Carbon placement evidence follows Q7 |
| C3 Hardware operating validity | Separate hardware approval before integration claims | Published sustained operating/accuracy evidence at 70°C plus controlled physical qualification; no maximum-rating substitution, purchase or unqualified recommendation |
| C4 Collection lifecycle | P4 | Desktop continues after minimize/app switch until Stop/exit; Android background BLE not introduced; suspension is a visible gap, not healthy continuity |
| C5 Preservation and task separation | P1–P5 | Hash/semantic comparison and restore tests on copies; Play/Razr task never used as proof of new planned features |

Q9 also requires mobile-only onboarding in an isolated test profile with desktop never running, plus restart/suspend/relaunch and backend outage cases. Do not factory-reset or clear the owner's normal phone to run these tests. Q24 requires bounded session-count/resource profiling, per-camera pause, view-exit/background teardown and no effect on environmental or printer observation lifecycles.

Additional explicit negative tests: destroy or corrupt a synthetic command epoch store while an attempt is in flight, then request competing dispatch; the affected route must fail closed for new conflicting actions until reconciliation, never reset its epoch and proceed. Present an expired sync cursor with an edit to a deleted entity; require reconciliation against deletion authority before accepting shared writes, with no resurrection and with unsynchronized draft content recoverable. These tests are P1/P3 gates; no sync activation or command implementation is allowed before the corresponding P0 contract is frozen.

First inventory real schema versions, legacy files and optional modules without exposing credentials. Create hash-only inventory and approved backups, then migrate copies through versioned, idempotent importers. Preserve original IDs through mappings, unknown manifest fields, geometry/paint/settings, project files, printer configurations, sensor names, history and spool records. Never automatically merge ambiguous printer identities. Restore rehearsal must include a failure midway through migration; do not promise binary downgrade compatibility across new schemas.

For each authorized implementation milestone: exact source/artifact provenance; focused and full required tests on GTHost; contract/property/fault-injection tests; supported vendor/platform matrix with conditional skips visible; independent reviewer findings and dispositions; installed-app visual/runtime evidence; pre/post data-preservation comparisons. Confirm device model/serial before device work. Production hardware commands, service deployment and releases require applicable owner scope. Build success, mocks and screenshots do not prove physical commands or sustained sensor accuracy.

Proposed performance budgets to ratify in P0: responsive input during slicing/sync, bounded camera count/memory, bounded telemetry/history queries and no blocking file/network work on UI threads. Establish numeric budgets on supported devices before using performance as an acceptance gate. Define offline/storage-full/quota/revocation/clock-skew behavior before implementation, not after happy-path demos.

## Risks and mitigations

| Risk | Consequence | Mitigation and proof |
| --- | --- | --- |
| Local IDs mistaken for shared identity | Wrong-printer association or commands | Explicit mapping/confirmation, dispatch identity checks, cross-device collision tests |
| Lost acknowledgement or competing controllers | Duplicate or unsafe actuation | Single route per attempt, fencing and state reconciliation; never claim vendor-independent exactly-once |
| Mobile independence confused with always-on sampling | False monitoring/alert assurances | Explicit collector lifecycle and desktop-off/mobile-suspended evidence; D1/D2 |
| Sync overwrites project or inventory edits | Data loss and incorrect stock | Revision conflicts, immutable artifacts, residence transactions, recovery branches and partition tests |
| Prematurely collapsing job status/outcome | False success/failure reports | Separate machine state, connectivity, camera state and user outcome |
| Existing application regressions during extraction | Lost features or damaged data | Incremental repositories/adapters, migration copies, parity inventory and installed regression gates |
| Sensor ceiling mistaken for operating accuracy | Unsafe replacement recommendation | Manufacturer operating envelope plus physical validation; no new hardware claims from UI tests |
| Scope and infrastructure cost growth | Late delivery or unsustainable service | Phase gates, D1–D4, storage/camera budgets, no automatic video retention |
| Asset/vendor/API restrictions | Unshippable overlay or integration | Current primary documentation and licensing review before assets/protocols ship |
| AI/provider leakage or unavailable service | Privacy loss or blocked workflow | Explicit assistance and data consent; core workflows independent; provider outage tests |

## Accepted architecture directions

The owner completed the four point-and-choose decisions. No re-selection of D1–D4 is required; detailed technical design and numerical policies must conform to them.

D1/D2 select mechanisms within fixed Q9 independence and desktop-monitoring requirements. They cannot remove desktop-off mobile supported controls or desktop monitoring across minimize. A choice incompatible with those requirements requires an explicit baseline amendment; it is not an ordinary architecture option. Continuous collection with every client inactive is separate from foreground mobile usefulness.

| ID | Accepted direction | Consequence and boundary | Detailed planning |
| --- | --- | --- | --- |
| D1 | Hosted-first with supported local access and optional independent connector | Cloud cannot directly reach private LAN or BLE; desktop is not required. Future self-hosting is not a launch promise | Provider/region and route authority proposal in P0 |
| D2 | Optional explicitly enabled independent collection in roadmap | App-only collection remains supported; no mandatory collector for core NIA; no Android background BLE approval | Collector lifecycle, outage buffering and consent in P0/P4 |
| D3 | Single-owner workshops with multiple paired devices first | Secure identity, pairing/revocation and audit now; future sharing boundaries, not launch membership UX | Identity/threat model in P0 |
| D4 | Bounded cloud storage with explicit controls | Published quotas, configurable retention, warnings/export; no video recording by default or silent project/job/local-data deletion | Costed defaults require separate owner approval |

This sentence described the original 2026-10-19 gate. The later Owner-directed local-first transition permits reversible local P1/P2 development; it does not authorize activating a backend, purchasing hardware or migrating data.

Detailed P0 artifacts now develop the accepted directions. Pending choices concern provider/region, quantified service policies and route-specific limitations, not reopening the four product directions. P0 design completion and implementation permission are separate gates.

The P0 inventory checklist includes desktop queue serialization and `history.json`, ProjectLibrary paths/trash behavior, Android Room versions/migration chains, portable manifest versions/unknown fields, environment stores and optional integration references. Use sanitized synthetic fixtures representing those formats; do not commit user projects, credentials or raw private data. Inspect user data volumes only under appropriate scope and report aggregate/hash-only evidence.

For the deferred hosted/remote scope, retain the evidence-linked backend/account/sync/remote-control inventory (including the Owner-confirmed absence of a separate NIA service) and security-controls catalog mapped to threats: authentication/authorization, pairing/revocation, transport trust, update signatures, least privilege, rate/resource limits and command audit. Complete and independently review affected contracts before hosted or remote implementation. Validate confidential-data exclusion with synthetic canary values in test fixtures, not by seeking or exposing real credentials. An authority matrix must distinguish backend-committed records, client drafts/pending edits, printer-reported state and collector observations; caches cannot claim current physical state without freshness evidence.

P0 release design must preserve the existing signing/update trust chain, define monotonically valid platform versions, pin dependencies/toolchains and output manifests, and document supported upgrades and recovery without assumed downgrade compatibility. P5 evidence must include exact artifact hashes/signature verification, package identity, install-over-existing rehearsals and data-preservation results. Reproducibility must be measured before claimed; no claim that two native builds will necessarily be bit-identical.

## External contract references

- [Android Compose accessibility defaults](https://developer.android.com/develop/ui/compose/accessibility/api-defaults): native semantics and minimum touch-target guidance inform the proposed component acceptance gates.
- [HTTP semantics RFC 9110](https://www.rfc-editor.org/rfc/rfc9110.html), sections 9.2.2 and 13.1.1: conditional revision checks and retry semantics inform the proposed metadata API. They do not guarantee exactly-once physical printer actions.
- [Android Bluetooth background guidance](https://developer.android.com/develop/connectivity/bluetooth/ble/background): Bluetooth work is subject to background-execution constraints. Independent mobile operation is not proof of continuous background sensor collection. Platform integration details must be revalidated for the supported Android versions during P0.

# P0-A source inventory and requirement traceability

Planning evidence, 2026-10-20. Source anchor: `5d0a0cba568a2cdaf154bf86ce4ba03894a2b030` on `feat/engine-orca-2.5`. This is bounded source inspection, not an installed-app, hosted-service, device, or migration test. The Q1–Q40 baseline and accepted D1–D7 decisions remain authoritative; this inventory neither freezes F1–F6 nor authorizes implementation. Existing documentation changes and unrelated files were preserved.

## Inspected boundaries and evidence

The table names the actual repository sources inspected. SHA-256 identifies their bytes at inventory time; the commit alone does not identify uncommitted documentation. Paths are relative to the repository root. No private runtime stores or credential values were opened.

| ID | Source | SHA-256 | Observation and integration consequence |
| --- | --- | --- | --- |
| E1 | `settings.gradle.kts` | `14055b922a3b9c4eb997e14724cc58fdf0c29fa4c1a0d1f780d740f6ddcfecd1` | Android, desktop, shared domain/transport, adapters, project-format and environment modules are included. No NIA hosted account/sync module is listed. |
| E2 | `project-format/src/main/kotlin/com/nozzleitall/project/ProjectManifest.kt` | `038bbb4972b29f0ed3cdd985ed3e9df15d9a1d83a36151149e9ebe34e223f89c` | Canonical 3MF manifest has project ID/revision and unknown-field round trip. Plate entries use an index; shared stable plate IDs require a compatible mapping, not an index rewrite of originals. |
| E3 | `app/src/main/java/net/jamesjennison/klippercompanion/project/AppDatabase.kt` | `bd3a0d44259b12c4d16856cb8227283b7a4ce02f5f996b377d5bf9c75099ee24` | Android Room v9 has explicit migrations. Only exported schemas 7–9 were found; the P0 plan's fixture section requires schema-faithful 1–6 reconstruction before claiming upgrade coverage. |
| E4 | `app/src/main/java/net/jamesjennison/klippercompanion/project/Project.kt` | `cc319f7bc217cafc33abce2f076fc74c9cb65f02b81a321826527b5706c9a91a` | Android project/object/plate entities include stable plate identity, distinct from the manifest's index. |
| E5 | `desktop/src/main/kotlin/com/nozzleitall/desktop/projects/ProjectLibrary.kt` | `1bcbc92dc2108ed71f1742caff1fa2f864c589857fbc71fe55149c42e1e71ed3` | Local canonical project library has atomic save and trash/restore seams. Shared revision publication must preserve local save and recovery. |
| E6 | `desktop/src/main/kotlin/com/nozzleitall/desktop/queue/PrintQueue.kt` | `0819f77e578448e843ebbfcc56f8427d92985f1ace06b4b4edb10e0801cfb9e5` | Source inspection: class comment at lines 31–32 states the queue never starts a job; `load()` at lines 37–40 filters records whose copied file is missing. This was not behaviorally tested. Future import must read the raw index and retain such records as unavailable rather than accept the filtered view as complete. |
| E7 | `desktop/src/main/kotlin/com/nozzleitall/desktop/Fleet.kt` | `f6708b120ccbd1f96a0dfc73c41add5e44ce5932d10ac10a2243be7d926abecc` | Desktop owns local queue/history and notifies that a free printer is ready; human review/start remains the authority boundary. |
| E8 | `desktop/src/main/kotlin/com/nozzleitall/desktop/connector/LocalConnector.kt` | `c2954848f1b318ff7397675e95b4baea50660fa8ce84f61930583c48489f1cf2` | Browser-to-desktop bridge binds loopback and checks pairing/Host. It depends on the desktop Fleet; it is not an independent workshop backend or remote-control authorization service. |
| E9 | `printer-api/src/main/kotlin/com/nozzleitall/printer/Actions.kt` | `58fd73bf5868bce1a809dadac79e433bb11b5da2627ce5df1504d4f0caba93c1` | Local `ActionGuard` requires reviewed confirmation, re-reads state and blocks another action after an unknown outcome until reconciliation. A future remote executor needs its own durable attempt/epoch protection; this in-memory guard is not proof of cross-device safety. |
| E10 | `printer-api/src/main/kotlin/com/nozzleitall/printer/DeviceAdapter.kt` | `22b22b5d47e432760709c08cd50def5d1a7f7ca9a7bf953075723c2c5b6a6d9f` | Adapter/session boundary separates read-only status/cameras from upload/actions and keeps optional vendor-cloud adapters separate. Per-model/firmware capability evidence remains required. |
| E11 | `environment-api/src/main/kotlin/com/nozzleitall/environment/Contracts.kt` | `47b3278a3fb1bcc88bda69b8bcaf33dd9240ad307b1420e23d374fd99b588cbc` | Sensor bindings, placements, spool residence, qualifications and observation provenance are represented. These are local contracts, not synchronized-service proof. |
| E12 | `environment-core/src/main/kotlin/com/nozzleitall/environment/EnvironmentalHistory.kt` | `8b2f80b0c8e2e92d6d1a389005545e81e4bf9ae25487703e23586c2aae80991b` | Environmental SQL schema 1 records history/conflicts/gaps. Disabled monitoring/history must not be opened or migrated as a side effect of project sync. |

Additional bounded source fingerprints:

| ID | Source | SHA-256 | Observation |
| --- | --- | --- | --- |
| E13 | `web/src/storage/projects.ts` | `05b2a39507c8277a1b1354d42cc0f8cb93fe3d37ae7a82a61f47bf3e7d5a49f2` | Browser OPFS/IndexedDB project storage. |
| E14 | `web/src/app/state.ts` | `e6d51cdf84115c0dfd00232697b92da72453c51da5a86bd1ee65a8f616795b9f` | Browser local printer list. |
| E15 | `web/src/printers/connector.ts` | `be78dd3353af51c752c52b7ed8379f840a85cdcad311c7082d247dcf63f89914` | Optional loopback desktop bridge client. |
| E16 | `site/index.html` | `5765faeaa1939978663530bad41b8dd7078207ec19152a7944a65a0481e10a11` | Current account-free product copy. |
| E17 | `site/privacy/index.html` | `76960aa8e5cb09c5346eccd03d2d2f4dc437b32f502b4397fce92bc4e7f0acad` | Current account-free privacy copy. |
| E18 | `web/src/design/glossary.ts` | `36639d63fdc00efca513eeeb2847309b721544685adaf7948c47cc0d1686b63a` | Current local/no-account description. |
| E19 | `infra/ai/README.md` | `b5d54325b362b08cb64cd67eb252f601aff07d4bfb948c24724b19222a663efd` | Separate private AI evaluation described by its README. |
| E20 | `app/src/main/java/net/jamesjennison/klippercompanion/AutoPaintDialog.kt` | `b8c08b209ad86547b308b5a1b0f0f2ac5b182250584085637bf931be346e6bcd` | Current Android AI Auto-paint dialog. |
| E21 | `app/src/main/java/net/jamesjennison/klippercompanion/AutoPaint.kt` | `89157374fe5e71a1ab20fd724d9124d415e43f11dfb72dd58f78313c6238b51d` | Current Android AI Auto-paint function source. |
| E22 | `app/src/main/java/net/jamesjennison/klippercompanion/ProjectEditorScreen.kt` | `16d3682ba75432e6a1b8c644d5a6c0ad8eac164d7a2a657570ff97aa8439ae6d` | Editor invokes `AutoPaintDialog` at line 838 and exposes the action at line 867; this is source reachability, not installed-app proof or an approved review-before-Apply flow. |

`infra/testgrid-inbox` and `site/mmf-auth` were identified by path but their contents were not inspected for this NIA account/sync inventory; no absence claim depends on those directories. E1/E8/E13–E15 do not establish an NIA account/sync backend. The Owner confirmed on 2026-10-20 that **no separate NIA service exists**. This reconciles the known separately maintained service inventory for P0-A; it is an Owner statement, not independent inspection of external infrastructure or proof that no undeclared service is running. Any newly discovered source or deployed authority must be reconciled before a hosted contract is frozen.

Current public copy in E16/E17, plus E18, describes the current account-free/local product. Q9 selects a future shared backend. Update and review that copy and privacy explanation before any launch of the account/sync product; this inventory does not change the current public site.

## Contract handoffs exposed by the inventory

These are named **later planning deliverables**, not P0-A implementation claims or approved schemas.

| Handoff | Required content and unresolved outcome | Acceptance gate |
| --- | --- | --- |
| P0-B queue importer | Source is `<desktop data>/queue/queue.json` (E7 line 68; E6 line 35), not `PrintQueue.load()`'s filtered view. `QueueItem` fields are `id`, `name`, `fileName`, optional `printerId`, `toolheadMap`, `addedAt`. Define a destination unavailable-file state and stable source-ID mapping without silently deleting, dispatching, or auto-starting a missing-file record. Distinguish missing copied file from an explicit queue removal using raw-index presence, not file existence alone. | P1 synthetic raw-index fixture retains missing-file ID/order, marks it unavailable, and is idempotent on rerun; P2 Ready/Start excludes it until repaired and reviewed. |
| P0-B plate identity | E2's manifest index and E4's stable plate ID need a versioned source-project/index → stable-ID mapping. Specify duplicate-index collision and one-sided orphan handling as explicit conflicts while preserving original 3MF bytes/indices. | P1 synthetic round trip and collision/orphan fixtures; P2 distinct plate/job progress. |
| P0-C route/attempt authority | The `NIA_P0_DETAILED_PLAN.md` **Command authority and connectivity modes** section proposes one designated executor, route handoff, persistent `Dispatching`, `OutcomeUnknown`, reconciliation and bounded deadlines. F5 remains an Owner policy gate. P0-C must turn these into a per-route contract with attempt ID/epoch, owner, restart/partition/lost-ack transitions and unsupported interrupt behavior. | P3 cannot pass Q26/Q27 until the P0-C/F5 dispositions exist and one artifact-backed fixture per transition proves no blind replay or competing dispatch. |
| P0-C connector and hosted trust policy | E8's loopback/Host/pairing source is an existing local boundary, not proof against every browser-origin/DNS-rebind case. Define allowed origins/endpoints and typed operations; do not assume its current checks are sufficient for a future remote route. Review hosted operator/support privilege and cross-workshop data access as distinct threats before choosing access policy. | P3 negative SSRF/rebind fixtures reject unauthorized destinations, with exact route and source/build evidence; hosted privilege tests require their own access-denial artifact. |
| P0-D/P4 environmental consent | E12's disabled-store non-access is a requirement. Define an explicit authorization record and a pre-open check that can determine disabled state without opening the history store; no project sync or generic migration grants this consent. | Synthetic disabled-store sentinel remains unopened and byte-identical during project sync/migration; explicit history action has a separate recorded authorization. |
| P5 launch copy | E16–E18 describe today's local/account-free product. Product/privacy copy review and Owner release disposition must precede any launch of Q9 hosted accounts/sync. | Release checklist blocks publication until revised copy and privacy explanation have a recorded Owner outcome. |

## Q1–Q40 traceability

Each row maps the approved requirement to a concrete existing seam or a known gap, then to the proposed future acceptance gate in `NIA_ARCHITECTURE_AND_PHASED_PLAN.md`. All gates are **UNTESTED**. `P0` means a proposed contract dependency, not a delivered phase. The interaction and complete-desktop slicer documents add detail without replacing these Q rows.

| Q | Existing seam or gap | Contract or acceptance dependency |
| --- | --- | --- |
| 1 | Desktop job flow and E7/E9 | P2 stage navigation; no navigation dispatch |
| 2 | E7 queue/history | P2 Jobs overview and identity |
| 3 | E7 printer/job state | P2 compact cards, empty/error/stale |
| 4 | Desktop workflow | P2 retained context and artifact invalidation |
| 5 | E11/E12 environment | P2 linked summary, P4 full context |
| 6 | E11 binding/placement | P4 inherited versus job-specific links |
| 7 | E11 position | P4 marker placement/image revision |
| 8 | Current UI surfaces | P2/P5 visual/accessibility evidence |
| 9 | E1/E8/E13–E15 contain no hosted sync; Owner confirms no separate NIA service | P0 account/sync/route contracts; P3 partial, P4/P5 full mobile-only evidence |
| 10 | Desktop settings UI | P2 advanced settings reachability |
| 11 | E9 local confirmation | P2/P3 readiness review and blocker semantics |
| 12 | E6/E7 no auto-start | P2 queued Ready, explicit Start, concurrent edits |
| 13 | E11/E12 event provenance | P4 preference and delivery dedupe |
| 14 | E11 bindings; no shared profiles | P4 versioned alert profiles/overrides |
| 15 | E12 observations/gaps | P4 sustained threshold evidence |
| 16 | E12 observation freshness | P4 stale/loss states without new samples |
| 17 | E11 spool residence | P4 measured/estimated use and idempotence |
| 18 | E11 spool residence | P4 exclusive moves/conflict confirmation |
| 19 | E11 environment/equipment | P4 explicit drying session, no dryer actuation |
| 20 | E2/E4/E5 project stores | P1/P2 saved revision versus immutable job snapshot |
| 21 | E6/E7 history | P2 reprint new identity and current review |
| 22 | E9/E10 command boundary | P3 supported guided recovery/controls |
| 23 | E7/E10 fleet status | P3 fleet freshness, origin and filters |
| 24 | E10 camera endpoints | P3 on-demand resource lifecycle |
| 25 | E9/E10 actions | P3 grouped controls/capability matrix |
| 26 | E9 in-memory guard | P0-C durable route/attempt contract and F5 owner policy; P3 dispatch blocked until approved contract and tests |
| 27 | E9 unknown outcome | P0-C reconnection/attempt contract and F5 owner policy; P3 lost-ack tests blocked until approval |
| 28 | E7 local history | P1/P2 external origin and dedupe |
| 29 | E7 history | P1/P2 machine versus physical outcome |
| 30 | E10 printer capability | P2 preferred printer and alternatives |
| 31 | E2 index versus E4 plate ID | P0 identity map; P2 plate/job progress |
| 32 | Existing settings/presets | P2 reviewed version diff; no silent replacement |
| 33 | E5 atomic local save | P2 crash draft versus explicit Save |
| 34 | Desktop Prepare UI | P2 editor tools and discoverability |
| 35 | Desktop Slice UI | P2 summary/toolpath inspection |
| 36 | Current setup UI | P5 onboarding; optional environmental setup |
| 37 | E20–E22 Android AI Auto-paint source seam; desktop proposal | P5 explicit preview/apply/undo and outage paths; separate slicer acceptance |
| 38 | E10 printer identity | P5 printer-specific Care provenance |
| 39 | Current UI surfaces | P5 persisted layout with critical state visible |
| 40 | No cross-phase Q/C evidence index identified in E1–E22 | P1–P5 audit: each Q/C ID has a phase, artifact reference and disposition before completion |

Retained environmental constraints C1–C5 remain separately traced in the phase plan. The selected complete desktop slicer capabilities are separately enumerated in `NIA_DESKTOP_SLICER_SCOPE_AND_ACCEPTANCE.md`; Q34/Q35/Q37 alone do not close that broader gate.

Q8/Q39 use the parent phase plan's interaction/accessibility gates: proposed viewport fixtures, keyboard/focus and TalkBack/desktop assistive-technology checks, non-color status, and applicable WCAG 2.2 AA contrast targets. Q40's named audit is also defined there. P0-A records dependencies; P0-E supplies wireframes, while installed-app acceptance remains a later phase gate.

## Security controls and preservation gates

This catalogs **proposed or existing** controls against the P0 threat model; it does not assert the hosted controls are implemented. The detailed threat/acceptance matrix remains in `NIA_P0_DETAILED_PLAN.md`; P0-C is the named route/security contract package. Every future proof below needs a retained artifact index entry with exact source/build, fixture ID, command/test result, and limitations. These are proposed pass criteria, not executed tests.

| Threat / loss mode | Existing evidence | Required contract and proof before affected implementation acceptance |
| --- | --- | --- |
| Cross-workshop data access | No hosted service in inspected repository (E1/E8/E13–E15); Owner confirms no separate NIA service | Server-side ownership and scoped grants; substitute another workshop's entity/blob ID in read/write/download fixtures and retain denial/no-disclosure assertions |
| Lost account/device, pairing hijack | E8 local pairing only | Revocable sessions, single-use pairing, expiry, F5 offline limit; retain fixtures proving replay/expired/wrong-workshop pairing and online revocation deny control |
| Duplicate or stale physical command | E9 local confirmation/reconcile | P0-C durable attempt/epoch and one executor per route; retain partition/reboot/lost-ack fixtures proving no automatic replay or competing dispatch, with unknown outcome visible |
| Connector used as network proxy | E8 loopback boundary, E10 typed adapters | Typed operations and endpoint policy; retain SSRF/DNS-rebind fixtures proving unapproved destination/generic proxy requests are rejected |
| Malicious project/archive and missing blobs | E2/E5/E6 | Bounded isolated import and digest verification; retain hostile 3MF fixtures proving no publish/traversal/overrun; raw-index fixture retains missing-file queue record unavailable |
| Forged/stale sensor observations, duplicate alerts | E11/E12 provenance | Collector binding, clocks, coverage and authority epochs; retain stale/partition fixtures proving no fresh reading or second actionable episode is inferred |
| Quota race or tenant starvation | No hosted reservation lane in E1/E8/E13–E15 | Atomic reservations and separate control lane; retain concurrent/saturated-tenant fixtures proving no quota overcommit or cross-tenant command starvation |
| Backup/support disclosure and corrupted migration | E3/E5/E12 local stores | Least privilege and isolated restore; retain synthetic-copy hash/semantic baseline, injected-failure log and proof old authoritative store remains recoverable |
| Supply-chain or capability mismatch | E10 adapter boundary | Pinned/signed artifacts and model/firmware capability records; retain wrong-signature/identity and unsupported-route fixtures proving rejection |
| Accidental trust/data coupling to auxiliary site services | E19 and uninspected `infra/testgrid-inbox`/`site/mmf-auth` paths | P0-C records these as separate, unqualified boundaries; any proposed reuse needs a source and credential-custody review, with a test proving NIA account/sync requests cannot inherit auxiliary service authority |

Migration source list for P1: canonical project files/unknown fields (E2/E5), Android Room versions and entities (E3/E4), the **raw** desktop `queue.json` and history files (E6/E7), printer identities/configuration (E10), and explicitly authorized environmental history only (E11/E12). Android upgrade claims for versions 1–6 require schema-faithful historical reconstruction and synthetic migration-chain fixtures; checked-in exports alone cover only 7–9. Import must not use `PrintQueue.load()` as its queue source: it filters records whose copied file is absent. A synthetic import fixture must retain such a record with its original identity and an unavailable-file state; a missing blob is not evidence that the user intentionally removed the queue record. Record source version, file digest, entity counts and ID mappings on **copies** before import. No migration, fixture execution, backup, build or hardware action was performed for P0-A.

## P0-A result and next gates

Repository source seams, Q1–Q40 traceability, threat/control dependencies and preservation risks are inventoried. The Owner confirmed that no separately maintained NIA service exists. The uninspected auxiliary paths remain a P0-C boundary check before any proposed reuse; they are not treated as NIA account/sync authority here. F1–F6, provider/region, exact vendor/firmware route evidence, runtime/security acceptance and P1 authorization remain Owner or later-phase decisions. This document is a planning deliverable, not P0 freeze or release readiness.

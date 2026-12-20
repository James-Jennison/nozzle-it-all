# NIA detailed P0 architecture proposal

**Current status:** [Owner-directed local-first P0 transition, 2026-10-21](handover/NIA_P0_LOCAL_FIRST_TRANSITION_2026-10-21.md).
The cloud-inclusive proposal below remains a deferred design reference, not a
blocker to local P1/P2 code. Earlier approval-status text records its own date.

Historical approval status: [2026-10-20 Owner record](handover/NIA_P0_OWNER_APPROVAL_2026-10-20.md) accepts F2/F6 private-pilot values and F5’s 24-hour maximum, F1’s 25-workshop planning envelope, F3/F4 qualification directions and the planning visual direction. The [2026-10-21 F5 decision](handover/NIA_P0_F5_OFFLINE_CLASSES_APPROVAL_2026-10-21.md) accepts qualified offline Pause and Cancel only; route-specific proof remains open. Detailed visual acceptance, cost ceiling and host/provider/relay qualification remain open for affected work. These earlier decisions alone did not freeze the cloud-inclusive P0 scope or authorize P1; the later local-first transition above changes the local implementation-entry boundary only.

Historical planning status, 2026-10-19. Authority: [Q1–Q40 and accepted D1–D4](NIA_PRODUCT_BASELINE.md). This is a design specification, not implemented API/schema or completed runtime validation. The later local-first transition permits reversible local development, not execution of this cloud-inclusive proposal. The [phase plan](NIA_ARCHITECTURE_AND_PHASED_PLAN.md) retains all 40 acceptance rows; the [cost proposal](NIA_STORAGE_COST_PROPOSAL.md) contains numerical policy candidates requiring owner approval before affected spending.

## Architecture recommendation

D5 supersedes database reuse: plan a dedicated 2 GB UpCloud PostgreSQL service for the private pilot, with proposed 30 GiB disk and single-node Developer compute. Existing databases remain untouched. Reuse of an existing UpCloud application host still requires capacity qualification. Use distinct runtime/migration/backup roles, bounded connections, tenant authorization and isolated restore targets. The [pilot cost and recovery plan](NIA_UPCLOUD_PILOT_COST_AND_RECOVERY.md) defines owner-accepted daily snapshot recovery across 30 days beyond the native three-day PITR window. The production upgrade gate remains unchanged; this does not authorize provisioning or reduce production recovery requirements.

Retain Kotlin/Compose clients, canonical 3MF and existing adapters. Propose a Kotlin modular service with a transactional relational database and replaceable private bulk-file storage; D7's accepted pilot direction is server disk, while S3-compatible storage remains a later option subject to an Owner decision. PostgreSQL and HTTPS JSON are candidate technologies, not an owner-selected hosting vendor. Begin with one deployable backend plus independently supervised workers, not a fleet of microservices. Keep identity, projects/jobs, commands, inventory, observations and billing/quota boundaries distinct inside it. The proposed P0-B wire shapes and invariants are in [NIA_P0B_DOMAIN_SYNC_CONTRACT.md](NIA_P0B_DOMAIN_SYNC_CONTRACT.md); they are not a frozen implementation contract.

Desktop performs model editing, painting and slicing locally. Mobile is an operational companion with synchronized prepared files, supported direct/remote controls and on-demand cameras. No cloud slicing, marketplace, video recording or compulsory third-party sensor ecosystem is added. Environmental collection and synchronization each require explicit enablement. A connector can host the optional collector, but control capability and sensor-collection consent are separate.

## Current capability inventory

The bounded, hash-anchored P0-A source inventory, Q1–Q40 traceability and security-control catalog are in [NIA_P0A_SOURCE_INVENTORY_AND_TRACEABILITY.md](NIA_P0A_SOURCE_INVENTORY_AND_TRACEABILITY.md). The Owner confirmed no separately maintained NIA service exists; this source inventory cannot by itself freeze a hosted contract.

Source anchor: `5d0a0cba568a2cdaf154bf86ce4ba03894a2b030`, with pre-existing documentation changes preserved. No private runtime stores were opened. Exact repository-relative evidence below is source inspection, not a running-service claim.

| Boundary | Source evidence | Reuse and gap |
| --- | --- | --- |
| Platforms/modules | `settings.gradle.kts` | Desktop/Android/domain/transport/adapters/project-format/environment modules exist; no hosted-backend module listed |
| Project envelope | `project-format/src/main/kotlin/com/nozzleitall/project/ProjectManifest.kt` | v1.0 envelope preserves unknown fields, project ID/revision; plate entries use index, so stable shared plate IDs need compatible mapping |
| Android persistence | `app/src/main/java/net/jamesjennison/klippercompanion/project/AppDatabase.kt`, `Project.kt` | Room v9, explicit migrations 1–9; project/object/plate entities exist; preserve rather than replace destructive schemas |
| Desktop projects | `desktop/src/main/kotlin/com/nozzleitall/desktop/projects/ProjectLibrary.kt` | Canonical project-file repository; wrap with versioned application interface |
| Queue/history | `desktop/src/main/kotlin/com/nozzleitall/desktop/Fleet.kt`, `queue/PrintQueue.kt` | Fleet owns history.json and queue store; queue.json indexes copied G-code; no automatic start. New importer must retain missing-file records as unavailable rather than silently lose them |
| Existing connector | `desktop/src/main/kotlin/com/nozzleitall/desktop/connector/LocalConnector.kt` | Loopback-only browser bridge, dependent on Fleet; does not meet independent workshop-host requirement. Preserve its trust boundary; do not expose it to LAN/internet |
| Adapter subprocess bridge | `printer-api/src/main/kotlin/com/nozzleitall/printer/external/AdapterServer.kt` | Streams-based helper protocol and vendor-account seam; not NIA hosted account management |
| Environment | `environment-api/src/main/kotlin/com/nozzleitall/environment/Contracts.kt`, `environment-core/.../EnvironmentalHistory.kt` | Bindings, positions, residences, observations and qualification records; SQL schema1 entities/events/conflicts/gaps. Reuse provenance; no automatic disabled-store opening/migration |
| Hosted accounts/sync | Module inventory and bounded searches of tracked Kotlin sources for backend/server/auth/sync constructs | No complete NIA hosted account/sync service identified in the inspected repository. This does not prove absence outside it; infrastructure discovery is not authorized here |

Before implementation freeze, reconcile any separately maintained backend with these contracts. Read-only infrastructure discovery is partially completed; the source-inventory table above describes its earlier inspection scope. P0 deployment dependency order is: dedicated 2 GB DB and daily private-pilot recovery selection (accepted D5) → region and application-host qualification → disk and backup quote → owner acceptance of full budget and remaining policies → implementation authorization. P1 remains separately gated. Public launch additionally requires the production upgrade gate in the linked pilot plan.

## Trust and deployment topology

```text
Desktop local creation           Mobile operations
         |                              |
         +---- account + record API ----+
                         |
       Hosted modular service + transactional database
       private immutable objects / quotas / activity delivery
                         |
          outbound authenticated connector session
                         |
       Independent workshop host ---- printer adapter ---- printer
                |
       optional enabled collector ---- sensor providers

Mobile on LAN ---- authorized local executor ---- printer
```

The cloud is authoritative for synchronized records, not physical truth. Printer observations are authoritative only for what the printer actually reports. A local draft is not a committed cloud revision. A receipt is not proof of completed movement or a successful part. Direct object downloads use short-lived, workshop-scoped authorization, not public buckets. Native authentication should use an external user agent and authorization code with PKCE; follow [RFC 8252](https://www.rfc-editor.org/rfc/rfc8252) and current [OAuth security BCP](https://www.rfc-editor.org/rfc/rfc9700). Select the identity provider only after account recovery, revocation, residency, pricing and export review.

Single-owner is per workshop, not one service-wide owner. Every request derives workshop identity from authenticated authorization; client-supplied IDs never establish access. Device/connector identities are separately revocable. Printer/vendor credentials stay in the appropriate protected local executor store unless a separately reviewed vendor route requires different custody; never put them in portable projects, generic sync, analytics or support exports.

## Domain contract v1 proposal

All shared entities have opaque UUID identity, workshopId, schemaVersion, committed revision and server commit time. Clients supply installationId + operationId for deduplication and baseRevision for edits. Server derives ownership. UUID is not an authorization check. Use UTC timestamps for display/history and monotonic elapsed time for same-boot continuity. Preserve measurement time as nullable when unknown.

| Aggregate | Required payload and constraints | Authority/conflict behavior |
| --- | --- | --- |
| ProjectRevision | projectId, revisionId, parentRevisionId, manifestVersion, blob digest, stable plate IDs, preset snapshots | Explicit Save creates immutable revision; concurrent edits become recoverable branches, never last-writer-wins |
| PreparedArtifact | digest, size, mediaType, projectRevisionId/plateId, slicing-input fingerprint, engine/config/profile revisions | Immutable; staged upload becomes usable only after verified size/digest and publication |
| PrintJob / Attempt | jobId, origin, artifact reference or explicit unknown, printerId, assignment snapshot; attemptId, machine state | Reprint creates new job; failed/repeated attempts stay distinct; printer observations never overwrite user outcome |
| Outcome | attemptId, unreviewed/success/partial/failed, notes, attachment refs, assessment revision | Explicit user assessment, revision checked; not inferred from machine completion |
| Printer / Route | confirmed shared identity, model/firmware, capability version, local identity aliases, route mode | Never infer device identity from address alone; dispatch rechecks identity and capability |
| Queue | printerId, revision, ordered job IDs, Ready state | Atomic reorder/assignment; availability does not trigger Start |
| Spool / Residence | material, color, measured/estimated remaining, source; location interval | Atomic close/open residence; one active location per spool; hardware suggestion requires confirmation |
| Consumption | attemptId, category, delta, estimated/measured source, correctionOf | Unique initial posting per attempt/category; corrections append, not duplicate subtraction. Offline entries are pending |
| DryingSession | equipmentId, selected spools, explicit start/end, notes, observation-window refs | No equipment command; retained coverage/gaps prevent claims of dryness |
| Sensor observation | collectorId, boot/session/sequence, eventId, binding revision, received/observed/measured times, values/unit/calibration, gap flags | Immutable raw provenance; server ingest time separate; historical late samples cannot establish current recovery |
| Placement / Equipment | asset revision, normalized x/y, view orientation, position name, validity interval | Unplaced values beside image; actual placement owner-confirmed; arbitrary position count |
| Alert / Activity | rule revision, coverage policy, state, episodeId, acknowledgedAt, resolvedAt | Acknowledgment and resolution separate; dedupe notification by episode/channel/device policy |
| Preset / Care / Preferences | immutable preset revisions, explicit applied revision; care provenance; per-device layout prefs | Offer preset updates; care overdue alone not block; preserve core status/identity placement |

Backend transactions own queue updates, residence changes, consumption posting and committed events together. Transactional outbox publishes only after commit. Binary object publication is staged: quota reservation → upload → checksum validation → DB commit referencing finalized object. Orphans may be garbage-collected only after expiry/reference reconciliation; deleting a project never implicitly deletes historical job metadata or referenced artifacts.

## API and synchronization contract proposal

Prefix `/v1/workshops/{id}` below is illustrative, not a deployed endpoint. Authentication and workshop authorization precede all operations. JSON errors carry code, safe message, requestId, currentRevision when permitted and retry guidance; never credentials/addresses in errors. Propose 1 MiB metadata requests, 500 events/page and 5 MiB observation batches, with explicit rejection and pagination; large files use streaming multipart upload.

| Operation | Request → response | Failure semantics |
| --- | --- | --- |
| GET `/snapshot` | Authorized scope → consistent snapshotId + cursor + paged entities | Expired snapshot requires restart; drafts retained |
| GET `/changes?cursor=...` | Cursor → ordered committed changes + next cursor | 410 CURSOR_EXPIRED requires reconciliation; do not accept stale writes first |
| POST `/mutations` | operationId, entityId/type, baseRevision, intent → committed revision/event | 409 revision conflict with recoverable intent; duplicate identical operation returns prior result; different payload same ID rejected |
| POST `/uploads` | size, digest, mediaType, intended reference → reservation/uploadId | QUOTA_EXCEEDED or unsupported type; reserve bytes atomically including concurrent uploads |
| POST `/uploads/{id}/finalize` | digest/parts → validated artifactId | Mismatch rejects publication; idempotent finalize, no partial file marked prepared |
| GET `/artifacts/{id}/download` | Authorized artifact → bounded scoped download grant | Deleted/revoked/unknown artifact rejected; expire grants promptly |
| POST `/printers/{id}/commands` | attemptId, command, expected identity/state/capability revision, explicit-action evidence, deadline → receipt | 202 means receipt only; conflicting/ineligible state rejected; no offline command outbox |
| GET `/commands/{attemptId}` | ID → dispatch/result/evidence state | Unknown stays unknown; querying must not redispatch |
| POST `/collectors/{id}/observations` | Authorized batch with sequences/provenance → accepted/duplicate/rejected IDs | Deduplicate by collector incarnation/event identity; future/invalid data quarantined from live rules |
| POST `/cameras/{id}/sessions` | Explicit view request → route/session/expiry | Unsupported/offline/quota errors affect video only; DELETE ends session |
| POST `/exports` | Scope → asynchronous export status/artifact | Available despite upload quota; no commands or collection implied |
| DELETE `/entities/{id}` | Expected revision + explicit deletion scope → tombstone revision | Reference handling shown before confirmation; never silently cascade job history |

Metadata sync is at-least-once delivery with idempotent commit, not exactly-once network delivery. A stable snapshot cursor divides initial state from newer events. Server revisions order writes, not client clocks. Proposed cursor validity is 30 days; retained tombstones 90 days, plus a durable dataset epoch. Clients older than the safe history window must adopt a fresh snapshot/epoch before submitting edits. Deleted IDs are not recreated as updates: an explicit new entity gets a new ID. Unsynced work is preserved as a draft for owner review.

Conflict policy: project changes branch; queue reorder and spool movement return conflict; cosmetic preferences can merge disjoint fields under documented rules; printer commands never merge. Local-only projects continue to save during internet outages. Synchronized records show last-sync time and pending intent, not a fabricated committed state. Downloaded prepared files remain distinguishable from cloud-only placeholders. No project file is counted available on mobile until local download integrity passes or a reachable authorized executor confirms it can fetch the exact digest.

The storage proposal is authoritative for proposed numerical windows; cursor validity and tombstone retention are independent. Same epoch and cursor age <30 days: incremental sync if retained; age ≥30 days: full snapshot before writes, even while tombstones remain. Any epoch mismatch or missing cursor history: full snapshot before writes. Age ≥90 days does not permit resurrecting IDs. Epoch changes after destructive dataset recovery/replacement or incompatible sync-history reset, not ordinary edits; reject in-flight mutations from the prior epoch with recoverable drafts. Metadata requests carry the acknowledged snapshot epoch/cursor as well as entity revision. Boundary fixtures cover 29/30/89/90 days and epoch mismatch. Numeric changes must update the storage policy and this contract together.

Reconciliation sequence: mark client MustReconcile and freeze submission; save pending intents separately; fetch/validate complete snapshot into staging; classify intents by stable ID; atomically swap local snapshot/cursor; present resolution queue; only then resume permitted writes using a server-issued snapshot acknowledgment bound to device/epoch/cursor. Server rejects old-epoch, expired acknowledgment or incomplete-session writes. Deleted/absent target edits become drafts; surviving queue/spool intents require renewed review against current revision; disjoint preference edits may be revalidated under the merge policy. Never silently replace baseRevision and replay an old intent. Printer commands are discarded as dispatch requests, retained only in audit, and must be explicitly reissued after current-state review.

Project branching: a revision-checked ProjectHead names the selected mainline. A concurrent save preserves its original parent, creates a branch descriptor and returns conflict rather than silently moving head. GET project branches lists all open branches deterministically. Explicit choose-head resolution moves ProjectHead under its own revision and closes, but does not delete, superseded branches. No automatic geometry merge is proposed. Referenced revisions stay retained; unreferenced closed branches enter owner-reviewed cleanup, with warnings at 10 open branches and the normal byte-quota thresholds. Every branch remains exportable; quota failure keeps the proposed save as a local recovery draft.

## Command authority and connectivity modes

A distributed lock cannot fence a legacy printer that does not understand it. Therefore propose stable, explicit route modes instead of opportunistic failover:

| Mode | Dispatcher | Desktop closed / cloud unavailable |
| --- | --- | --- |
| Connector-managed | One paired independent executor per printer, accepts authorized local and hosted intents | Desktop unnecessary; local paired mobile can reach executor during internet outage, subject to cached authorization validity |
| Direct-local | One explicitly designated mobile or desktop executor, persistent local command journal | Mobile can be designated independently of desktop; no remote cloud dispatch for this mode |
| Vendor-managed | Adapter-specific supported route | Availability/auth/offline semantics verified per vendor, never inferred |

Changing mode or executor requires explicit handoff, revocation/drain of the old dispatcher and reconciliation. When the old dispatcher is unreachable, do not automatically grant a competing executor. Proposed recovery UI explains the limitation and requires an adapter-supported isolation/recovery procedure; protocols without effective fencing cannot promise safe automatic takeover. This is a release risk to resolve per route, not permission to narrow mobile capabilities silently. Read-only observation remains separate. External vendor apps and printer panels are outside NIA's exclusion guarantee.

Within an executor: Requested → Validated → Dispatching → Acknowledged or OutcomeUnknown → Reconciled. Persist Dispatching before send. Crash after persistence/before send remains conservatively unknown if absence of send cannot be proven. Pre-send rejection/expiry is NotDispatched. Acknowledged describes protocol acceptance, not completed physical action. Explicit new commands cannot evade an unresolved equivalent attempt by choosing a new UUID. Use command-class conflict sets; a blanket mutex must not block a separately qualified stop/cancel path. No generic emergency bypass is assumed.

Proposed command intent deadline: 10 seconds for initial dispatch; revalidate once at dispatch, never spool for later execution. Device state freshness limit and firmware-specific readiness predicates belong to capability declarations; unsafe/unknown state disables affected actions. Account revocation is enforced at connected hosted dispatch checks; an already dispatched physical action cannot be recalled merely by revocation. Disconnected local cached authorization has a proposed 24-hour maximum and visible expiry. Immediate remote revocation and indefinite offline control cannot both be guaranteed. This bounded-offline policy requires explicit owner acceptance before freeze. Persist authorization expiry and command epochs independently of UI sessions. Use same-boot monotonic deadlines; after reboot or untrusted clock rollback, require re-established trusted expiry before commands, not a reset 24-hour allowance. Read-only cached state remains timestamped and available.

### Command conflict policy

Command conflict taxonomy for the generic policy: Motion (home/jog), Thermal (set temperatures), Extrusion, JobLifecycle (start/pause/resume/cancel), and ReadOnly. ReadOnly does not acquire the actuation gate. All actuation classes conflict by default; an adapter may explicitly qualify independent thermal/other pairs with state predicates and tests. Cancel/stop is not automatically preemptive: if an adapter has a tested separate interrupt path, dispatch it through that path while retaining the original attempt as OutcomeUnknown until evidence resolves it. Otherwise reject immediately with INTERRUPT_UNAVAILABLE and show the printer's physical/vendor recovery route; never silently queue it behind an unknown actuation. This limitation requires per-model owner release disposition. No command may bypass the policy solely because its UI label says emergency. Tests cover interrupt during Dispatching and OutcomeUnknown, independent qualified pairs, delayed acknowledgment and unsupported paths without asserting universal physical safety.

## Collector and alert lifecycle

Initial authority selection is explicit/static, not health-based automatic election. A missing collector shows degraded coverage; standby observers cannot promote themselves. An explicit authority transfer increments a server-committed rule-authority epoch, drains/revokes the old evaluator when reachable, loads persisted active episodes and suppresses new notification delivery until reconciliation. While old evaluator isolation cannot be established, hosted notifications stay suppressed for the affected rule; local-only indications may remain separately identified. Delivery dedupe key is workshop + rule + episode + channel, with persistent receipts; transport-level duplicate push presentation is not universally preventable. Each averaged position contributes only its selected source at that time. Transfer and partition fixtures must prove no double weighting or intentional duplicate episode dispatch.

Collector states: Disabled → explicitly Enabled → Starting → Collecting; failure becomes Degraded/Stopped; Stop releases owned resources. Reboot continuation is a separately displayed opt-in for the independent collector, not desktop autostart or Android background BLE. Pairing a connector does not start sensors. Disabled subsystems perform zero radio/network/history-store I/O.

Propose a 7-day or 1 GiB local observation buffer, whichever comes first, with warning at 80%; reaching its bound pauses durable recording and records a gap rather than silently overwriting. Live collection/alerts may continue with an explicit 'not recording' status if resources allow. Restart reports the gap and reconciles batch sequence; cloud acknowledgments permit confirmed uploaded-buffer reclamation. No automatic upload of pre-existing history without explicit consent. Multiple collectors may observe one sensor: preserve sources; choose an explicitly configured live authority to avoid double weighting averages or double alerts.

Local rule evaluation uses raw received samples, not cloud rollups. Unknown physical measurement age remains unknown. A gap resets pending duration and never resolves an active violation. Alert states Normal → PendingViolation → ActiveViolation → PendingRecovery → Normal; Unknown is orthogonal coverage state retaining active episode. Proposed freshness uses per-provider expected cadence plus tolerance, not one hard-coded interval for every manufacturer. Configure minimum group coverage; display included count and excluded stale members. Delayed uploads enrich history only. Only the designated rule evaluator issues an episode; failover reconciles before new notifications. Local alert evaluation does not guarantee offsite push delivery without internet; delivery status is explicit.

## Threat model and acceptance design

| Threat | Proposed control | Future acceptance evidence |
| --- | --- | --- |
| Cross-workshop access | Server ownership checks on every entity/object and scoped grants | Substitute IDs in read/write/download paths; no disclosure or mutation |
| Lost phone or stolen session | Protected credential store, short-lived sessions, rotating/revocable refresh grants, reauthentication for pairing/deletion | Revoke online device; offline expiry test; recovery does not silently restore revoked device |
| Pairing hijack | Short-lived single-use challenge, user-visible device identity confirmation, attempt limits | Replay/expired/wrong-workshop challenges rejected |
| Duplicate physical actions | Persistent single executor journal and route handoff; no command replay | Lost acknowledgment, reboot, competing intents, corrupted epoch all fail safely |
| Malicious archive/upload | Size/type limits, isolated parser, path traversal/zip-bomb controls, verified digest | Oversized/hostile 3MF and malformed metadata never published/executed |
| Connector abused as network proxy | Typed adapter operations, confirmed endpoint allowlist, no generic URL/tunnel API | SSRF/DNS-rebind/private-endpoint substitution rejected; owner discovery remains separately scoped |
| Forged/stale observations | Collector binding/auth, bounded clock policy, provenance and coverage | Future/duplicate/delayed sequences excluded from current alert proof |
| Quota races or denial of service | Atomic reservations, per-workshop/request limits, bounded workers | Concurrent finalization cannot exceed reservation; one tenant cannot starve control traffic |
| Backup or support disclosure | Encryption, least privilege, independent backup access, sanitized export | Synthetic secret-canary exclusions and restore isolation; no real secrets sought |
| Supply-chain compromise | Signed updates, pinned dependencies/artifacts, reviewed provenance | Reject wrong identity/signature and unsupported downgrade; no automatic bypass |

Encryption at rest/in transit is proposed; end-to-end encryption is not promised because server-side search/alerts require explicit design. Region, identity provider and support access policy remain owner-reviewed choices. Account recovery must not erase local projects or automatically authorize printer control on a replacement device.

## Migration and synthetic fixture specification

No migration script or fixture executable is created under this planning scope. The following is the required future test data design:

| Fixture | Input | Expected preservation and fault case |
| --- | --- | --- |
| M1 Canonical project | v1 manifest with unknown fields, two plates, material/paint settings | Unknown bytes/semantic fields preserved; stable plate map; missing blob explicit |
| M2 Desktop queue/history | Two distinct jobs sharing file digest; missing G-code entry; unknown printer alias | No hash-only collapse; missing file retained unavailable; confirm identity before dispatch |
| M3 Android schemas | Copies of synthetic v1–v9 databases with project/object/plate references | Each supported upgrade retains counts/references; no destructive fallback |
| M4 Environment disabled | Existing schema1 fixture, monitoring disabled | Store unopened/unchanged; separate explicit history migration cannot start scan |
| M5 Conflict/offline | Same spool moved twice, concurrent project saves, expired cursor editing deleted project | One committed residence; recoverable project branch; no resurrection |
| M6 Crash/quota | Stop after reservation/upload/DB commit; storage full; retry importer | Original remains authoritative until promotion; no duplicate history/consumption |

Protocol: hash/semantic baseline → copy → stage new store → validate all references/counts/content → atomic promotion → retain original recovery copy. Map source installation + original ID/version to shared IDs. A partially migrated store cannot become writable. On failure retain old store or read-only recovery; no automatic binary downgrade. Never run destructive fixtures against the owner's normal phone or desktop data.

Propose a durable migration journal with migrationId, source/target format, source digest, stage path and state (Copied/Staged/Validated/Promoted), plus a separately atomic active-store pointer. Exclusively fence application writes during final source snapshot/promotion. Startup opens for writing only the pointer target whose validated journal/digest agrees; pre-promotion crash resumes staging from the unchanged source, post-promotion crash uses validated target, ambiguous/corrupt pointer enters read-only recovery. Validate/fsync target and containing directory before pointer promotion; platform atomicity must be qualified. If original and target are both damaged, preserve both and offer verified backup recovery; do not claim automatic repair. Test every journal/pointer boundary and partial disk writes before migration acceptance.

Upload reservation states: Reserved → Uploading → Finalizing → Published, or Expired/Aborted. Finalize and expiry compete through one compare-and-set transaction; only one wins. Finalizing holds the reservation until verification succeeds or bounded failure cleanup completes. At quota, existing valid reservations may finish within reserved bytes; no size growth or new reservation is accepted. An expired upload cannot publish late parts; cleanup uses uploadId and excludes referenced objects. Separate bounded control/status workers and rate budgets from bulk upload/export workers; quota on file bytes never consumes the command lane's resource budget. Test race, stalled finalizer, orphan cleanup and per-tenant starvation.

Finalize also revalidates intended reference existence/revision. Deletion review includes active reservations; confirmed deletion cancels those reservations atomically with its tombstone. Finalization against a deleted/revised target rejects with REFERENCE_CHANGED and preserves recoverable local content. Publish transfers reserved bytes to used bytes exactly once; rejection/cancel/expiry releases reserved bytes exactly once; physical orphan cleanup is separate from logical quota accounting. Maintain separate command worker queues and reserved database connections, per-workshop admission limits before shared pools, and bounded ingestion/export capacity. Under overload reject/shed bulk work first; commands still fail explicitly if their own deadline/capacity is exceeded, never silently queue for later. Include saturated-tenant cross-workshop command tests in the future load suite.

## Interaction specifications

Text wireframes are layout contracts, not polished visual mockups or visual acceptance.

```text
DESKTOP JOB OVERVIEW
[Jobs] [Projects] [Printers] [Materials] [Environment]       [+ New job]
[Active job: preview | printer | status | progress | ETA | Camera action]
[Preparation draft: preview | stage | last saved | Resume]
Selected job: [Prepare > Slice > Send > Monitor]
              [central plate/preview] [tool panel] [printer/context summary]

MOBILE JOBS
[Account/workshop] [connection + sync status]
[compact active job] [prepared job] [draft project metadata]
[Jobs] [Printers] [Materials] [Workshop]
Printer detail: identity + state + progress + ETA
[Camera: tap to open] [Motion] [Temperature] [Filament]
[Pause/Resume/Cancel when supported] [queue/history/recovery]

EQUIPMENT DETAIL
[recognizable asset + confirmed position markers] [averages/ranges/coverage]
[temperature and humidity trends with gaps] [details/setup]
Unplaced U1/Carbon sensor: readings alongside image, not guessed inside it.
```

Required state fixtures: empty, loading, populated, stale, offline, permission denied, missing artifact, quota full, command unknown, conflict, collector stopped, font enlargement and narrow layout. Camera failure does not change job status. Destructive confirmation names target printer/job and returns focus predictably. Desktop tools and advanced groups remain reachable; mobile is not forced through modeling stages. Suggested initial performance budgets for later measurement: p95 local navigation response ≤100 ms excluding network completion, status render ≤250 ms after receipt, one mobile/two desktop concurrent camera sessions by default, connector session cleanup ≤30 seconds after lost view heartbeat. These are proposed budgets, not benchmark results; concurrency preferences may increase only within tested bounds.

## Capability qualification matrix

Create one row per exact model/firmware/adapter/route/platform and command class: status, upload, start, pause, resume, cancel, home/move, heating, extrusion, camera, recovery. Each row carries supported/unsupported/unknown with reason, safety predicates, dedupe/outcome-query behavior and evidence IDs. Initial candidate targets include the owner's U1/Carbon, but no family-wide support is inferred. Run desktop-off, local internet-outage, connector-outage and revoked-device variants. Unknown means unverified, not unsupported. P3 cannot claim full Q9 acceptance before P4/P5 dependencies pass.

## Work packages and planning gates

### Consolidated freeze decision register

D1–D4 remain ACCEPTED, not reopened. The entries below are narrower technical/policy choices; accepted portions and remaining subgates are governed by the linked 2026-10-20 approval record. Review them one at a time rather than treating this document as blanket consent.

| ID | Choice and proposed direction | Must settle before |
| --- | --- | --- |
| F1 | Pilot scale and full operating-budget ceiling; model 25 workshops first, obtain excluded-cost quotes before purchase | Procurement and launch budget, not permission now |
| F2 | Numerical quota/retention package: 10 GB files, opt-in 90-day minute buckets, 30-day trash + 30-day backup, ≥90-day deletion authority, 80%/95% warnings; no silent local/project/job deletion | Storage/sync freeze |
| F3 | Hosting/identity providers, data region, recovery and availability targets; price table is not vendor selection | Security/deployment freeze |
| F4 | Remote camera relay launch scope and measured allowance; present a relay-inclusive budget before accepting a total ceiling | Route/release scope and budget |
| F5 | Offline control authorization: accepted 24 hours maximum since last trusted authorization check, then fail closed; [qualified offline Pause/Cancel only](handover/NIA_P0_F5_OFFLINE_CLASSES_APPROVAL_2026-10-21.md); route-specific takeover limitations | Command/security freeze still needs trusted-clock, exact adapter/route and recovery qualification |
| F6 | Collector policy: explicit enablement, separate reboot-resume consent, 7-day/1-GiB buffer with visible recording pause, static authority transfer | Collector/history freeze |

Vendor/firmware capability gaps, unsupported stop paths and unresolved HIGH security risks require separate owner release dispositions, not automatic acceptance of F5. Technical schema choices remain reviewable proposals; the owner need not choose individual field names. F3's proposed recovery targets are in the storage proposal; they cannot be promised without funded and tested backup/restore mechanisms.

### Fixture and measurement acceptance details

Room schema export is enabled in `app/build.gradle.kts`; checked-in exports found under `app/schemas/net.jamesjennison.klippercompanion.project.AppDatabase/` cover versions 7, 8 and 9. Generate seeded synthetic 7–9 fixtures from those exports. Versions 1–6 require schema-faithful historical reconstruction/export and migration-chain comparison before their acceptance is claimed; do not invent schemas or report all nine verified from three exports. No fixture generation/build was performed in this planning task.

State-fixture acceptance: empty shows setup/new-job without hiding navigation; loading has progress/cancel where appropriate; stale/offline shows timestamp and blocks affected commands; permission denied provides bounded recovery without repeated prompts; missing artifact disables Start with a download/locate explanation; quota full keeps local Save/export and names the paused operation; OutcomeUnknown references the attempt and never offers blind retry; conflicts preserve both intents; stopped collector shows loss/coverage, not healthy status. Enlarged text/narrow layout preserve all actions without clipped values. Combined cases show both independent statuses: offline+quota-full retains local work, conflict+stale permits review but no stale actuation. Keyboard focus, meaningful screen-reader labels, non-color warnings and contrast criteria from the parent phase plan apply to every state.

Proposed performance measurement protocol: pinned build/device/configuration; 20 warmup then 100 measured navigation/state-render actions at each agreed viewport; calculate p95 of input-to-render and receipt-to-render separately. Camera qualification exercises 0/1/2 desktop and 0/1 mobile sessions plus one over-limit request, slow/disconnected streams, background/view exit and saturated bulk sync; reject excess visibly and verify cleanup deadline. These define future tests, not measured results. Higher concurrency requires a new measured supported profile. No stated percentile includes unbounded external-network transit.

| Package | Dependency | Design output and acceptance | Planning estimate |
| --- | --- | --- | --- |
| P0-A inventory and traceability | Baseline | Current seams above; all Q rows mapped in phase plan; separately maintained services reconciled | 1–2 engineer-days |
| P0-B domain/API and sync | A, D1/D3 | Proposed machine-readable schema, static fixtures and ownership, conflict, deletion and publication walkthrough in [P0-B contract](NIA_P0B_DOMAIN_SYNC_CONTRACT.md); Owner freeze and implementation still pending | 2–4 days |
| P0-C route/security | A, D1/D2/D3 | Per-route threat/authority matrix, pairing/recovery policy, vendor documentation validation | 3–5 days |
| P0-D storage/retention | B, D4 | [P0-D planning proposal](NIA_P0D_STORAGE_RETENTION_CONTRACT.md), formula-checked cost scenarios, bounded quota/backup/deletion cases and owner numerical choices; remaining policy subgates and runtime proof pending | 1–2 days |
| P0-E visual/accessibility | A–D | [30-state visual proposal](NIA_P0E_VISUAL_ACCESSIBILITY_PROPOSAL.md) and [local wireframes](wireframes/nia-p0e.html) cover populated/adverse states; detailed Owner visual acceptance and installed accessibility evidence pending | 2–4 days |
| P0-F independent review/freeze | A–E | [Owner decision and freeze packet](NIA_P0F_FREEZE_AND_OWNER_DECISIONS.md) gives F1–F6, residuals and a bounded proposed P1 scope; current-source Synthetic review and Owner dispositions pending | 1–3 days |

Total rough planning allowance 10–20 engineer-days from an unfrozen starting point, not remaining time, runtime proof or a delivery promise. Existing written work reduces effort but has not been timed against this estimate. P1–P5 calendar/cost estimates require per-vendor matrix and migration sizing; do not fabricate precision. Shared contracts must precede parallel feature work. Optional collector delivery is in P4 with P0 design now; current monitoring remains supported throughout.

The [2026-10-21 Owner-directed local-first transition](handover/NIA_P0_LOCAL_FIRST_TRANSITION_2026-10-21.md) closes P0 for local P1/P2 implementation entry. The earlier cloud-inclusive freeze checklist (fully specified hosted request/response schemas, exact remote-command capability, qualified host/identity/provider/region, detailed visual acceptance and remaining F1/F3/F4 subgates) moves to the corresponding cloud, command, UI and release gates. The planning artifacts remain proposals for those deferred capabilities; no runtime proof or hosted/service/device authority follows from this transition.

# P0 local-first transition — Owner direction, 2026-10-21

## Decision and scope

The Owner reaffirmed that cloud work is deferred and directed Codex to stop
holding the planning phase open for cloud decisions. In the current chat, the
Owner stated “we decided to defer on Cloud work” and directed that the work to
close planning be done. This sets aside the cloud-dependent P0 closure
checklist **only for local-first development entry**; the checklist remains in
force before affected future cloud/remote work.
P0's product and interaction decisions, source inventory, and reviewed planning
contracts are the starting baseline for local P1/P2 implementation. The
historical 2026-10-20 approval and F5 addendum remain intact; this record does
not retroactively turn their conditional approvals into runtime proof.

No additional Owner choice is needed to begin reversible local shared-job and
desktop job-workspace code. The deferred cloud features remain in product scope,
but their implementation and associated decisions are not prerequisites for
local code. This is a planning-phase transition, not acceptance of a completed
application, installation, printer command, service or release.

Local entry rests on the accepted Q1–Q40 product choices and locally applicable
D1–D4 directions, the bounded P0-A source inventory, the accepted planning
visual direction, this explicit
Owner scope correction, and independent review of this re-scoping. It does not
claim that F1/F3/F4, per-screen visual approval, hosted schemas, or physical
capability evidence passed. Those are listed below at their affected gates.
Accepted D5–D7 pilot hosting and storage directions remain recorded in the
[pilot cost and recovery plan](../NIA_UPCLOUD_PILOT_COST_AND_RECOVERY.md) for
the deferred cloud lane; they are not local development dependencies.

The exact planning sources used for this transition are identified below.
These hashes identify document bytes, not implementation or runtime proof.

| Existing authority/evidence | SHA-256 |
| --- | --- |
| [Product baseline](../NIA_PRODUCT_BASELINE.md) | `136749f9e51283681d72945c97bd196296d16f4826be801787bd3898898a7d48` |
| [2026-10-20 Owner record](NIA_P0_OWNER_APPROVAL_2026-10-20.md) | `9cba51e5f8a826549a960e0e3cb7929ce655a9f3848928f6f677c2a52da6bdbf` |
| [F5 Owner addendum](NIA_P0_F5_OFFLINE_CLASSES_APPROVAL_2026-10-21.md) | `e9edc0835908d0a4f17214f98dafdc302ab0c0d1c6add46ad9c2d4e29ca8b33a` |
| [P0-A inventory](../NIA_P0A_SOURCE_INVENTORY_AND_TRACEABILITY.md) | `31e4592b28a2d9f4502b12a256228a91551bb9ccc3982bc67204feb266f2ddaa` |
| [P0-E planning visual direction](../NIA_P0E_VISUAL_ACCESSIBILITY_PROPOSAL.md) | `4747561d134e497ce257bc3315974912b68bf70cb9cea99b8963ee3959c344c9` |
| [D5–D7 pilot plan](../NIA_UPCLOUD_PILOT_COST_AND_RECOVERY.md) | `6e144684a7171a785faa3adbd394fbaa2f967b0e9c3b01570b0e4da65445fece` |

## Gates moved out of P0 local-first closure

| Deferred item | Gate before it can be claimed or used |
| --- | --- |
| P0-B hosted API, durable sync, account and cross-device authority; complete request/response schemas and cursor/ack duration choices | Cloud implementation design and its independent review before hosted sync code or service use. Local IDs and job models may be implemented now without claiming cloud compatibility. |
| F1 all-category quote and Owner operating-cost ceiling; F3 host, region, identity, independent backup and recovery qualification | Before any procurement, provisioning, hosted deployment or availability/recovery promise. The 25-workshop figure remains sizing only. |
| F4 remote camera relay route, allowance and Q24 release disposition | Before remote relay implementation/deployment or a release claiming that capability. If a release omits remote relay, the Owner must explicitly dispose of the affected Q24 release scope; deferral does not silently drop Q24. On-demand local camera behavior remains in the P3 Q24 acceptance scope. |
| P0-C cloud route, offline grant, trusted clock, durable command recovery and exact model/firmware/adapter capability | Before the affected remote/offline printer commands or device-backed acceptance. F5's Pause/Cancel-only policy remains selected, but is not proven safe on a printer. |
| P0-D hosted quota, retention, backup, deletion-authority and aged-restore proof | Before hosted storage is enabled or those guarantees are claimed. F2/F6 policy values stay recorded. |
| Detailed 30-state visual sign-off and installed accessibility measurements | During the relevant P2/P3 UI acceptance, before calling those screens or a release accepted. The previously accepted planning visual direction remains the implementation reference. |

The P0-D historical broker `NOT_READY` result and all failed/incomplete
review cycles remain unchanged. Static fixtures, mockups and reviewer opinions
are planning evidence only. Any accepted HIGH/critical risk in a later change
still follows the engineering control-plane Owner decision rule. This transition
does not authorize spending, hosted services, migrations, physical printer or
device actions, installation, or release.

## Local implementation entry

Start with P1's reversible shared job foundation: stable project, plate, job
and attempt identities; immutable revision and outcome distinctions; import
without silent loss; local persistence and recovery; and focused tests. Design
interfaces so a future sync adapter can be added, but do not build or imply a
hosted service now. Local queue records and recovery operations are data-only;
they do not dispatch printer commands. Any command path remains subject to
the P0-C route and capability gates for its affected scope. The historical
P1 proposal's “consent-aware local store”
and F6 collector values are references for the deferred cloud/collector lane,
not permission to activate telemetry, optional collection, reboot-resume
collection, or cloud consent flows in local P1/P2. Ordinary local project/job
storage remains in scope. P2 then supplies the desktop job-first workflow.
The F6 optional collector is inactive in the local-first P1/P2 scope; no
enablement path is part of this entry. Its accepted consent and buffer rules
apply if that deferred feature is later implemented and separately qualified.
Preserve existing Android and desktop behavior until an affected flow is
intentionally replaced and its acceptance checks pass. Builds run only on
GTHost under the repository provenance rules. Meaningful changes receive
exact-source review through the configured Hybrid council and objective
validation; review does not replace runtime or device evidence.

P1 completion, distinct from permission to enter P1, requires tests showing
stable identities across reopen/import, no silent loss or identity collision,
immutable past revisions/jobs, safe interrupted-save recovery, and no printer
dispatch as a side effect of local data operations. If an actual local
correctness requirement depends on a deferred cloud choice, pause only the
affected implementation path, preserve its work, and bring that concrete
dependency back for an Owner decision; do not silently invent a cloud policy.
Local P1/P2 persistence targets one installation's records; multi-device
editing, hosted synchronization and cross-device conflict resolution belong
to the deferred P3/cloud lane. A future adapter seam is an interface design
obligation, not a claim that cloud wire compatibility already exists.

P0 local-first planning is closed for implementation entry. This bounded
closure does not assert that the earlier cloud-inclusive P0-F freeze rule has
been satisfied; that rule is deferred for this lane and remains the checklist
for any later cloud/remote scope revival.

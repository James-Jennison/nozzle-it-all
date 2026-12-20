# NIA existing infrastructure assessment

Planning only, 2026-10-19. Prefer reuse of the owner's existing UpCloud estate over a new provider. No provision, deployment, configuration, database content access or infrastructure mutation occurred. All 40 product decisions and four architecture directions remain unchanged.

Subsequent owner decision D5 selects a new dedicated 2 GB UpCloud PostgreSQL service for the private pilot. The database-reuse options and intended-existing-DB question below are historical, no longer a blocker to that selection. Existing compute qualification remains relevant. See [current pilot plan](NIA_UPCLOUD_PILOT_COST_AND_RECOVERY.md); no resources have been created.

## Current provider evidence

Read-only authenticated `upctl` inventory, summarized without addresses, resource identifiers, connection strings or credentials:

| Resource | Observed state | Planning significance |
| --- | --- | --- |
| Cloud servers | Seven started VMs: five with 2 vCPU/4 GiB, one with 1 vCPU/1 GiB, one with 1 vCPU/2 GiB | Existing compute candidates; no utilization or spare-capacity claim |
| Web and mail | Separately labelled 2 vCPU/4 GiB services | Preserve existing service roles; do not consolidate mail into NIA |
| PostgreSQL candidate A | Running development plan, one node, 1 vCPU/2 GB/30 GB; labelled for 24Seven dashboard | Existing workload, not a vacant NIA server |
| PostgreSQL candidate B | Running development plan, one node, 1 vCPU/1 GB/10 GB; intended workload not established | Do not assign to NIA from plan size alone |
| Database backup metadata | Four backup entries for each service; termination protection enabled | Backup existence only; restore success, RPO/RTO and retention not verified |
| Managed object storage | Empty service list in accessible account | Investigate existing file storage before new procurement; self-managed storage not ruled out |
| Normal block volumes | Seven, totaling 410 GiB allocated | Shared across existing workloads; allocation is not free space |
| Account billing | October accrued $122.70992 USD | Partial-month whole-account figure, not an NIA monthly quote |

The inventory is account-access scoped. It does not establish whether the owner's phrase “my database server” refers to either managed service or another self-managed server. No database login or customer table inspection was attempted.

## Reuse architecture

Propose an isolated NIA API/worker allocation on a qualified existing application host, using a separate NIA logical database and least-privilege role on the owner's qualified PostgreSQL service. Neither allocation exists merely because it is proposed. Keep frontend clients behind the authenticated NIA API; do not expose database access directly to desktop or mobile. Prefer approved private connectivity between application and database where available, after checking existing routes and TLS. No new public database exposure is proposed.

Do not deploy the backend inside a public website directory or borrow another application's credentials. Co-location must retain process, connection-pool, memory and disk budgets; noisy-neighbor and common-host outages remain shared risks. Dedicated resources are a fallback only if qualification shows reuse cannot meet the chosen availability and performance targets.

Keep file storage behind a replaceable private storage interface. Existing block storage is a possible bounded-pilot implementation only with verified space, atomic publication, quota accounting, backup and restore behavior. It is not automatically equivalent to an object service or suitable for multiple API hosts. Qualify the access model before choosing. Keep cameras out of retained storage by default and price remote relay independently.

## Remaining qualification gates

1. Confirm which existing database the owner intends and its current workload owner. Candidate A already has a dashboard label; neither may be repurposed or disrupted.
2. Obtain CPU, memory, storage-used/growth, connection limits and I/O evidence. Week and day provider metrics requests did not produce usable results within their bounded timeouts; no headroom estimate is justified.
3. Verify the approved host access route, current allowlists and out-of-band pinned host-key provenance before SSH. No guest connection was made because those preflight conditions were not established. Existing infrastructure runbooks are historical, not current host-attestation evidence.
4. Inspect host service budgets and free space through that verified route, without credentials or application data. Exclude production mail from the application-host candidate set.
5. Verify network location/latency, TLS, existing backup retention, independent recovery domain and restore evidence. Single-node development plans do not establish an HA service or the proposed 15-minute RPO/4-hour RTO.
6. Compare measured demand to existing capacity with safety margin. Produce an incremental quote and a separately allocated full-cost budget; approve any upgrades separately.

Acceptance for deployment planning: named authorized target roles, current capacity evidence, isolation and recovery design, explicit residual risks, and cost inputs tied to the actual account/plan. No performance load tests or restore operations are authorized by this read-only assessment. Missing metrics or SSH preflight must not be bypassed by another identity or access route.

## Review status

This reuse-first update is an evidence-limited planning correction, not deployment acceptance. Earlier P0 review cycle `review-cycle-2b9daf1f686e` completed against the earlier package; it does not validate this later infrastructure assessment. Final topology and production readiness remain unapproved pending the gates above. Public provider documentation and prices are comparison inputs, not measurements of this estate.

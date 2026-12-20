# NIA UpCloud private pilot cost and recovery plan

Planning only. Owner decision D5 selects dedicated 2 GB UpCloud PostgreSQL for the private pilot, including storage, 30-day recovery and a production upgrade gate. No service creation, migrations, purchases or infrastructure changes are authorized. All Q1–Q40 and D1–D4 remain intact. This scenario supersedes earlier database-reuse recommendations and DigitalOcean deployment examples. The later [P0-D policy and boundary model](NIA_P0D_STORAGE_RETENTION_CONTRACT.md) makes quota/retention semantics explicit without freezing F2.

## Proposed deployment

Accepted D6: place the database in the same UpCloud region as the application host. Qualify the host before selecting the exact region. This is not approval of a specific VM, region or network change.

- Database: one dedicated Developer node, 1 CPU/2 GB RAM; propose 30 GiB storage, not yet owner-approved. The read-only PostgreSQL plan catalog confirms the 2 GB compute option, single-node/Mini backup constraint and 10 GiB storage increments. Existing databases remain untouched.
- API and backup worker: qualify an existing UpCloud application host, not the mail host. Keep NIA processes, roles and resource budgets isolated from existing applications. No spare capacity has been proved.
- Connectivity: private network with TLS where qualified; authenticated NIA API mediates all client access. Separate application, migration and export roles; no shared application credentials.
- Files: accepted D7 uses existing server disk for the private pilot, conditional on verified free space, isolation and recovery. No primary object-storage service is selected. Revisit object storage before expansion.
- Independent recovery: propose encrypted Backblaze B2 storage in a separate administrative recovery boundary, pending owner approval of provider and region. No keys or accounts have been created. Recovery key custody and availability must be tested separately.

Database disks hold metadata, indexes and operational headroom, not the file library. The 25-workshop sizing example uses 2.5 GB database payload/index allowance, leaving room in 30 GiB for growth, temporary operations and WAL. That is a hypothesis, not a benchmark result. Alert on sustained CPU/connection pressure and at 70% disk use; require a reviewed expansion before forecast exhaustion. No automatic upgrade or deletion.

D7 qualification must measure usable filesystem space and inode availability after existing workloads and their growth reserve, plus NIA live files, retained versions/trash, concurrent upload staging and recovery scratch needs. The 287.5 GB scenario is not proof that any existing disk fits. Plan a private NIA directory outside public web roots, distinct service permissions, bounded quota, atomic file publication and manifest-based independent recovery. Prevent NIA uploads from exhausting the host filesystem. Preserve a replaceable storage interface; shared-disk multi-host operation is not assumed. No disk resize, directory/service creation or backup job is authorized. File storage and application availability share a host failure boundary until redesigned.

## Thirty day recovery

UpCloud Developer/Mini provides only three days of native PITR. It cannot simply be configured for 30 days on this tier. The proposed pilot arrangement is:

1. Retain native three-day PITR for recent recovery.
2. Create consistent daily logical exports of the NIA database, with schema/version manifest, checksums and required role definitions excluding credentials. Stream encrypted exports without logging rows or sensitive data.
3. Retain at least 31 completed daily restore points, expiring by timestamp only after the oldest point exceeds 30 days. Failed jobs do not count; do not expire the last usable point to meet a cost cap. Alert on missed backups and any gap.
4. Keep referenced immutable file versions and a manifest aligned to each export. Pause destructive file garbage collection around manifest publication; incomplete backup sets are never marked recoverable. Retain files needed by any unexpired recovery manifest.
5. Restore into an isolated service, verify checksums, schema, record counts and referenced files, then reapply current deletion/revocation authority before access. Fence command dispatch and invalidate stale command epochs; restoring records must never replay heating, movement or print commands.
6. Run monthly restore drills and a boundary-age restore before pilot acceptance. A 30-day window cannot be empirically verified on day one; disclose the accumulating coverage until the first aged restore succeeds.

**Owner-accepted private-pilot granularity:** “Daily snapshots are acceptable for the private pilot; retain the production upgrade gate.” This provides daily snapshots across 30 days, not continuous 30-day PITR. Older snapshots have up to approximately 24 hours between recovery points; backup outages can make this worse and must surface as degraded coverage. The previously proposed 15-minute metadata RPO is not met by daily exports for provider loss or recovery beyond the native window; the owner has accepted this limitation for the private pilot only. Production recovery commitments remain gated. Recent native WAL scheduling is not itself a tested end-to-end RPO guarantee.

Target restore time remains four hours for metadata and 24 hours for files, subject to tests, not a service promise. Provider-native PITR creates a new service; temporary restore resources must be budgeted. Independent daily exports also do not constitute high availability.

Restore acceptance design: start with outbound equipment dispatch disabled outside the restored database. Generate a new execution epoch in the active control authority; never take its value from the restored snapshot. Reconcile independently retained deletion/revocation records and require connector reauthorization against the new epoch before enabling controls. If current revocation authority cannot be recovered, remain closed to commands and affected account access. Mandatory negative tests restore a pre-revocation account and a pending command, then prove both remain unusable and no command reaches equipment.

Backup publication design: acquire a durable garbage-collection lease before taking the database snapshot, export to a unique staging prefix, verify database checksum and every referenced file version, then conditionally publish a completed manifest. Release the lease only after publication or explicit abort. Expired/crashed leases must leave referenced candidates protected until reconciliation; incomplete exports are quarantined, alerted and excluded from recovery coverage. Test mid-export termination, missing objects, lease expiry and duplicate publication. Recovery key custody, offline recovery access and rotation require a documented owner-approved design and a drill that assumes primary-provider access is lost.

## Cost assumptions and complete budget categories

USD/month before tax. Rates checked against official sources; reserves are deliberately labelled estimates, not quotes. No credits, discounts, compression or existing spare capacity assumed. The synthetic 25-workshop envelope is not an owner-approved user cap.

Inputs: 10 GB live files + 0.5 GB history + 1 GB trash per workshop = 287.5 GB primary objects. Independent versioned file recovery uses 1.3× primary = 373.75 GB, a churn assumption. Daily DB exports use 2.5 GB × 31 = 77.5 GB without compression credit. Combined independent recovery = 451.25 GB.

| Category | Basis | Monthly USD |
| --- | --- | ---: |
| Selected 2 GB database compute | Published Developer starting compute price | 17.00 |
| Proposed 30 GiB database storage | **Budget reserve**, exact configured price unverified; do not substitute block-storage rates | 15.00 |
| Existing server primary file storage | Incremental disk cost D, pending qualification; not assumed zero | **TBD (D)** |
| Independent file and DB recovery | 451.25 GB × $0.00695/GB-month, no free-tier credit | 3.14 |
| API/backup-worker compute | **Reserve** for allocation or incremental upgrade; reuse could reduce incremental cash charge after qualification | 20.00 |
| Temporary restore resources | **Reserve** for bounded drills, not a month-long second production DB | 5.00 |
| Identity and transactional email | **Reserve**, provider and usage quote pending | 10.00 |
| Logs, metrics and alert delivery | **Reserve**, selected service/retention pending | 10.00 |
| Camera relay/network margin | **Reserve**, not a bandwidth entitlement or qualified relay design | 10.00 |
| Known-price and reserve subtotal, excluding D | Sum of priced components and reserves | **90.14** |
| 25% contingency | Applied to subtotal plus qualified D | 22.53 + 0.25D |
| Proposed monthly envelope | Not a purchase ceiling or complete commercial quote | **112.67 + 1.25D** |

The priced portion is $20.14 (DB compute and proposed independent recovery); $70.00 is unquoted reserves, and D is unresolved incremental primary-disk cost. The former $10 primary object-storage line is removed. D may be zero only if existing storage qualifies without an upgrade; existing capacity still has allocated cost and must not be counted twice. This is a full category budget, not a binding quote. Monthly operator labor is additionally `hours × agreed internal hourly rate`; initial engineering, tax and any payment-processing/compliance costs are additional. Do not call $112.67 plus 1.25D an all-in product cost. Totals use unrounded inputs. Reproducible inputs are in `handover/NIA_UPCLOUD_PILOT_COST_MODEL.json`.

Current existing UpCloud account charges remain a separate baseline; do not add the whole account bill to NIA or count existing-host costs twice. Report both incremental cash and allocated product cost after host qualification. No new app VM, load balancer or Kubernetes is assumed. Connection pooling in the application does not require a separately purchased pooler.

Sensitivity: if each DB export reaches the full proposed 30 GiB allocation, 31 exports occupy approximately 998.58 decimal GB, rather than 77.5 GB. Combined recovery becomes about 1,372.33 GB and $9.54/month, adding about $6.40 before contingency. Logical export size is not necessarily disk size; this is a sizing scenario, not an upper bound. At a 3× file-backup multiplier, file backups alone are 862.5 GB; recalculate rather than delete needed recovery points.

At 2 Mbps and 20 viewer-hours/workshop, 25 workshops generate about 450 GB viewer egress/month before overhead. Included UpCloud transfer is subject to its Fair Transfer Policy and is not a guarantee of relay capacity. B2 restore allowance is up to 3× average stored bytes; one modeled full restore fits, repeated restores may not. Temporary compute, request classes and any recovery-destination traffic still need qualification.

## Production upgrade gate

No public launch, paid availability promise or expansion beyond the qualified pilot envelope until the owner accepts a reviewed production proposal:

1. Re-price at least two Standard 2 CPU/8 GB nodes and 31-day Extended native PITR, plus independent recovery. Published compute floor is 2 × $69 = $138/month, **before per-node storage and Extended retention**. Do not present this as an all-in production quote.
2. Validate the supported upgrade/migration route, PostgreSQL version/extensions, rollback and source/target integrity. No assumption of zero downtime; separate authorization is required for actual migration.
3. Prove backup restore, failover, reconnect behavior, no duplicate command dispatch, deletion/revocation preservation and measured RPO/RTO. Native HA is not cross-provider disaster recovery or whole-application availability.
4. Measure peak load, connections, query latency, disk/WAL growth and backup impact, including concurrent uploads/history and recovery. Demonstrate margin or revise sizing.
5. Qualify API availability, monitoring, security, on-call ownership, region, private connectivity, quotas and the complete operational budget. A redundant database does not fix a single API-host outage.
6. Owner approves public-release availability, recovery commitments, residual risks and spending. No automatic upgrade or release follows from reaching a metric threshold.

D7 additionally requires an explicit object-storage reassessment before expansion, covering capacity, migration, availability, access isolation, backup integrity and cost. Reassessment does not itself approve a migration.

## Sources and unresolved approvals

- [UpCloud pricing](https://upcloud.com/global/pricing/): Developer/Standard compute and object-storage increments. Configured database-storage and Extended backup price still require a regional quote.
- [PostgreSQL configurations](https://upcloud.com/docs/products/managed-postgresql/configurations/): node options, storage and backup tiers.
- [PostgreSQL backups](https://upcloud.com/docs/products/managed-postgresql/backups/): three/15/31-day tiers, daily backups, WAL and restore behavior.
- [Backblaze pricing](https://www.backblaze.com/cloud-storage/pricing): independent recovery storage and egress.

Accepted: dedicated 2 GB private-pilot DB, daily snapshot recovery beyond the native three-day PITR window across a 30-day recovery window, same-region DB/application placement after host qualification, existing server disk for pilot files subject to qualification, retained production gate and object-storage reassessment before expansion. No implementation. Pending: exact host/region, 30 GiB DB allocation, independent backup provider, disk capacity/cost, full cost ceiling beyond the accepted 25-workshop planning envelope and F2 quota values, restore-time and production recovery targets, and approved budget. Resolve these before procurement.

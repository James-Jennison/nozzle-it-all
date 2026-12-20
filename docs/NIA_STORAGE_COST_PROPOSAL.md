# NIA hosted storage and cost proposal

Planning estimate, 2026-10-19, USD per month before tax. D1–D4 and Q1–Q40 remain approved; the numerical defaults below are NOT yet accepted. No hosting purchase, data migration, deletion, billing setup or implementation is authorized. The later [P0-D policy and boundary model](NIA_P0D_STORAGE_RETENTION_CONTRACT.md) governs proposed quota/retention semantics; this document's replacement-provider tables remain historical benchmarks.

## Recommendation

**Current governing scenario:** D5 selects the dedicated 2 GB UpCloud PostgreSQL private pilot. The [full pilot cost and recovery proposal](NIA_UPCLOUD_PILOT_COST_AND_RECOVERY.md) supersedes the reuse-only recommendation and replacement-provider budgets below. It covers the selected database, proposed disk, files, 30-day recovery, operations allowances and production gate. Earlier calculations remain historical benchmarks, not the current recommendation or purchasing authority.

Qualify existing UpCloud compute for reuse, while planning the owner-selected dedicated database. Do not provision anything yet. Hosted-first describes the NIA-operated service. The DigitalOcean/Backblaze calculations below are comparison benchmarks only, not the selected deployment.

Use a relational database for ownership, revisions, jobs, quotas and indexes; keep bulk project/prepared files and historical observation batches outside transactional rows. The storage interface remains replaceable. Assess existing file capacity and recovery arrangements before selecting an object-storage service. No managed object storage was returned by the accessible UpCloud account; that does not prove absence of self-managed or externally hosted storage. See [existing infrastructure assessment](NIA_EXISTING_INFRASTRUCTURE_ASSESSMENT.md).

## Existing infrastructure cost basis

Read-only UpCloud billing for October 2026 returned USD $122.70992 accrued at inspection: servers $90.66596, managed databases $17.84178, storage $14.20218. This is an account-wide partial-month observation, NOT a monthly run rate, an NIA charge or an invoice forecast. No division by elapsed days is used because creation times, changes and billing lag are not reconciled.

| NIA cost component | Reuse-first treatment | Amount currently supported |
| --- | --- | --- |
| Existing VM and database base fees | Already incurred account cost; allocate a share for product economics, do not charge full replacement fees again | Incremental base fee can be $0 only if workload fits unchanged plans; fit unverified |
| Additional CPU/RAM or database capacity | Difference between qualified before/after plan costs, not a second full service by default | Unknown pending utilization and plan quote |
| Files and attachments | Compare verified spare existing storage with required capacity and backup traffic | Unknown; allocated disk is not free filesystem space |
| Backup and recovery | Preserve existing workloads' recovery; add NIA bytes, retention and restore testing costs | Unknown; visible backups do not prove independent recovery |
| Networking and cameras | Measure incremental transfer and concurrent relays against current allowances | Unknown; no free relay assumption |
| Operations | Account for isolation, patching, backup checks and incident response even with sunk hardware cost | Labor estimate pending |

Incremental monthly cost = plan upgrades + additional retained storage/backup + excess transfer/relay + additional operational services. Fully allocated cost = incremental cost + an agreed share of existing infrastructure and operations. Do not report either as an all-in $0 service.

The synthetic 25-workshop case below requires 287.5 GB primary files/history/trash, 373.75 GB independent backup and 528.75 GB monthly primary outbound. The current account lists 410 GiB of normal block volumes across existing workloads; these are allocated volumes, not 410 GiB available to NIA. The pilot therefore cannot be declared to fit existing storage. Smaller pilot limits or added storage remain choices after capacity measurement, not silently approved quota changes. The database allowance for that case is 2.5 GB before separate WAL/backup and existing workload needs.

No purchase is authorized at this gate. D5 resolves the database choice without repurposing existing services. Qualify the application host and storage route and obtain the remaining selected-plan prices. Public benchmark amounts below must not be copied into the UpCloud operating budget as actual prices.

The useful cost unit is an active workshop with explicit storage/traffic assumptions, not an unsupported 'unlimited cloud' promise. File storage can be inexpensive while service engineering, transactional storage, authentication, operations and camera traffic dominate costs.

## Proposed owner-facing policies

| Data class | Proposed default | Control and exhaustion behavior |
| --- | --- | --- |
| Project/prepared files and attachments | 10 GB combined live-object allowance per workshop for pilot, expandable later; 2 GB single upload limit | No age-based deletion of project/job references. Warn at 80%/95%; refuse new byte reservations at 100%, retaining local saves and access/export of existing data. No automatic purchase |
| Core job/project metadata | Retain until explicit user deletion; initial planning capacity 0.1 GB/workshop including indexes | Separate from file quota. Do not silently discard job completion records when file quota is full. Service capacity incident must surface unsynced state and preserve local journal |
| Cloud environmental history | Opt-in; default 90 days of one-minute aggregate buckets; raw received history remains local subject to separately chosen local policy | Each bucket retains min/max/mean/count, coverage/gaps and timing provenance. No inference of continuous conditions inside a bucket. User can opt for raw upload with separate estimate before enabling |
| Drying/alert evidence | Pin selected summary/coverage window when user saves record | Does not guarantee preservation of all raw samples; disclose coverage and raw-expiry time; explicit pin of raw data counts against quota |
| User attachments | Keep by default with parent record; offer explicit 90/365-day or keep policy | Selected expiry must be visible and reversible before execution; no default expiry of referenced prepared/project files |
| Deleted data | Proposed 30-day recoverable trash, then removal from active object store | Explicit Delete states references affected; jobs not silently cascaded. Immediate logical access revocation; backup purge lag disclosed |
| Backups | Proposed daily independent encrypted backup, 30-day recovery window | Incremental/reference-preserving snapshots, tested restores; deletion ledger reapplied before restored service accepts traffic |
| Sync deletion authority | 90-day tombstones, 30-day cursor validity, durable dataset epoch | Expired clients must fully reconcile before shared writes; recover local drafts without resurrecting deleted IDs |
| Camera | On-demand live only, no recording; initially model 20 relay viewer-hours/workshop/month at 2 Mbps | Proposed allowance, not adopted cap. Warn before limit; do not silently bill. A limit affects relayed video, not supported printer commands/local camera access |

Retention changes apply prospectively with preview and clear consent. Shortening retention is a deletion action, not a silent settings migration. Existing local data is unaffected by cloud quota/retention. Downloads/exports remain available when uploads are capped; rate limits may protect service but cannot make quota resolution impossible. No changes to default core project/job retention are implied by configurable environmental retention.

Backups do not count against the user's live-file quota but do count in operator costs. Deleted-data recovery is different from a project version history: Save versions referenced by jobs are retained; a user reviews unreferenced versions before deletion. Quota reservation includes staged multipart uploads, with proposed 24-hour abandoned-upload expiry and explicit resumability limits. Foreground upload shows remaining space before transfer.

Allocate 0.01 GB/workshop of the 0.1 GB metadata reserve specifically to deletion ledger/tombstones and indexes; this is a capacity allowance, not measured bytes per row. At 100 workshops that is 1 GB within the modeled 60 GiB database allocation, not an unpriced extra database. DB backup/WAL capacity is separately excluded pending quote. Large deletion churn may exhaust that reserve: alert/expand capacity or throttle new writes, never purge required deletion authority early to save space.

## Comparison benchmark price inputs

Prices retrieved from official pages on 2026-10-19; recheck region and checkout terms before any purchase. Provider prices are inputs, not evidence that NIA has measured capacity on these products.

| Input | Published rate used | Source |
| --- | --- | --- |
| B2 standard object storage | $6.95/TB/month; first 10 GB free; egress up to 3× average stored volume free, excess $0.01/GB | [Backblaze pricing](https://www.backblaze.com/cloud-storage/pricing) |
| B2 API operations | Class A/B/C free; Class D $0.004/10,000 beyond daily free allowance | Same official page; model assumes ordinary A/B/C object operations, not billable D traffic |
| Spaces standard | $5/month includes 250 GiB and 1 TiB outbound; excess $0.02/GiB storage and $0.01/GiB outbound | [Spaces pricing](https://www.digitalocean.com/pricing/spaces-object-storage) |
| Basic VM reference sizes | 4 GiB/2 vCPU $24; 8 GiB/4 vCPU $48; 16 GiB/8 vCPU $96 monthly | [Droplet pricing](https://www.digitalocean.com/pricing/droplets) |
| VM daily backup | 30% of VM price for percentage-based daily plan | Same Droplet page; not a database-consistency guarantee |
| Managed PostgreSQL reference | Standard 2 GiB node $30.45; 4 GiB $60.90; additional disk $0.215/GiB/month. Advanced starts at $130/node, additional disk $0.115/GiB/month | [Price table](https://www.digitalocean.com/pricing/managed-databases) and [current product restrictions](https://docs.digitalocean.com/products/databases/postgresql/details/pricing/); modeled disk added conservatively pending included-capacity quote |

No free-tier credit is applied to B2 calculations, avoiding accidental per-workshop free-tier multiplication. No partner egress exemption, discount or tax assumption is used. Cold/archive storage is excluded because restore latency/retrieval terms do not fit prepared-file access without another design. The PostgreSQL documentation says new accounts from October 15, 2026 cannot create Standard plans above 4 GiB or add standby/read-only nodes (all accounts from November 30). Therefore the growth example uses Advanced, not the larger Standard rows still visible in the generic price table. Confirm orderable regional SKUs before purchase.

## Workload and reproducible arithmetic

Synthetic steady-state assumptions, NOT measurements of the owner's data or predicted adoption:

- N active workshops: 25 pilot, 100 small launch, 1,000 growth scenario.
- Each averages 10 GB live files plus 0.5 GB cloud history/objects and 1 GB retained trash (10% of live files), so billed primary storage S = 11.5N decimal GB. Trash is outside the user's live-file quota but not free to the operator.
- Each downloads 20 GB/month. Independent backup transfer assumes 10% of primary volume changes monthly, adding 1.15N GB. Total primary outbound E = 21.15N GB. Initial backup seeding/full restore are separate one-off events.
- Backup retained bytes B = 1.3S, representing one current copy plus 30% retained changed/deleted versions over the recovery window. This is an assumption, not '30 full daily copies'. At 100% churn or many deleted versions, recalculate B.
- Example environmental budget: eight synthetic sensors, one 200-byte bucket per minute, 90 days = 8 × 1,440 × 90 × 200 = 207,360,000 bytes (0.20736 GB). A 2× envelope/index allowance gives 0.41472 GB, inside the 0.5 GB model. Eight is a scenario input, not the owner's current sensor inventory or a product limit.
- Raw one-sample/second upload at the same byte size is 60× the one-minute payload: 12.4416 GB/90 days before overhead. A provider's actual cadence/encoding can differ. Compression savings are not assumed.

Conversion: GiB = decimal GB / 1.073741824. TB here is 1,000 decimal GB. Calculate with unrounded values and round final USD cents.

Formulas:

```text
B2_primary = 0.00695 × S + 0.01 × max(0, E − 3S)
B2_backup = 0.00695 × B + 0.01 × max(0, restore_download_GB − 3B)
Monthly full backup restore drill assumes restore_download_GB = B (within 3B).
Spaces_primary = 5 + 0.02 × max(0, S/1.073741824 − 250)
                   + 0.01 × max(0, E/1.073741824 − 1024)
Benchmark_objects = Spaces_primary + B2_backup
```

| Workshops | Primary GB | Backup GB | Primary outbound GB/month | B2 primary only | Spaces primary | B2 backup | Spaces + B2 backup |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 25 | 287.5 | 373.75 | 528.75 | $2.00 | $5.36 | $2.60 | $7.95 |
| 100 | 1,150 | 1,495 | 2,115 | $7.99 | $30.88 | $10.39 | $41.27 |
| 1,000 | 11,500 | 14,950 | 21,150 | $79.93 | $400.94 | $103.90 | $504.84 |

B2-primary column excludes a separately independent backup and must not be compared with the combined column as if equally protected. Backups in a second bucket under the same failure/administrative boundary are not independent disaster recovery. A second provider reduces shared-provider risk but introduces cross-provider restoration and access management work.

Churn sensitivity: approximate retained bytes as B = S × (1 + c × W), where c is daily changed/deleted byte fraction and W is retained days, ignoring deduplication and assuming stable S. At c=5%/day and W=30, B=2.5S: for 100 workshops, 2,875 GB costs about $19.98/month in B2 backup storage. This is not a worst-case bound; repeated replacement can exceed live quota many times. Proposed weekly review of retained/live ratio and transfer counters, alerts when ratio exceeds 1.3× or forecast exceeds 80% of the approved operating budget, and re-quote before expansion. Never shorten accepted backup retention automatically to meet a budget.

At 100 workshops, backup factors 1.3× / 2× / 3× cost $10.39 / $15.99 / $23.98 monthly. With other terms held constant, monthly primary churn 10% / 50% / 100% adds backup-copy transfer of 115 / 575 / 1,150 GB; above the Spaces allowance each additional 100 decimal GB costs about $0.93. Higher churn may also increase retained bytes; these sensitivities are not independent in actual use. Initial seeding of 1,150 GB adds about $10.71 marginal Spaces outbound once its included allowance is exhausted. A monthly full B2 restore drill of 1,495 GB fits the modeled 3× allowance; restore compute and any destination outbound traffic remain extra. Multiple restores beyond allowance cost extra.

## Replacement infrastructure benchmark only

Illustrative configurations only; no assertion that these instances support these user counts. Validation must measure active connections, ingestion, command latency and working-set/index size. Database reserve models 0.1 GB/workshop metadata, not indefinite raw sensor rows. Managed disk figures below are charged separately to avoid understating a quote whose included storage needs confirmation.

| Monthly line | 25 workshops | 100 workshops | 1,000 workshops |
| --- | ---: | ---: | ---: |
| API/worker VMs | 1 × $24 = $24 | 1 × $48 = $48 | 2 × $96 = $192 |
| PostgreSQL nodes + conservative disk allowance | $30.45 + 30 GiB × $0.215 = $36.90 | $60.90 + 60 GiB × $0.215 = $73.80 | Advanced: 2 × ($130 + 140 GiB × $0.115) = $292.20 |
| Daily VM backup allowance | $7.20 | $14.40 | $57.60 |
| Object primary + independent backup | $7.95 | $41.27 | $504.84 |
| Subtotal | $76.05 | $177.47 | $1,046.64 |
| With 25% sizing contingency | $95.07 | $221.84 | $1,308.30 |

These are partial infrastructure budgets, not an all-in operating quote or customer subscription prices. Explicit exclusions: identity/transactional email, push integration operations, load balancer, logs/metrics, staging/test environment, extra database backup/WAL/export capacity, non-object network overages, camera relay servers/traffic, connector hardware/electricity, engineering/support/on-call labor, taxes and payments. Contingency does not claim to cover all exclusions. Pilot/small configurations are single-node and not high availability; growth's two database nodes do not alone prove an HA design or SLA. Provider selection and availability promise require an updated complete quote.

## Camera and alert cost boundaries

At 2 Mbps, one viewer consumes 0.9 decimal GB/hour: 20 hours = 18 GB; 24/7 for 30 days = 648 GB. A relay receives and transmits the stream, and each additional viewer adds outbound demand. At 100 workshops × 20 hours this is 1.8 TB viewer egress before transport overhead. Storage egress rates above are NOT a quote for TURN/video relay. Direct local video may avoid hosted relay; remote route support must be qualified. Video recording remains excluded.

Cloud slicing is excluded entirely: it requires separate engine licensing/provenance, compute scheduling, quotas and pricing. Continuous local collection does not imply continuous cloud connection or guaranteed remote notification delivery. A sustained-condition alert may be evaluated locally while its remote delivery is delayed; retain episode identity and delivery status.

## Recovery and deletion proposals

Candidate recovery objectives for approval: core metadata RPO ≤15 minutes and RTO ≤4 hours; independently backed-up objects RPO ≤24 hours and RTO ≤24 hours for the pilot envelope. These are targets requiring restore tests and additional database backup design/cost, not existing guarantees. Show an artifact as live-synced before backup completion only if the UI distinguishes backup state. Do not claim daily backup meets a 15-minute metadata RPO.

Proposed 30-day backup expiration after 30-day trash retention yields a conditional 60-day ordinary-copy example after logical deletion if expiry and cleanup occur on schedule and no manifest, hold or other copy extends retention; it is not a guaranteed final-purge bound. Ordinary active access is revoked immediately. Reapply the durable deletion ledger on restore before reopening access; keep that ledger independently recoverable at least as long as the oldest restorable snapshot plus safety margin. Privacy/data-residency obligations require review before promises are published. A restore must not restore revoked authorization or reset command epochs and dispatch old commands.

Clarification: recoverable trash is retained for 30 days after logical deletion, so a backup made near trash expiry can retain those bytes for another 30 days under the proposed schedule. Disclose the active, trash and actual backup-copy states; do not promise physical erasure by day 60. Proposed ledger retention is at least 90 days and never shorter than the oldest surviving snapshot plus 30 days; extend if snapshots are retained longer. Missing/corrupt ledger, authorization revocation state or command epoch blocks reopening restored control/sync service; use independent verified copies and incident recovery, not fail-open. New user-created entities use new IDs; they are not blocked by an unrelated deleted ID. The 30-day cursor window forces reconciliation before 90-day tombstones expire; these are independent policies, not contradictory windows.

## Decisions needed to freeze the numerical policy

The four architecture directions are already accepted. These are new, narrower choices for a later point-and-choose review:

1. Pilot scale/budget: use the 25-workshop scenario for procurement sizing, or supply another scale; set a total operating-budget ceiling after excluded costs are quoted.
2. Approve or adjust 10 GB live files, 90-day opt-in minute-bucket history, 30-day trash/backup recovery and warnings at 80%/95%. Raw history upload stays separately consented; local data unaffected.
3. Select hosting/data region and acceptable service/recovery targets; do not select a vendor merely because its storage line is cheapest.
4. Decide whether to offer remote camera relay in the initial hosted release and approve a measured allowance. This does not remove Q24 supported cameras; any route gap requires explicit release-scope disposition.

Recommend adopting the numerical defaults as pilot hypotheses only, obtaining a full provider/identity/relay quote before purchase, and retaining all no-silent-deletion/export guarantees. No customer price is proposed until full cost and usage distributions are known.

# P0 planning approval record — 2026-10-20

## Owner instruction and scope

In response to Codex's bounded recommendation, the Owner replied: **“Approved.”** The recommendation asked for approval of the P0 planning direction and the F2, F5 and F6 private-pilot policy values as written. It described F1 as a 25-workshop sizing assumption and F3/F4 as qualification directions, while explicitly withholding a blanket P0 clearance, spending, P1 implementation and release approval.

This record applies that approval to the exact pre-record source below. It does not enlarge the Owner's one-word response beyond the recommendation to which it replied.

| Item | Recorded disposition | Remaining gate |
| --- | --- | --- |
| P0-E | Planning visual direction accepted. | The Owner's review of every 30-state mockup view at both sizes was not established by the reply; detailed visual acceptance and installed accessibility/runtime evidence remain open. |
| F1 | 25 workshops accepted as a **planning envelope only**. | Full-category quote and Owner operating-cost ceiling remain unset; no spending or provisioning approval. |
| F2 | Private-pilot policy values in the decision packet accepted: 10 GB live files/workshop, 2 GB/upload, opt-in 90-day minute history, 30-day recoverable trash, 30-day backup window, 80%/95% warnings, no silent deletion, and independent deletion-authority recovery for at least 90 days and beyond the oldest restorable snapshot plus margin. | Actual quota, retention, deletion, backup and recovery behavior require implementation and objective tests. |
| F3 | Accepted as a qualification direction, retaining D5/D6/D7 and evaluating the specified host and recovery approach. | Exact host, region, identity/backup providers, availability commitment and achieved recovery targets remain unselected or unproven. |
| F4 | Supported on-demand cameras remain in scope; remote relay is conditional on qualification, measurement and a costed allowance. The 20 viewer-hours/workshop/month at 2 Mbps case is a sizing example. | Relay route, security, price, allowance and concurrency remain unqualified; no relay deployment or entitlement approval. |
| F5 | The proposed **24-hour maximum since the last trusted authorization check**, followed by fail-closed command authority, is accepted as a private-pilot policy value. Stale read-only state remains labeled; takeover is route-specific; an unknown physical outcome is never retried blindly. | Allowed offline command classes and any unsupported stop path/high security risk still need explicit disposition and runtime proof before release. |
| F6 | Explicit collector enablement, separate reboot-resume consent, a maximum 7-day/1-GiB local buffer, visible pause at limit and reviewed authority transfer are accepted as private-pilot policy values. | Stop/restart/overflow/delivery behavior and data-gap display require runtime tests. |

The approval is **planning and policy only**. P0 freeze remains open under the packet's closure rule. The historical broker `NOT_READY` record remains unchanged. This record does not authorize P1 implementation, a GTHost build, host/account/service action, purchase, migration, physical printer command, device installation, release, or a public availability/recovery promise. A later specific Owner instruction can authorize a bounded next phase.

## Source identity at approval

These are the SHA-256 values immediately before this record was written; the referenced proposal and mockup files were not edited as part of recording the decision.

| Source | SHA-256 |
| --- | --- |
| `docs/NIA_P0F_FREEZE_AND_OWNER_DECISIONS.md` | `c882874fe62d96905fd56d788388ae2ebb4d5d5c473dfb01947a63811f94bef6` |
| `docs/NIA_P0E_VISUAL_ACCESSIBILITY_PROPOSAL.md` | `91bd2dc9c89cd5e03d3d782bfb108536bf2cf37c94044d9f22246becd8e33a4b` |
| `docs/wireframes/nia-p0e.html` | `c45693b63782d9e9f6bf1e98550f9e1be2eb16f288f957afe588c906e5a5aaf7` |
| `docs/wireframes/nia-p0e-render-manifest.json` | `254deb408481ae16db4ac8374a19705ed4c63cc7baf0e3ba6b98edf0007950cd` |
| `docs/NIA_P0D_STORAGE_RETENTION_CONTRACT.md` | `34bcc5203cde18aa9c45695131d602aa4347f7b0319b58db36775f3e3e2e1b08` |
| `docs/NIA_P0C_ROUTE_SECURITY_CONTRACT.md` | `150656c6ed0c0296d9bc0dc1dda597eab7196dead1e721e516a2a532979c0497` |

# F5 private-pilot offline command classes — Owner decision, 2026-10-21

The Owner selected **“Yes, Pause and Cancel only (Recommended)”** in response to this question: “For the private pilot, when cloud access is unavailable but the designated executor still has a live printer connection, should offline control allow only qualified Pause and Cancel actions for up to 24 hours? Start, Resume, Motion, Temperature, and Filament actions would require renewed online authorization.”

This adds the allowed command set to the 2026-10-20 [Owner approval record](NIA_P0_OWNER_APPROVAL_2026-10-20.md). It does not retroactively edit that record or approve the rest of P0. The accepted maximum remains **24 hours since the last trusted authorization check**, with fail-closed authority at expiry. The command choice applies only to cloud disconnection while the designated executor still has a live printer connection. A disconnected printer, stale printer state, expired or untrusted grant, missing/corrupt journal, unsupported action, unresolved conflicting attempt or unqualified route makes the affected action unavailable. Pause and Cancel require the existing route, printer identity, capability, state freshness, single-executor, durable attempt and user-action safeguards. Cancel retains its focused consequence confirmation. A prior `OUTCOME_UNKNOWN` does not authorize an unqualified interrupt or automatic retry.

Start, Resume, Motion, Temperature, Filament and every other printer-changing action require renewed online authorization. No command is created merely by reconnecting. Read-only last-known status remains visibly timestamped. This is a **private-pilot policy decision**, not evidence that an adapter, clock, durable executor, interrupt path, recovery procedure or physical printer behavior has been qualified. Trusted elapsed-time and rollback handling, model/firmware/route-specific Pause and Cancel evidence, takeover/recovery, unsupported stop-path disposition and runtime tests remain gates before implementation or release claims. No printer operation is authorized by this record.

## Source identity before integration

The following hashes identify the current planning sources inspected before recording this decision; later changes must be reviewed as new bytes.

| Source | SHA-256 before integration |
| --- | --- |
| `docs/NIA_P0B_DOMAIN_SYNC_CONTRACT.md` | `0e21c089f7b7b837979badf2a6d47fd8536bc818b7f1ec96bc3f0585e3770f0d` |
| `docs/NIA_P0C_ROUTE_SECURITY_CONTRACT.md` | `dea606fd4248df61ca171af255c5564ce68b1e0ed95d272965727bab65b1d58d` |
| `docs/NIA_P0D_STORAGE_RETENTION_CONTRACT.md` | `793c3b41565c2875b3628c41f269e22431c6f2e1982a69b4886801dd5f9f3f1e` |
| `docs/NIA_P0F_FREEZE_AND_OWNER_DECISIONS.md` | `376a04ca5aa42c2d4f47b6f1ea7c6002e77f3888459decbb30ada4ac5215dd4c` |
| `docs/NIA_P0_DETAILED_PLAN.md` | `843f747a7077f1ad6e13362fb1501304d0625980daf189f9603122b45804f39c` |
| `docs/contracts/nia-p0d-policy.json` | `d5cccc51ee9d71b2d0a02c1f1f548093bc785344479a484d6fee5d0dde15d9dc` |

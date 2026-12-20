#!/usr/bin/env python3
"""Static arithmetic and boundary checks for the proposed P0-D policy; no runtime proof."""

import json
from decimal import Decimal, ROUND_HALF_UP
from pathlib import Path


MODEL = Path(__file__).with_name("nia-p0d-policy.json")
MAX_WIRE_INT = 9007199254740991


def money(value: Decimal) -> Decimal:
    return value.quantize(Decimal("0.01"), rounding=ROUND_HALF_UP)


def distinct_ids(cases):
    ids = [case["id"] for case in cases]
    assert len(ids) == len(set(ids)), "duplicate case ID"


def usage_band(usage, limit, thresholds):
    return next((str(p) for p in reversed(thresholds) if 100 * usage >= p * limit), "NONE")


def quota_decision(case, policy):
    limit, committed, reserved, request = (case.get(k) for k in ("limit", "committed", "reserved", "request"))
    assert all(type(v) is int and 0 <= v <= MAX_WIRE_INT for v in (limit, committed, reserved))
    single_limit = case["singleUploadLimit"]
    assert type(single_limit) is int and 0 < single_limit <= limit
    used = committed + reserved
    if used > MAX_WIRE_INT:
        return "FREEZE_ACCOUNTING", "UNKNOWN"
    if used > limit:
        prior_limit = case.get("priorApprovedLimit")
        old_revision = case.get("priorPolicyRevision")
        new_revision = case.get("currentPolicyRevision")
        grandfathered = all(type(v) is int for v in (prior_limit, old_revision, new_revision)) and prior_limit >= used and new_revision > old_revision >= 0
        if not grandfathered:
            return "FREEZE_ACCOUNTING", "UNKNOWN"
    if request is None or type(request) is not int or request <= 0 or request > MAX_WIRE_INT:
        admission = "DENY_INVALID_SIZE"
    elif request > single_limit:
        admission = "DENY_SINGLE_UPLOAD"
    elif used + request > MAX_WIRE_INT:
        admission = "DENY_OVERFLOW"
    elif used + request > limit:
        admission = "DENY_QUOTA"
    else:
        admission = "ALLOW"
    display_used = used + request if admission == "ALLOW" else used
    warning = usage_band(display_used, limit, policy["warningPercent"])
    return admission, warning


def denial_payload(case, admission):
    if admission == "ALLOW":
        return None
    details = {
        "DENY_QUOTA": ("QUOTA_FULL", ["LOCAL_SAVE", "EXPORT_EXISTING", "MANAGE_USAGE"]),
        "DENY_SINGLE_UPLOAD": ("SINGLE_UPLOAD_LIMIT", ["LOCAL_SAVE", "CHOOSE_SMALLER_FILE"]),
        "DENY_INVALID_SIZE": ("INVALID_UPLOAD_SIZE", ["LOCAL_SAVE", "FIX_FILE"]),
        "DENY_OVERFLOW": ("UPLOAD_SIZE_OVERFLOW", ["LOCAL_SAVE", "CONTACT_SUPPORT"]),
        "FREEZE_ACCOUNTING": ("ACCOUNTING_UNAVAILABLE", ["LOCAL_SAVE", "EXPORT_EXISTING", "CONTACT_SUPPORT"]),
    }
    key, actions = details[admission]
    remaining = None if admission == "FREEZE_ACCOUNTING" else max(0, case["limit"] - case["committed"] - case["reserved"]) * case["unitBytes"]
    requested = case["request"] * case["unitBytes"] if type(case["request"]) is int and 0 <= case["request"] * case["unitBytes"] <= MAX_WIRE_INT else None
    return {"reasonCode": admission, "messageKey": key, "requestedBytes": requested, "remainingBytes": remaining, "remainingBasis": "UNKNOWN" if remaining is None else "CURRENT_APPROVED_QUOTA", "actions": actions, "accessibilityRole": "alert"}


def warning_decision(case, policy):
    usage, limit = case["usage"], case["limit"]
    assert type(usage) is int and type(limit) is int and 0 <= usage <= MAX_WIRE_INT and 0 < limit <= MAX_WIRE_INT
    if "committedUsage" in case:
        assert case["committedUsage"] + case["reservedUsage"] == usage
    notified = case["notified"]
    assert notified in ("NONE", *(str(p) for p in policy["warningPercent"]))
    assert type(case["notifiedPolicyRevision"]) is int and type(case["currentPolicyRevision"]) is int
    assert case["notifiedPolicyRevision"] >= 0 and case["currentPolicyRevision"] >= 0
    if case["notifiedPolicyRevision"] != case["currentPolicyRevision"]:
        notified = "NONE"
    if not case.get("accountingHealthy", True):
        return "NONE", notified, "UNKNOWN"
    threshold = usage_band(usage, limit, policy["warningPercent"])
    assert case["event"] in ("REFRESH", "COMMITTED_UPDATE")
    if case["event"] == "REFRESH":
        return "NONE", notified, threshold
    if threshold == "NONE":
        return "NONE", "NONE", threshold
    notice = threshold if (0 if notified == "NONE" else int(notified)) < int(threshold) else "NONE"
    return notice, threshold if notice != "NONE" else notified, threshold


def retention_decision(case, policy, recovery_by_id):
    if case.get("trustedClock", True) is False or case.get("ledgerIntact", True) is False:
        return "FREEZE_DESTRUCTIVE"
    age, kind = case["ageDays"], case["kind"]
    assert type(age) is int and age >= 0
    if "ageSeconds" in case:
        assert type(case["ageSeconds"]) is int and case["ageSeconds"] >= 0
        age = Decimal(case["ageSeconds"]) / Decimal(86400)
    if kind == "CURSOR":
        return "VALID" if age < policy["cursorDays"] else "MUST_RECONCILE"
    if kind == "TOMBSTONE":
        minimum = max(policy["tombstoneMinimumDays"], policy["deletionLedgerMinimumDays"], case["oldestRestorableSnapshotAgeDays"] + policy["ledgerSafetyAfterOldestSnapshotDays"])
        return "RETAIN" if age < minimum else "ELIGIBLE_ONLY"
    if kind in ("TRASH", "BACKUP"):
        window = policy["trashDays"] if kind == "TRASH" else policy["independentBackupDays"]
        if age < window or (kind == "BACKUP" and age == window):
            return "RECOVERABLE" if kind == "TRASH" else "RETAIN"
        if kind == "BACKUP":
            replacement_id = case.get("replacementRecoveryCaseId")
            if replacement_id == case["id"] or replacement_id not in recovery_by_id:
                return "RETAIN_COVERAGE"
            replacement = recovery_by_id[replacement_id]
            assert age not in replacement["completedPointAgesDays"], "replacement window must exclude retiring point"
            assert replacement["completedPointAgesDays"] and max(replacement["completedPointAgesDays"]) < age
            if recovery_decision(replacement, policy) != "FULL_WINDOW_STATIC_CANDIDATE":
                return "RETAIN_COVERAGE"
        return "RETAIN_PINNED" if case["pinnedByManifest"] else "ELIGIBLE_ONLY"
    raise AssertionError(f"unknown retention kind {kind}")


def recovery_decision(case, policy):
    if (
        not case["manifestIntact"]
        or not case["authorityIntact"]
        or case["authoritySource"] != "INDEPENDENT_LEDGER"
        or case["ledgerRevision"] is None
        or case["ledgerRevision"] < case["requiredAuthorityRevision"]
        or not case["commandEpochFenced"]
    ):
        return "ISOLATE"
    ages = case["completedPointAgesDays"]
    assert len(ages) == len(set(ages)) and all(type(a) is int and a >= 0 for a in ages)
    failed = case.get("failedPointAgesDays", [])
    assert not set(failed).intersection(ages)
    if not ages:
        return "NO_RECOVERY_POINTS"
    if not case["simulatedOldestPointRestored"] or case["simulatedRestoredPointAgeDays"] != max(ages):
        return "UNVERIFIED"
    if max(ages) < policy["independentBackupDays"]:
        return "PARTIAL_COVERAGE"
    required = set(range(policy["independentBackupDays"] + 1))
    if not required.issubset(ages):
        return "DEGRADED_GAP"
    return "FULL_WINDOW_STATIC_CANDIDATE"


def recovery_reasons(case, policy):
    if not case["manifestIntact"] or not case["authorityIntact"] or case["authoritySource"] != "INDEPENDENT_LEDGER" or case["ledgerRevision"] is None or case["ledgerRevision"] < case["requiredAuthorityRevision"] or not case["commandEpochFenced"]:
        return ["RESTORE_AUTHORITY_OR_MANIFEST_UNSAFE"]
    ages = case["completedPointAgesDays"]
    if not ages:
        return ["NO_COMPLETED_POINTS"]
    reasons = []
    if max(ages) < policy["independentBackupDays"]:
        reasons.append("PARTIAL_WINDOW")
    elif not set(range(policy["independentBackupDays"] + 1)).issubset(ages):
        reasons.append("GAP_IN_WINDOW")
    if not case["simulatedOldestPointRestored"] or case["simulatedRestoredPointAgeDays"] != max(ages):
        reasons.append("OLDEST_RESTORE_UNVERIFIED")
    return reasons


def transaction_outcome(case):
    committed, limit, reserved = case["committed"], case["limit"], 0
    journal = {}
    published = set()
    for event in case["events"]:
        op, key = event["op"], event["id"]
        if op == "RESERVE":
            amount = event["bytes"]
            if type(amount) is not int or not 0 < amount <= MAX_WIRE_INT:
                result = "DENY_INVALID_SIZE"
            elif key in journal:
                result = journal[key]["state"] if journal[key]["bytes"] == event["bytes"] else "DENY_IDEMPOTENCY_MISMATCH"
            elif committed + reserved + amount > limit:
                result = "DENY_QUOTA"
            else:
                journal[key] = {"state": "RESERVED", "bytes": amount}
                reserved += amount
                result = "RESERVED"
        else:
            assert key in journal
            entry = journal[key]
            if entry["state"] != "RESERVED":
                result = entry["state"]
            elif op == "FINALIZE":
                reserved -= entry["bytes"]
                committed += entry["bytes"]
                entry["state"] = "PUBLISHED"
                published.add(key)
                result = "PUBLISHED"
            elif op in ("ABORT", "EXPIRE"):
                reserved -= entry["bytes"]
                entry["state"] = "ABORTED" if op == "ABORT" else "EXPIRED"
                result = entry["state"]
            else:
                raise AssertionError(f"unknown operation {op}")
        assert result == event["expect"], f"{case['id']} {op} {key}"
        assert 0 <= committed + reserved <= limit
    return committed, reserved, sorted(published)


def sync_decision(case, policy):
    if any(type(case[k]) is not int or case[k] < 0 for k in ("cursorAgeDays", "ackAgeDays")):
        return "DENY_INVALID_AGE"
    for stem in ("cursor", "ack"):
        seconds = case.get(stem + "AgeSeconds")
        if seconds is not None:
            if type(seconds) is not int or seconds < 0 or seconds // 86400 != case[stem + "AgeDays"]:
                return "DENY_INVALID_AGE"
    cursor_age = Decimal(case["cursorAgeSeconds"]) / Decimal(86400) if "cursorAgeSeconds" in case else Decimal(case["cursorAgeDays"])
    ack_age = Decimal(case["ackAgeSeconds"]) / Decimal(86400) if "ackAgeSeconds" in case else Decimal(case["ackAgeDays"])
    if cursor_age >= policy["cursorDays"] or ack_age >= policy["cursorDays"]:
        return "MUST_RECONCILE"
    if case["targetDeleted"]:
        return "DENY_TOMBSTONED"
    return "ALLOW_MUTATION_CANDIDATE"


def history_decision(case, policy):
    action = case["action"]
    disclosure = ["HISTORY_EXPIRY", "COVERAGE_GAPS"] if action == "OPT_IN" else ["EXISTING_HISTORY_EXPIRY", "COVERAGE_GAPS"] if action == "OPT_OUT" else ["COVERAGE_GAPS", "SAVED_EVIDENCE_IMPACT", "BACKUP_LAG"]
    if action == "OPT_IN":
        return True, "RETAIN_TO_POLICY", disclosure, policy["cloudMinuteHistoryOptInDays"]
    if action == "OPT_OUT":
        return False, "RETAIN_TO_POLICY", disclosure, policy["cloudMinuteHistoryOptInDays"]
    if action == "DELETE_HISTORY" and case["explicitDeleteConfirmed"]:
        state = "LOGICALLY_REVOKE_AND_QUEUE_PURGE" if case["deletionAuthorityValid"] else "RETAIN_ISOLATED_PENDING_AUTHORITY"
        return case["priorEnabled"] and not case["alsoStopFutureUpload"], state, disclosure, policy["cloudMinuteHistoryOptInDays"]
    assert action == "DELETE_HISTORY"
    return case["priorEnabled"], "PREVIEW_REQUIRED", disclosure, policy["cloudMinuteHistoryOptInDays"]


def preview_decision(case):
    if case["kind"] == "DELETE":
        return {
            "affectedJobIds": case["jobIds"],
            "affectedProjectVersionIds": case["projectVersionIds"],
            "activeUploadIds": case["activeUploadIds"],
            "affectedArtifactIds": case["artifactIds"],
            "trashExpiryDays": case["trashExpiryDays"],
            "backupLagStatus": "ACTUAL_COVERAGE_REQUIRED",
            "requiresScopeChoice": True,
            "collectionEligibility": "BLOCKED_ACTIVE_UPLOAD" if case["activeUploadIds"] else "NEEDS_REFERENCE_RECHECK",
        }
    assert case["kind"] == "RESTORE"
    if any(type(case[k]) is not int or case[k] < 0 or case[k] > MAX_WIRE_INT for k in ("liveCommittedBytes", "activeReservedBytes", "restoreAdditionalBytes", "quotaBytes")) or case["quotaBytes"] == 0:
        return {"quotaDecision": "DENY_INVALID_SIZE", "postRestoreLivePlusReservedBytes": None, "conflictIds": case["conflictIds"], "actions": ["RETAIN_TRASH", "FIX_INPUT"]}
    total = case["liveCommittedBytes"] + case["activeReservedBytes"] + case["restoreAdditionalBytes"]
    if total > MAX_WIRE_INT:
        return {"quotaDecision": "FREEZE_ACCOUNTING", "postRestoreLivePlusReservedBytes": None, "conflictIds": case["conflictIds"], "actions": ["RETAIN_TRASH", "EXPORT_TRASH", "CONTACT_SUPPORT"]}
    conflicts = case["conflictIds"]
    if total > case["quotaBytes"]:
        decision = "DENY_QUOTA"
        actions = ["EXPORT_TRASH", "MANAGE_USAGE"]
    elif conflicts:
        decision = "REVIEW_CONFLICT"
        actions = ["REVIEW_CONFLICT", "REVIEW_RESTORE"]
    else:
        decision = "ALLOW_REVIEW"
        actions = ["REVIEW_RESTORE"]
    if conflicts and decision != "REVIEW_CONFLICT":
        actions.append("REVIEW_CONFLICT")
    return {"quotaDecision": decision, "postRestoreLivePlusReservedBytes": total, "conflictIds": conflicts, "actions": actions}


def deletion_copy_decision(case, policy):
    assert case["deleteDay"] == 0 and case["trashExpiryDay"] == policy["trashDays"]
    assert 0 <= case["backupCapturedDay"] <= case["trashExpiryDay"] <= case["inspectionDay"]
    backup_age = case["inspectionDay"] - case["backupCapturedDay"]
    return "RETAIN_BACKUP_BOUNDARY" if backup_age <= policy["independentBackupDays"] else "AGE_ELIGIBLE_ONLY"


def main():
    model = json.loads(MODEL.read_text())
    policy, cost = model["proposedPolicy"], model["costInputs"]
    assert model["contractRevision"] == 2 and model["status"] == "PROPOSED_NOT_OWNER_FROZEN"
    assert {key: model["ownerDecisions"][key] for key in ("F1", "F2", "F3", "F4", "F5", "F6")} == {
        "F1": "25_WORKSHOP_SIZING_ONLY_COST_CEILING_PENDING",
        "F2": "PRIVATE_PILOT_VALUES_ACCEPTED_WIRE_WINDOWS_PENDING",
        "F3": "QUALIFICATION_DIRECTION_ACCEPTED_HOST_PENDING",
        "F4": "CAMERA_SCOPE_ACCEPTED_RELAY_PENDING",
        "F5": "24_HOUR_MAXIMUM_AND_PAUSE_CANCEL_ONLY_ACCEPTED_ROUTE_QUALIFICATION_PENDING",
        "F6": "PRIVATE_PILOT_POLICY_ACCEPTED_RUNTIME_PENDING",
    }
    assert set(model["policyApproval"]) == set(policy)
    assert model["policyApproval"]["cursorDays"] == "PROPOSED_OWNER_DECISION_REQUIRED"
    assert model["policyApproval"]["ledgerSafetyAfterOldestSnapshotDays"] == "PROPOSED_OWNER_DECISION_REQUIRED"
    for key in ("liveFileQuotaGBPerWorkshop", "singleUploadLimitGB", "warningPercent", "cloudMinuteHistoryOptInDays", "trashDays", "independentBackupDays"):
        assert model["policyApproval"][key] == "ACCEPTED_F2_PRIVATE_PILOT"
    for key in ("tombstoneMinimumDays", "deletionLedgerMinimumDays"):
        assert model["policyApproval"][key] == "ACCEPTED_F2_PRIVATE_PILOT_MINIMUM"
    assert policy["cursorDays"] < policy["tombstoneMinimumDays"]
    assert policy["completedDailyPointsForFullWindow"] == policy["independentBackupDays"] + 1
    assert policy["deletionLedgerMinimumDays"] >= policy["independentBackupDays"] + policy["ledgerSafetyAfterOldestSnapshotDays"]
    assert 0 < policy["singleUploadLimitGB"] <= policy["liveFileQuotaGBPerWorkshop"]
    assert policy["warningPercent"] == sorted(set(policy["warningPercent"])) and all(0 < p < 100 for p in policy["warningPercent"])
    assert Decimal(policy["deletionAuthorityWithinMetadataGBPerWorkshop"]) <= Decimal(policy["metadataAllowanceGBPerWorkshop"])
    assert cost["unresolvedPrimaryDiskMonthlySymbol"] == "D"
    assert cost["dailyDbExportPoints"] == policy["completedDailyPointsForFullWindow"]
    assert Decimal(cost["independentRecoveryUSDPerDecimalGBMonth"]) * 1000 == Decimal("6.95")
    scenarios = model["capacityScenarios"]
    recovery_by_id = {case["id"]: case for case in model["recoveryCases"]}
    assert {s["workshops"] for s in scenarios} == {25, 100, 1000}
    for scenario in scenarios:
        n = Decimal(scenario["workshops"])
        primary = n * sum((Decimal(cost[k]) for k in ("liveFilesGBPerWorkshop", "historyGBPerWorkshop", "trashGBPerWorkshop")), Decimal(0))
        file_recovery = primary * Decimal(cost["independentFileRecoveryFactor"])
        db_recovery = n * Decimal(cost["dbAllowanceGBPerWorkshop"]) * cost["dailyDbExportPoints"]
        combined = file_recovery + db_recovery
        storage_usd = combined * Decimal(cost["independentRecoveryUSDPerDecimalGBMonth"])
        for key, actual in (("primaryGB", primary), ("fileRecoveryGB", file_recovery), ("dbRecoveryGB", db_recovery), ("combinedRecoveryGB", combined), ("recoveryStorageUSD", storage_usd)):
            assert Decimal(scenario[key]) == actual, f"{scenario['workshops']} {key}"
        if scenario["workshops"] == 25:
            assert scenario["scope"] == "PRIVATE_PILOT_HYPOTHESIS"
            envelope = (Decimal(cost["selectedPilotDbComputeUSD"]) + storage_usd + Decimal(cost["unquotedReservesUSD"])) * Decimal(cost["contingencyFactor"])
            assert Decimal(scenario["pilotEnvelopeExcludingDUSD"]) == money(envelope)
        else:
            assert scenario["scope"] == "CAPACITY_STRESS_ONLY" and scenario["pilotEnvelopeExcludingDUSD"] is None
    for key, resolver, expected_keys in (
        ("quotaCases", lambda c: quota_decision(c, policy), ("expectAdmission", "expectWarning")),
        ("warningCases", lambda c: warning_decision(c, policy), ("expectNotice", "expectStored", "expectVisible")),
        ("retentionCases", lambda c: retention_decision(c, policy, recovery_by_id), ("expect",)),
        ("recoveryCases", lambda c: recovery_decision(c, policy), ("expect",)),
        ("syncCases", lambda c: sync_decision(c, policy), ("expect",)),
        ("historyConsentCases", lambda c: history_decision(c, policy), ("expectFutureUpload", "expectExistingCloud", "expectDisclosures", "expectExpiryDays")),
    ):
        cases = model[key]
        distinct_ids(cases)
        assert cases
        for case in cases:
            got = resolver(case)
            if not isinstance(got, tuple):
                got = (got,)
            assert got == tuple(case[k] for k in expected_keys), f"{key}: {case['id']}: {got}"
            if key == "quotaCases":
                assert type(case["unitBytes"]) is int and case["unitBytes"] > 0
                if case["policyScaled"]:
                    assert case["limit"] * case["unitBytes"] == policy["liveFileQuotaGBPerWorkshop"] * 1_000_000_000
                    assert case["singleUploadLimit"] * case["unitBytes"] == policy["singleUploadLimitGB"] * 1_000_000_000
                assert case["expectPublished"] is False, "reservation admission never proves publication"
                assert case.get("expectDenial") == denial_payload(case, got[0]), f"denial payload {case['id']}"
    distinct_ids(model["transactionCases"])
    for case in model["transactionCases"]:
        assert transaction_outcome(case) == (case["expectCommitted"], case["expectReserved"], case["expectPublished"])
    for case in model["recoveryCases"]:
        if "expectReasons" in case:
            assert recovery_reasons(case, policy) == case["expectReasons"], f"recovery reasons {case['id']}"
    distinct_ids(model["previewCases"])
    for case in model["previewCases"]:
        assert preview_decision(case) == case["expect"], f"preview {case['id']}"
    distinct_ids(model["deletionCopyCases"])
    for case in model["deletionCopyCases"]:
        assert deletion_copy_decision(case, policy) == case["expect"], f"deletion copy {case['id']}"
    for case in model["diskSensitivityCases"]:
        recovery = Decimal(next(s["recoveryStorageUSD"] for s in scenarios if s["workshops"] == 25))
        envelope = money((Decimal(cost["selectedPilotDbComputeUSD"]) + recovery + Decimal(cost["unquotedReservesUSD"]) + Decimal(case["incrementalDiskUSD"])) * Decimal(cost["contingencyFactor"]))
        assert envelope == Decimal(case["expectEnvelopeUSD"]), f"disk sensitivity {case['incrementalDiskUSD']}"
    print(f"PASS: {len(scenarios)} cost scenarios, {len(model['quotaCases'])} quota cases, {len(model['warningCases'])} warning cases, {len(model['retentionCases'])} retention cases, {len(model['recoveryCases'])} recovery cases, {len(model['transactionCases'])} transaction cases, {len(model['syncCases'])} sync cases, {len(model['historyConsentCases'])} history cases, {len(model['previewCases'])} preview cases, {len(model['deletionCopyCases'])} deletion-copy cases, {len(model['diskSensitivityCases'])} disk sensitivity cases; planning model only")


if __name__ == "__main__":
    main()

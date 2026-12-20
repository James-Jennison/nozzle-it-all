#!/usr/bin/env python3
"""Static consistency checks for the proposed P0-C planning table; no runtime proof."""

import json
import re
from pathlib import Path


ROOT = Path(__file__).resolve().parent
data = json.loads((ROOT / "nia-p0c-transitions.json").read_text())
assert data["contractRevision"] == 4
assert data["status"] == "PROPOSAL_OWNER_FREEZE_REQUIRED"
assert set(data["ownerGates"]) == {f"F{i}" for i in range(1, 7)}
offline = data["offlineCommandPolicy"]
assert offline["approval"] == "OWNER_ACCEPTED_PRIVATE_PILOT_2026_10_21"
assert offline["maxTrustedGrantAgeHours"] == 24
assert set(offline["allowedActions"]) == {"Pause", "Cancel"}
assert set(offline["deniedActions"]) == {"StartJob", "UploadAndStart", "Resume", "SetNozzleTemperature", "SetBedTemperature", "HomeAll", "Jog", "LoadMaterial", "UnloadMaterial", "SetMaterialInfo", "SelectToolhead"}
assert not (set(offline["allowedActions"]) & set(offline["deniedActions"]))
assert offline["defaultActionRule"] == "DENY_UNLISTED_ACTION"
assert offline["allowedPrinterStates"] == {"Pause": ["PRINTING"], "Cancel": ["PRINTING", "PAUSED"]}
assert offline["routeCondition"] == "cloud_unreachable_designated_executor_live_qualified_printer_connection"
assert offline["atOrAfterExpiry"] == offline["printerDisconnected"] == offline["unqualifiedOrStaleState"] == "DENY_NEW_DISPATCH"
assert offline["unknownConflict"] == "DENY_UNQUALIFIED_INTERRUPT_OR_REPLAY"
assert offline["cloudRestored"] == "USE_ONLINE_ADMISSION_NO_AUTOMATIC_REPLAY"
assert offline["readOnlyStaleStatus"] == "SHOW_TIMESTAMP_AND_STALE_LABEL"
assert offline["decisionPrecedence"] == ["UNRESOLVED_CONFLICT", "CLOUD_RESTORED_ONLINE_ADMISSION", "OTHER_OFFLINE_DENIALS", "ALLOW_AFTER_GUARDS"]
assert offline["expiryBoundary"] == "DENY_AT_OR_AFTER_MAXIMUM"
action_source = (ROOT.parent.parent / "printer-api/src/main/kotlin/com/nozzleitall/printer/Actions.kt").read_text()
action_declarations = action_source.split("sealed class PrinterAction", 1)[1].split("/** The action as reviewed", 1)[0]
declared_actions = set(re.findall(r"\b(?:data class|object)\s+(\w+)\s*(?:\(|:)", action_declarations))
assert declared_actions == set(offline["allowedActions"]) | set(offline["deniedActions"]), declared_actions
for action, expected_states in offline["allowedPrinterStates"].items():
    declaration = action_declarations.split(f"object {action} : PrinterAction", 1)[1].split("\n    }", 1)[0]
    assert set(re.findall(r"PrinterState\.([A-Z_]+)", declaration)) == set(expected_states), action
offline_cases = data["offlineDecisionCases"]
assert len({case["id"] for case in offline_cases}) == len(offline_cases) == 28
for case in offline_cases:
    assert case["action"] in declared_actions or case["action"] == "FutureMaintenanceCommand"
    assert case["grantAgeSeconds"] >= 0
    if case["unresolvedConflict"]:
        expected = "DENY_UNQUALIFIED_INTERRUPT_OR_REPLAY"
    elif case["cloudAvailable"]:
        expected = "USE_ONLINE_ADMISSION_NO_AUTOMATIC_REPLAY"
    elif (case["action"] not in offline["allowedActions"]
          or case["printerState"] not in offline["allowedPrinterStates"].get(case["action"], [])
          or case["grantAgeSeconds"] >= offline["maxTrustedGrantAgeHours"] * 3600
          or (case["action"] == "Cancel" and not case["consequenceConfirmed"])
          or not all(case[k] for k in ("printerConnected", "trustedGrant", "trustedElapsedTime",
                                          "routeQualified", "printerIdentityMatches", "adapterQualified",
                                          "stateFresh", "durableJournal", "explicitUserAction"))):
        expected = "DENY_NEW_DISPATCH"
    else:
        expected = "ALLOW_AFTER_GUARDS"
    assert case["expected"] == expected, (case["id"], expected)


def step(machine, state, event):
    matches = [t for t in machine["transitions"] if t["from"] == state and t["event"] == event]
    assert len(matches) <= 1, (state, event)
    return matches[0]["to"] if matches else None


for name, machine in data["machines"].items():
    states = set(machine["states"])
    assert len(states) == len(machine["states"])
    assert machine["initial"] in states
    assert set(machine["terminal"]) <= states
    keys = set()
    reached = {machine["initial"]}
    for t in machine["transitions"]:
        assert set(t) == {"from", "event", "to", "guard", "effect"}
        assert t["from"] in states and t["to"] in states
        assert t["event"] and t["guard"] and t["effect"]
        assert t["from"] not in machine["terminal"], (name, t)
        key = (t["from"], t["event"])
        assert key not in keys, (name, key)
        keys.add(key)
    while True:
        next_reached = reached | {t["to"] for t in machine["transitions"] if t["from"] in reached}
        if next_reached == reached:
            break
        reached = next_reached
    assert reached == states, (name, states - reached)
    if name == "attempt":
        # Graph reachability is a model check; it cannot prove that a real guard
        # can be satisfied, nor that a printer obeys a command.
        terminal = set(machine["terminal"])
        for state in states - terminal:
            frontier = {state}
            seen = set()
            while frontier:
                if frontier & terminal:
                    break
                seen |= frontier
                frontier = {t["to"] for t in machine["transitions"] if t["from"] in frontier} - seen
            else:
                raise AssertionError((name, "no terminal path", state))


def follow(path):
    machine = data["machines"][path["machine"]]
    state = machine["initial"]
    for event in path["events"]:
        state = step(machine, state, event)
        if state is None:
            return None
    return state


for path in data["validPaths"]:
    assert path["events"] and follow(path) == path["end"], path
for path in data["forbiddenPaths"]:
    assert path["events"] and path["reason"] and follow(path) is None, path

attempt = data["machines"]["attempt"]
route = data["machines"]["route"]
pairing = data["machines"]["pairing"]
assert step(attempt, "VALIDATED", "PERSIST_DISPATCH") == "DISPATCHING"
assert step(attempt, "DISPATCHING", "UNCERTAIN") == "OUTCOME_UNKNOWN"
assert step(attempt, "DISPATCHING", "PROVE_NO_SEND") == "REJECTED"
pre_send_proof = next(t for t in attempt["transitions"] if t["from"] == "DISPATCHING" and t["event"] == "PROVE_NO_SEND")
assert "independently_persisted" in pre_send_proof["guard"] and "noninvocation_proof" in pre_send_proof["guard"]
assert step(attempt, "OUTCOME_UNKNOWN", "PERSIST_DISPATCH") is None
assert step(attempt, "OUTCOME_UNKNOWN", "REJECT_BEFORE_SEND") is None
assert step(attempt, "OUTCOME_UNKNOWN", "RELEASE_CONFLICT") is None
assert step(attempt, "RECONCILED", "RELEASE_CONFLICT") == "CLOSED"
assert step(attempt, "OUTCOME_UNKNOWN", "REVIEW_UNKNOWN") == "PHYSICAL_UNKNOWN_HELD"
assert step(attempt, "PHYSICAL_UNKNOWN_HELD", "RELEASE_CONFLICT") is None
assert step(attempt, "PHYSICAL_UNKNOWN_HELD", "EVIDENCE_RESOLVED") == "RECONCILED"
assert step(attempt, "OUTCOME_UNKNOWN", "IGNORE_ACK") == "OUTCOME_UNKNOWN"
assert step(attempt, "OUTCOME_UNKNOWN", "PROTOCOL_ACK") is None
assert step(attempt, "OUTCOME_UNKNOWN", "PROVE_NO_SEND") is None
assert step(attempt, "OUTCOME_UNKNOWN", "RECONCILE") == "RECONCILED"
assert step(attempt, "REQUESTED", "DEADLINE") == "REJECTED"
assert step(attempt, "VALIDATED", "RECOVER_PRE_DISPATCH") == "REJECTED"
assert step(attempt, "DISPATCHING", "AUTHORITY_LOST") == "OUTCOME_UNKNOWN"
assert step(route, "HANDOFF_PENDING", "CANNOT_PROVE_ISOLATION") == "FROZEN"
assert step(route, "FROZEN", "COMPLETE_HANDOFF") is None
assert step(route, "FROZEN", "RECOVER") is None
assert step(route, "FROZEN", "UNPAIR") is None
assert step(route, "FROZEN", "RECORD_ISOLATION") == "ISOLATION_CONFIRMED"
assert step(route, "ISOLATION_CONFIRMED", "RECOVER") == "ACTIVE"
assert step(route, "ISOLATION_CONFIRMED", "PROOF_INVALIDATED") == "FROZEN"
assert step(route, "HANDOFF_PENDING", "GRANT_EXPIRED") == "FROZEN"
assert step(pairing, "CONSUMED", "CONSUME") is None
assert step(data["machines"]["deviceGrant"], "ACTIVE", "REVOKE") == "REVOKED"

expected_cases = {
    "lost_ack": ("attempt", "DISPATCHING", "OUTCOME_UNKNOWN"),
    "crash_after_journal": ("attempt", "DISPATCHING", "OUTCOME_UNKNOWN"),
    "proved_no_send": ("attempt", "DISPATCHING", "REJECTED"),
    "partition_handoff": ("route", "HANDOFF_PENDING", "FROZEN"),
    "corrupt_epoch": ("route", "ACTIVE", "FROZEN"),
    "deadline_requested": ("attempt", "REQUESTED", "REJECTED"),
    "deadline_validated": ("attempt", "VALIDATED", "REJECTED"),
    "crash_pre_dispatch": ("attempt", "VALIDATED", "REJECTED"),
    "authority_lost_during_send": ("attempt", "DISPATCHING", "OUTCOME_UNKNOWN"),
    "late_ack": ("attempt", "DISPATCHING", "DISPATCHING"),
    "release_requires_review": ("attempt", "RECONCILED", "CLOSED"),
    "grant_expiry": ("route", "ACTIVE", "FROZEN"),
    "device_revocation": ("deviceGrant", "ACTIVE", "REVOKED"),
    "late_ack_unknown": ("attempt", "OUTCOME_UNKNOWN", "OUTCOME_UNKNOWN"),
    "unknown_physical_held": ("attempt", "OUTCOME_UNKNOWN", "PHYSICAL_UNKNOWN_HELD"),
    "physical_evidence_later": ("attempt", "PHYSICAL_UNKNOWN_HELD", "RECONCILED"),
    "acked_no_evidence": ("attempt", "ACKNOWLEDGED", "OUTCOME_UNKNOWN"),
    "acked_with_evidence": ("attempt", "ACKNOWLEDGED", "RECONCILED"),
    "handoff_expiry": ("route", "HANDOFF_PENDING", "FROZEN"),
    "isolation_proof_invalidated": ("route", "ISOLATION_CONFIRMED", "FROZEN"),
}
cases = {case["id"]: case for case in data["decisionCases"]}
assert len(cases) == len(data["decisionCases"])
for case in data["decisionCases"]:
    assert case["fact"] and case["decision"] and case["mustNot"]
    assert case["decision"] != case["mustNot"]
for case_id, (machine_name, state, outcome) in expected_cases.items():
    case = cases[case_id]
    assert case["kind"] == machine_name and case["state"] == state
    assert case["decision"] == outcome
    assert any(t["from"] == state and t["to"] == outcome for t in data["machines"][machine_name]["transitions"])
event_cases = {
    "late_ack": "IGNORE_ACK",
    "late_ack_unknown": "IGNORE_ACK",
    "acked_no_evidence": "OUTCOME_UNCLEAR",
    "acked_with_evidence": "RECONCILE",
    "handoff_expiry": "GRANT_EXPIRED",
    "isolation_proof_invalidated": "PROOF_INVALIDATED",
}
for case_id, event in event_cases.items():
    case = cases[case_id]
    assert step(data["machines"][case["kind"]], case["state"], event) == case["decision"], case_id

required_decisions = {
    "clock_rollback": "DENY_NEW_DISPATCH",
    "duplicate_intent": "RETURN_STORED_RESULT",
    "new_id_conflict": "DENY_NEW_DISPATCH",
    "unsupported_stop": "INTERRUPT_UNAVAILABLE",
    "qualified_interrupt": "SEPARATE_REVIEWED_ATTEMPT",
    "cross_workshop": "DENY_WITHOUT_DISCLOSURE",
    "dns_rebind": "DENY_CONNECT",
    "pair_replay": "DENY_GRANT",
    "upload_only": "NO_COMMAND_ATTEMPT",
    "broker_capacity": "REJECT_NO_SEND",
    "wrong_pair_scope": "DENY_GRANT",
    "redirected_target": "DENY_CONNECT",
    "lost_journal": "DENY_NEW_DISPATCH",
    "executor_unreachable": "REJECT_NO_SEND",
    "unpair_while_frozen": "FROZEN",
}
for case_id, decision in required_decisions.items():
    assert cases[case_id]["decision"] == decision

axes = data["releaseMatrixAxes"]
assert set(axes["routeModes"]) == {"connector-managed", "direct-local", "vendor-managed"}
assert set(axes["cellStates"]) == {"SUPPORTED_WITH_EVIDENCE", "UNSUPPORTED_WITH_REASON", "UNTESTED"}
assert set(axes["desktop"]) == {"running", "off"}
assert set(axes["connectivity"]) == {"online", "offline", "partition"}
assert axes["modelFirmware"] == "exact_model_and_firmware_required_per_cell"
assert set(axes["executorCount"]) == {"one", "zero", "competing"}
assert set(axes["executor"]) == {"designated-mobile", "designated-desktop", "independent-connector", "qualified-vendor"}
assert {"Motion", "Thermal", "Extrusion", "JobLifecycle", "ReadOnly"} <= set(axes["commandClasses"])

guard_cases = data["guardDecisionCases"]
assert len({c["id"] for c in guard_cases}) == len(guard_cases)
for case in guard_cases:
    if case["kind"] == "routeIsolation":
        accepted = all(case[k] for k in ("oldHolderIsolated", "oldGrantRevoked", "higherEpochPersisted", "conflictingAttemptsDisposed")) and (case["freezeCause"] != "EPOCH_CORRUPT" or case["authoritativeEpochReconstructed"])
        expected = "RECORD_ISOLATION" if accepted else "DENY_RECOVERY"
        assert case["expected"] == expected, case["id"]
        if accepted:
            assert step(route, "FROZEN", expected) == "ISOLATION_CONFIRMED"
    elif case["kind"] == "pairingConsume":
        expected = "DENY_GRANT" if case["revocationCommittedBefore"] else "EXPIRE" if case["expired"] else "DENY_GRANT" if case["alreadyUsed"] or not case["scopeMatches"] or not case["ownerConfirmed"] else "CONSUME"
        assert case["expected"] == expected, case["id"]
        assert case["consumeCASWins"] == (expected == "CONSUME"), case["id"]
        if expected != "DENY_GRANT":
            assert step(pairing, "ISSUED", expected) is not None
    elif case["kind"] == "dispatchAdmission":
        expected = "DEADLINE" if not case["deadlineValid"] else "PERSIST_DISPATCH" if all(case[k] for k in ("authorized", "epochTrusted", "identityMatches", "capabilityCurrent", "stateFresh", "confirmed", "noConflict")) else "REJECT_BEFORE_SEND"
        assert case["expected"] == expected, case["id"]
        assert step(attempt, "VALIDATED", expected) is not None
    elif case["kind"] == "noSendProof":
        assert case["state"] in {"DISPATCHING", "OUTCOME_UNKNOWN"}, case["id"]
        proved = case["persistedNonInvocationProof"] and not case["transportCallPossible"]
        expected = ("PROVE_NO_SEND" if case["state"] == "DISPATCHING" else "RECONCILE") if proved else "HOLD_UNKNOWN"
        assert case["expected"] == expected, case["id"]
        if expected == "PROVE_NO_SEND":
            assert step(attempt, "DISPATCHING", expected) == "REJECTED"
        elif expected == "RECONCILE":
            assert step(attempt, "OUTCOME_UNKNOWN", expected) == "RECONCILED"
        else:
            assert step(attempt, "DISPATCHING", "UNCERTAIN") == "OUTCOME_UNKNOWN"
            assert step(attempt, "OUTCOME_UNKNOWN", "REVIEW_UNKNOWN") == "PHYSICAL_UNKNOWN_HELD"
    elif case["kind"] == "releaseConflict":
        expected = "RELEASE_CONFLICT" if all(case[k] for k in ("physicalOutcomeKnown", "separateAdmissionApproved", "currentAuthority")) else "DENY_RELEASE"
        assert case["expected"] == expected, case["id"]
        if expected == "RELEASE_CONFLICT":
            assert step(attempt, "RECONCILED", expected) == "CLOSED"
    else:
        raise AssertionError(case["kind"])

print(
    f"PASS: {len(data['machines'])} machines, "
    f"{sum(len(m['transitions']) for m in data['machines'].values())} transitions, "
    f"{len(data['validPaths'])} valid paths, {len(data['forbiddenPaths'])} forbidden paths, "
    f"{len(data['decisionCases'])} decision cases, {len(guard_cases)} guard cases, "
    f"{len(offline_cases)} offline policy cases; planning model only"
)

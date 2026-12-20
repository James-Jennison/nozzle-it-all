#!/usr/bin/env python3
"""Static shape and selected semantic checks for proposed P0-B fixtures only."""
import json
import math
from pathlib import Path
from jsonschema import Draft202012Validator, FormatChecker

ROOT = Path(__file__).resolve().parent
def reject_nonfinite(value):
    raise ValueError(f"Non-finite JSON number: {value}")


def parse_finite_float(value):
    number = float(value)
    if not math.isfinite(number):
        raise ValueError(f"Non-finite JSON number: {value}")
    return number


schema = json.loads((ROOT / "nia-p0b-draft.schema.json").read_text(), parse_constant=reject_nonfinite, parse_float=parse_finite_float)
fixtures = json.loads((ROOT / "nia-p0b-fixtures.json").read_text(), parse_constant=reject_nonfinite, parse_float=parse_finite_float)
transitions = json.loads((ROOT / "nia-p0b-transitions.json").read_text(), parse_constant=reject_nonfinite, parse_float=parse_finite_float)
Draft202012Validator.check_schema(schema)
assert fixtures["schemaRevision"] == 1
assert transitions["contractRevision"] == fixtures["schemaRevision"]
for malformed_number in ("NaN", "Infinity", "-Infinity", "1e999"):
    try:
        json.loads(f"{{\"value\":{malformed_number}}}", parse_constant=reject_nonfinite, parse_float=parse_finite_float)
    except ValueError:
        pass
    else:
        raise AssertionError(f"Non-finite number accepted: {malformed_number}")


def semantic_errors(definition, value):
    errors = []
    if definition == "entityRecord":
        primary_key = {
            "projectRevision": "revisionId", "projectHead": "projectId", "preparedArtifact": "artifactId",
            "printJob": "jobId", "attempt": "attemptId", "outcome": "attemptId", "queue": "queueId",
            "spool": "spoolId", "residence": "residenceId", "dryingSession": "sessionId",
            "sensorLink": "sensorId", "alertProfile": "profileId", "preferences": "deviceId",
            "consumption": "consumptionId", "observation": "observationId", "printer": "printerId",
        }.get(value["payload"]["kind"])
        if primary_key is None or value["id"] != value["payload"].get(primary_key):
            errors.append("entity envelope/payload identity mismatch")
    if definition == "snapshotPage" and value["complete"]:
        ack = value["ack"]
        if ack and (ack["datasetEpoch"] != value["datasetEpoch"] or ack["cursor"] != value["snapshotCursor"]):
            errors.append("snapshot acknowledgement mismatch")
    if definition == "changePage" and not value["hasMore"]:
        ack = value["ack"]
        if ack and (ack["datasetEpoch"] != value["datasetEpoch"] or ack["cursor"] != value["nextCursor"]):
            errors.append("change acknowledgement mismatch")
    if definition == "changePage":
        prior = value["priorSequence"]
        sequences = [event["sequence"] for event in value["events"]]
        if sequences != list(range(prior + 1, prior + 1 + len(sequences))):
            errors.append("change event sequence gap")
        if value["lastSequence"] != prior + len(sequences):
            errors.append("change page last sequence mismatch")
    if definition == "queueImportRecord" and value["availability"] != "QUARANTINED_INVALID_RECORD":
        if not value["sourceQueueItemId"] or not value["sourceFileName"]:
            errors.append("non-quarantined queue row needs source identity and filename")
    if definition == "mutationRequest":
        body = value["body"]
        target_field = {
            "SAVE_PROJECT": "projectId",
            "CHOOSE_PROJECT_HEAD": "projectId",
            "REORDER_QUEUE": "queueId",
            "MOVE_SPOOL": "spoolId",
            "ASSESS_OUTCOME": "attemptId",
            "DELETE_ENTITY": "entityId",
        }.get(body["kind"])
        target = body.get(target_field) if target_field else None
        if target and target != value["entityId"]:
            errors.append("mutation target mismatch")
        if value["baseRevision"] == 0 and body["kind"] != "SAVE_PROJECT":
            errors.append("zero base revision only permits new project creation")
        if value["baseRevision"] == 0 and body["kind"] == "SAVE_PROJECT" and body["parentRevisionId"] is not None:
            errors.append("new project cannot name an existing parent revision")
    if definition == "uploadFinalizeResult":
        if value["state"] == "PUBLISHED" and (not value["artifactId"] or not value["publishedDigest"]):
            errors.append("published upload lacks artifact ID or digest")
        if value["state"] != "PUBLISHED" and (value["artifactId"] or value["publishedDigest"]):
            errors.append("failed upload claims publication")
    if definition == "outcome":
        if (value["assessment"] == "UNREVIEWED") != (value["assessedAtMs"] is None):
            errors.append("assessment timestamp mismatch")
    if definition == "alertProfile":
        if not all(math.isfinite(value[k]) for k in ("minimum", "maximum")):
            errors.append("alert range must be finite")
        if value["minimum"] >= value["maximum"]:
            errors.append("alert range inverted")
        if value["channel"] == "HUMIDITY" and not (0 <= value["minimum"] < value["maximum"] <= 100):
            errors.append("humidity range outside 0-100 percent RH")
    if definition in ("residence", "sensorLink"):
        start_key, end_key = ("fromMs", "untilMs") if definition == "residence" else ("linkedFromMs", "linkedUntilMs")
        if value[end_key] is not None and value[end_key] <= value[start_key]:
            errors.append("interval end must follow start")
    if definition == "dryingSession" and value["endedAtMs"] is not None and value["endedAtMs"] <= value["startedAtMs"]:
        errors.append("drying session end must follow start")
    if definition == "plateIdentityMap":
        if (value["mappingState"] == "MATCHED") != (value["stablePlateId"] is not None):
            errors.append("plate mapping state/id mismatch")
    if definition == "observation" and not math.isfinite(value["value"]):
        errors.append("observation value must be finite")
    return errors


seen = set()
for case in fixtures["cases"]:
    assert case["name"] not in seen, case["name"]
    seen.add(case["name"])
    definition = case["definition"]
    assert definition in schema["$defs"], definition
    validator = Draft202012Validator({"$schema": schema["$schema"], "$defs": schema["$defs"], "$ref": f"#/$defs/{definition}"}, format_checker=FormatChecker())
    schema_errors = list(validator.iter_errors(case["value"]))
    semantic = semantic_errors(definition, case["value"]) if not schema_errors else []
    errors = schema_errors + semantic
    actual = not errors
    assert actual == case["valid"], f"{case['name']}: expected {case['valid']}, got {actual}: {errors}"
for pair in fixtures["migrationPairs"]:
    first, second = pair["first"], pair["second"]
    key = lambda row: (row["sourceInstallationId"], row["sourceHistoryIndexDigest"], row["sourceOrdinal"])
    assert (key(first) != key(second)) == pair["expectedDistinct"], pair["name"]
    assert (first["mappedHistoryId"] != second["mappedHistoryId"]) == pair["expectedDistinct"], pair["name"]
for pair in fixtures["queuePairs"]:
    first, second = pair["first"], pair["second"]
    key = lambda row: (row["sourceInstallationId"], row["originalIndexDigest"], row["sourceOrdinal"])
    assert (key(first) != key(second)) == pair["expectedDistinct"], pair["name"]
    assert (first["mappedQueueItemId"] != second["mappedQueueItemId"]) == pair["expectedDistinct"], pair["name"]
for series in fixtures["snapshotSeries"]:
    pages = series["pages"]
    first = pages[0]
    valid = all(
        page["snapshotId"] == first["snapshotId"]
        and page["datasetEpoch"] == first["datasetEpoch"]
        and page["snapshotCursor"] == first["snapshotCursor"]
        and page["pageIndex"] == index
        and page["complete"] == (index == len(pages) - 1)
        for index, page in enumerate(pages)
    )
    for page in pages:
        shape = Draft202012Validator({"$schema": schema["$schema"], "$defs": schema["$defs"], "$ref": "#/$defs/snapshotPage"}, format_checker=FormatChecker())
        valid = valid and not list(shape.iter_errors(page)) and not semantic_errors("snapshotPage", page)
    assert valid == series["valid"], series["name"]
for pair in fixtures["uploadPairs"]:
    reservation, finalize, result = pair["reservation"], pair["finalize"], pair["result"]
    for definition, value in (("uploadReservation", reservation), ("uploadFinalizeRequest", finalize), ("uploadFinalizeResult", result)):
        shape = Draft202012Validator({"$schema": schema["$schema"], "$defs": schema["$defs"], "$ref": f"#/$defs/{definition}"}, format_checker=FormatChecker())
        assert not list(shape.iter_errors(value)), pair["name"]
    valid = (
        reservation["uploadId"] == finalize["uploadId"]
        and reservation["digest"] == finalize["digest"]
        and reservation["reservedBytes"] == finalize["sizeBytes"]
        and reservation["installationId"] == finalize["installationId"]
        and all(reservation[key] == result[key] for key in ("uploadId", "mediaType", "targetEntityId", "targetRevision", "projectRevisionId", "plateId"))
        and finalize["digest"] == result["publishedDigest"]
    )
    assert valid == pair["valid"], pair["name"]
for pair in fixtures["idempotencyPairs"]:
    left, right = pair["left"], pair["right"]
    for side in (left, right):
        shape = Draft202012Validator({"$schema": schema["$schema"], "$defs": schema["$defs"], "$ref": "#/$defs/uploadStartRequest"}, format_checker=FormatChecker())
        assert not list(shape.iter_errors(side["request"])), pair["name"]
    def lookup_key(side):
        request = side["request"]
        return (side["workshopId"], request["installationId"], request["operationId"])
    def normalized_intent(side):
        request = side["request"]
        intent = {key: value for key, value in request.items() if key not in ("ack", "operationId")}
        return json.dumps({"workshopId": side["workshopId"], "operationKind": "UPLOAD_START", "intent": intent}, sort_keys=True, separators=(",", ":"))
    assert (lookup_key(left) == lookup_key(right)) == pair["sameKey"], pair["name"]
    assert (normalized_intent(left) == normalized_intent(right)) == pair["sameFingerprint"], pair["name"]
for series in fixtures["changeSeries"]:
    expected = series["persistedLastSequence"]
    valid = True
    for page in series["pages"]:
        valid = valid and page["priorSequence"] == expected and not semantic_errors("changePage", page)
        expected = page["lastSequence"]
    assert valid == series["valid"], series["name"]

for machine_name, machine in transitions["machines"].items():
    states = set(machine["states"])
    assert len(states) == len(machine["states"]) and machine["initial"] in states, machine_name
    terminal = set(machine.get("terminal", []))
    assert terminal <= states, machine_name
    keys = set()
    reachable = {machine["initial"]}
    for transition in machine["transitions"]:
        assert transition["from"] in states and transition["to"] in states, machine_name
        assert transition["from"] not in terminal, machine_name
        key = (transition["from"], transition["event"], transition["guard"])
        assert key not in keys, (machine_name, key)
        keys.add(key)
    while True:
        expanded = reachable | {t["to"] for t in machine["transitions"] if t["from"] in reachable}
        if expanded == reachable:
            break
        reachable = expanded
    assert reachable == states, (machine_name, states - reachable)
assert set(transitions["machines"]["uploadReservation"]["states"]) == set(schema["$defs"]["uploadReservation"]["properties"]["state"]["enum"])
sync_machine = transitions["machines"]["syncClient"]

def follow_path(machine_name, steps):
    machine = transitions["machines"][machine_name]
    state = machine["initial"]
    has_committed_snapshot = False
    for event in steps:
        matches = [t for t in machine["transitions"] if t["from"] == state and t["event"] == event]
        if machine_name == "syncClient" and len(matches) > 1:
            guard = "hasCommittedSnapshot_true" if has_committed_snapshot else "hasCommittedSnapshot_false"
            matches = [t for t in matches if t.get("guard") == guard]
        assert len(matches) == 1, (state, event, len(matches))
        state = matches[0]["to"]
        if machine_name == "syncClient" and event == "COMPLETE_SNAPSHOT":
            has_committed_snapshot = True
    return state

for case in sync_machine["raceDecisionCases"]:
    steps = ["BEGIN_SNAPSHOT", "COMPLETE_SNAPSHOT", "SYNC_INVALIDATED", "BEGIN_SNAPSHOT"] if case["priorCommitted"] else ["BEGIN_SNAPSHOT"]
    steps += ["COMPLETE_SNAPSHOT", "SYNC_INVALIDATED"] if case["completionFirst"] else ["SYNC_INVALIDATED"]
    assert follow_path("syncClient", steps) == case["expected"], case["name"]
assert follow_path("syncClient", ["BEGIN_SNAPSHOT", "COMPLETE_SNAPSHOT", "VALID_CHANGE_PAGE", "SYNC_INVALIDATED"]) == "MUST_RECONCILE"
for state in ("UNINITIALIZED", "SNAPSHOT_STAGING", "MUST_RECONCILE"):
    matches = [t for t in sync_machine["transitions"] if t["from"] == state and t["event"] == "REJECT_CHANGE_PAGE"]
    assert len(matches) == 1 and matches[0]["to"] == state and matches[0]["effect"] == "discard_page_without_cursor_or_snapshot_commit_keep_drafts", state

for path in transitions["examplePaths"]:
    assert follow_path(path["machine"], path["steps"]) == path["expected"], path["name"]
for path in transitions["invalidPaths"]:
    machine = transitions["machines"][path["machine"]]
    state = follow_path(path["machine"], path["prefix"])
    assert not any(t["from"] == state and t["event"] == path["forbiddenEvent"] for t in machine["transitions"]), path["name"]
delete_review = transitions["machines"]["deletionReview"]
assert delete_review["decisionPriority"] == [
    "review_expired", "unexpired_revision_or_references_changed", "unexpired_matching_revision_and_references",
]
for case in delete_review["decisionCases"]:
    result = "DELETE_ATTEMPT_EXPIRED" if case["expired"] else "DELETE_ATTEMPT_STALE" if case["changed"] else "DELETE_COMMIT"
    assert result == case["expectedEvent"], case["name"]
    assert any(t["from"] == "ISSUED" and t["event"] == result and t["to"] == {"DELETE_ATTEMPT_EXPIRED": "EXPIRED", "DELETE_ATTEMPT_STALE": "STALE", "DELETE_COMMIT": "CONSUMED"}[result] for t in delete_review["transitions"]), case["name"]
for case in delete_review["passiveDecisionCases"]:
    result = "DEADLINE" if case["expired"] else "TARGET_CHANGED" if case["changed"] else None
    assert result == case["expectedEvent"], case["name"]
    if result is not None:
        assert any(t["from"] == "ISSUED" and t["event"] == result and t["to"] == {"DEADLINE": "EXPIRED", "TARGET_CHANGED": "STALE"}[result] for t in delete_review["transitions"]), case["name"]
for case in delete_review["terminalReplayCases"]:
    assert case["state"] in delete_review["terminal"]
    assert case["expected"] == "RETURN_STORED_TERMINAL"
    assert not any(t["from"] == case["state"] and t["event"] == case["incomingEvent"] for t in delete_review["transitions"])
for case in delete_review["terminalAuthCases"]:
    result = "RETURN_STORED_TERMINAL" if case["authorized"] else "UNAUTHORIZED_WITHOUT_TERMINAL_DISCLOSURE"
    assert result == case["expected"], case["name"]
upload_machine = transitions["machines"]["uploadReservation"]
for case in upload_machine["recoveryDecisionCases"]:
    if case["expired"]:
        result = "DEADLINE"
    elif case["state"] == "RESERVED":
        result = "RECOVER_DIRTY_RESERVATION" if case["dirtyReserved"] else "RECOVER_RESERVATION"
    else:
        result = {"UPLOADING": "RECOVER_UPLOAD", "FINALIZING": "RECOVER_FINALIZE"}[case["state"]]
    assert result == case["expectedEvent"], case["name"]
    assert any(t["from"] == case["state"] and t["event"] == result for t in upload_machine["transitions"]), case["name"]
for case in upload_machine["uploadVerificationCases"]:
    result = "DEADLINE" if case["expired"] else "RESUME_UPLOAD" if case["stagedBytesValid"] else "CANCEL_OR_STAGING_FAILURE"
    assert result == case["expectedEvent"], case["name"]
    assert any(t["from"] == "UPLOADING" and t["event"] == result for t in upload_machine["transitions"]), case["name"]
for case in upload_machine["finalizeRecoveryCases"]:
    result = "DEADLINE" if case["expired"] else "REJECT_FINALIZE" if case["validationFailed"] else "RECOVER_FINALIZE"
    assert result == case["expectedEvent"], case["name"]
    assert any(t["from"] == "FINALIZING" and t["event"] == result for t in upload_machine["transitions"]), case["name"]
for case in upload_machine["publicationDecisionCases"]:
    result = "DEADLINE" if case["expired"] else "REJECT_FINALIZE" if case["targetChanged"] or case["authorityLost"] or case["fenceLost"] else "COMMIT_PUBLICATION"
    assert result == case["expectedEvent"], case["name"]
    assert any(t["from"] == "FINALIZING" and t["event"] == result for t in upload_machine["transitions"]), case["name"]
assert {case["state"] for case in upload_machine["terminalRecoveryCases"]} == set(upload_machine["terminal"])
assert all(case["expected"] == "RETURN_STORED_RESULT" for case in upload_machine["terminalRecoveryCases"])
preflight = transitions["mutationPreflight"]
assert preflight["orderedChecks"] == [
    "AUTHENTICATE_AND_AUTHORIZE_WORKSHOP", "LOOKUP_IDEMPOTENCY_KEY_AND_COMPARE_NORMALIZED_INTENT",
    "CHECK_SNAPSHOT_ACK", "CHECK_CURSOR", "CHECK_BASE_REVISION",
]
for case in preflight["cases"]:
    if not case["authorized"]:
        result = "UNAUTHORIZED"
    elif case["storedIntent"] == "SAME":
        result = "RETURN_STORED_RESULT"
    elif case["storedIntent"] == "CHANGED":
        result = "IDEMPOTENCY_KEY_REUSE"
    elif not case["ackValid"]:
        result = "SNAPSHOT_ACK_EXPIRED"
    elif not case["cursorValid"]:
        result = "CURSOR_EXPIRED"
    elif not case["baseRevisionValid"]:
        result = "REVISION_CONFLICT"
    else:
        result = "ACCEPT_FOR_COMMIT"
    assert result == case["expected"], case["name"]
for case in fixtures["ackIssuanceCases"]:
    issued, ack_expiry, cursor_expiry = (case[key] for key in ("issuedAtMs", "ackExpiresAtMs", "cursorExpiresAtMs"))
    assert all(type(value) is int and 0 <= value <= 9007199254740991 for value in (issued, ack_expiry, cursor_expiry)), case["id"]
    can_issue = issued < ack_expiry <= cursor_expiry
    assert can_issue is case["expectIssue"], case["id"]
print(f"PASS: schema meta-validation, {len(seen)} shape/semantic fixtures, {len(fixtures['migrationPairs'])} history pairs, {len(fixtures['queuePairs'])} queue pairs, {len(fixtures['snapshotSeries'])} snapshot series, {len(fixtures['changeSeries'])} change series, {len(fixtures['uploadPairs'])} upload pairs, {len(fixtures['idempotencyPairs'])} idempotency pairs, {len(transitions['machines'])} transition machines, {len(transitions['examplePaths'])} paths, {len(transitions['invalidPaths'])} forbidden paths, {len(preflight['cases'])} preflight cases, {len(fixtures['ackIssuanceCases'])} ack issuance cases")

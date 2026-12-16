#!/usr/bin/env bash
# End-to-end check that a Snapmaker U1 project mapped by hand to its third or fourth toolhead slices.
#
# filament_printable is a bit mask per extruder whose values were written for one- or two-extruder printers;
# every U1 filament profile carries 3 ("both"). A project made from the shipped U1 presets with four filaments
# has its object moved to filament 3 or 4 and the filament map, the project's and the plate's, set to Manual
# 1,2,3,4; it must slice, with that
# filament printed by the toolhead it was mapped to. A filament restricted to the first extruder (1) and mapped
# to the fourth must still be refused. The edited project lists one nozzle_volume_type for four extruders, as
# older U1 projects do, which the CLI must read within bounds.
#
# usage: test_cli_u1_toolhead_printable.sh <orca-slicer binary> <python3> <resources/profiles/Snapmaker>
set -u

BIN="${1:-}"
PY="${2:-python3}"
PROFILES="${3:-}"
# 77 is the test's SKIP_RETURN_CODE.
[ -x "$BIN" ] || { echo "SKIP: orca-slicer binary not found: $BIN"; exit 77; }
[ -d "$PROFILES" ] || { echo "FAIL: profiles directory not found: $PROFILES"; exit 1; }

WORK="$(mktemp -d "${TMPDIR:-/tmp}/orca-cli-u1-toolheads.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

"$PY" - "$WORK/cube.stl" <<'PYEOF'
import sys

v = [(x, y, z) for z in (0, 10) for y in (0, 10) for x in (0, 10)]
with open(sys.argv[1], "w") as f:
    f.write("solid cube\n")
    for a, b, c, d in ((0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5)):
        for tri in ((v[a], v[b], v[c]), (v[a], v[c], v[d])):
            f.write("facet normal 0 0 0\nouter loop\n")
            for p in tri:
                f.write("vertex %g %g %g\n" % p)
            f.write("endloop\nendfacet\n")
    f.write("endsolid cube\n")
PYEOF

# slice <tag> <input> [option...]: slice into $WORK/<tag>/ with a fresh data directory; leaves the exit code in $RC.
slice() {
    local out="$WORK/$1" input="$2"; shift 2
    mkdir -p "$out"
    timeout 300 "$BIN" --datadir "$out/datadir" "$@" --slice 0 --outputdir "$out" --export-3mf out.3mf "$input" > "$out/log" 2>&1
    RC=$?
}

FIL="$PROFILES/filament/Generic PLA @U1 0.4 nozzle.json"
slice base "$WORK/cube.stl" \
    --load-settings "$PROFILES/machine/Snapmaker U1 (0.4 nozzle).json;$PROFILES/process/0.20 Standard @Snapmaker U1 (0.4 nozzle).json" \
    --load-filaments "$FIL;$FIL;$FIL;$FIL"
[ "$RC" = 0 ] || { echo "FAIL: base: orca-slicer exited $RC"; tail -n 40 "$WORK/base/log"; exit 1; }

# mapped <src> <dst> <filament> [printable]: the object on <filament>, the map Manual 1,2,3,4, and optionally
# that filament's filament_printable set (and listed as changed, so the project's value is kept).
mapped() {
    "$PY" - "$@" <<'PYEOF'
import json, re, sys, zipfile

src, dst, filament = sys.argv[1], sys.argv[2], int(sys.argv[3])
printable = sys.argv[4] if len(sys.argv) > 4 else None
zin = zipfile.ZipFile(src)
with zipfile.ZipFile(dst, "w", zipfile.ZIP_DEFLATED) as zout:
    for item in zin.infolist():
        data = zin.read(item.filename)
        if item.filename == "Metadata/project_settings.config":
            c = json.loads(data)
            assert len(c["filament_settings_id"]) == 4, c["filament_settings_id"]
            # A U1 project may keep one nozzle_volume_type for its four extruders (older projects do); the CLI
            # must read such a list per extruder within bounds, so the edited project lists only the first.
            # Listed as changed in the printer's entry (the last), so the project's value is kept.
            c["nozzle_volume_type"] = c["nozzle_volume_type"][:1]
            diff = c.get("different_settings_to_system", [])
            keys = [k for k in diff[-1].split(";") if k]
            if "nozzle_volume_type" not in keys:
                diff[-1] = ";".join(keys + ["nozzle_volume_type"])
            c["different_settings_to_system"] = diff
            c["filament_map_mode"] = "Manual"
            c["filament_map"] = ["1", "2", "3", "4"]
            if printable is not None:
                c["filament_printable"] = ["3"] * 4
                c["filament_printable"][filament - 1] = printable
                diff = c.get("different_settings_to_system", [])
                index = filament  # entry 0 is the process, then one per filament, then the printer
                keys = [k for k in diff[index].split(";") if k] if index < len(diff) else []
                if "filament_printable" not in keys:
                    keys.append("filament_printable")
                diff[index] = ";".join(keys)
                c["different_settings_to_system"] = diff
            data = json.dumps(c, indent=4).encode()
        elif item.filename == "Metadata/model_settings.config":
            text = data.decode()
            text, n = re.subn(r'(<metadata key="extruder" value=")\d+(")', r"\g<1>%d\g<2>" % filament, text)
            assert n >= 1, "no extruder key in model_settings.config"
            # The plate keeps its own map, which is what slicing reads.
            text, n = re.subn(r'(<metadata key="filament_map_mode" value=")[^"]*(")', r"\g<1>Manual\g<2>", text)
            assert n == 1, "no plate filament_map_mode"
            text, n = re.subn(r'(<metadata key="filament_maps" value=")[^"]*(")', r"\g<1>1 2 3 4\g<2>", text)
            assert n == 1, "no plate filament_maps"
            data = text.encode()
        elif item.filename == "Metadata/slice_info.config":
            # The slice result of the source project names its map too, and loading takes it over the plate's.
            data = re.sub(r'(<metadata key="filament_maps" value=")[^"]*(")', r"\g<1>1 2 3 4\g<2>", data.decode()).encode()
        zout.writestr(item, data)
PYEOF
}

# The tool a filament prints with: U1 G-code selects a toolhead with T<n>, counted from 0.
tools_used() {
    "$PY" - "$1" <<'PYEOF'
import re, sys, zipfile

z = zipfile.ZipFile(sys.argv[1])
names = [n for n in z.namelist() if n.endswith(".gcode")]
gcode = z.read(names[0]).decode("utf-8", "replace")
print(" ".join(sorted(set(re.findall(r"^T(\d+)\b", gcode, re.M)))))
PYEOF
}

for filament in 3 4; do
    mapped "$WORK/base/out.3mf" "$WORK/t$filament.3mf" "$filament" || { echo "FAIL: could not edit the project for T$filament"; exit 1; }
    slice "t$filament" "$WORK/t$filament.3mf"
    [ "$RC" = 0 ] || { echo "FAIL: filament $filament mapped to toolhead $filament: orca-slicer exited $RC"; grep -a "return_code\|error_string" "$WORK/t$filament/result.json"; exit 1; }
    tools="$(tools_used "$WORK/t$filament/out.3mf")"
    [ "$tools" = "$((filament - 1))" ] || { echo "FAIL: filament $filament mapped to toolhead $filament printed with tools '$tools'"; exit 1; }
    echo "PASS: filament $filament mapped to toolhead $filament slices and prints with T$((filament - 1))"
done

mapped "$WORK/base/out.3mf" "$WORK/restricted.3mf" 4 1 || { echo "FAIL: could not edit the restricted project"; exit 1; }
slice restricted "$WORK/restricted.3mf"
[ "$RC" != 0 ] || { echo "FAIL: a filament printable on the first extruder only, mapped to the fourth, was sliced"; exit 1; }
grep -q '"return_code": -68' "$WORK/restricted/result.json" || { echo "FAIL: the restricted filament was refused for another reason"; cat "$WORK/restricted/result.json"; exit 1; }
echo "PASS: a filament printable on the first extruder only is refused on the fourth"
exit 0

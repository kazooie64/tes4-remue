#!/usr/bin/env python3
"""Run and independently qualify shared-write/shared-read on authentic trainer/bed slots.

The input trainer output is immutable. Both authentic saves are copied into one
disposable profile, then the two ordinary Shipping scenarios run in separate
processes against that profile. Decoder outputs and phase artifacts are kept in
the new output directory for review.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
from typing import Any

HERE = Path(__file__).resolve().parent
FACTORY = HERE.parents[2]
DECODER = HERE / "read_shared_slot.py"
STOCK_JOURNAL = HERE / "stock-una-journal-01.json"
STOCK_ORANGES = HERE / "stock-oranges-01.json"
SLOT_NAMES = {"A": "OblivionParitySlot1.sav", "B": "OblivionParitySlot2.sav"}
ORANGE_REF, ORANGE_BASE, SECOND_ORANGE = "03FEA3", "07588E", "03FEB4"
ULFGAR_REF, ULFGAR_BASE, ULFGAR_CELL = "00BC82", "00A27B", "0308D3"
HOUSE_CELL = "0308D3"
EXPECTED_SKILLS = 21
POSITION_AXIS_TOLERANCE_CM = 0.01
POSITION_EUCLIDEAN_TOLERANCE_CM = 0.1
YAW_TOLERANCE_DEG = 0.01


def sha(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def read_json(path: Path) -> Any:
    return json.loads(path.read_text(encoding="utf-8-sig"))


def form_id(value: Any) -> str:
    """Normalize FormIDs from either bare hex or plugin:hex keys."""
    if not isinstance(value, str):
        return ""
    tail = value.rsplit(":", 1)[-1].strip()
    tail = tail.upper().removeprefix("0X")
    if tail and all(c in "0123456789ABCDEF" for c in tail):
        return f"{int(tail, 16):06X}"
    return tail


def cell_key(value: Any) -> str:
    if not isinstance(value, str):
        return ""
    # Keep plugin identity when supplied; only normalize hexadecimal suffix.
    if ":" in value:
        plugin, local = value.rsplit(":", 1)
        if all(c in "0123456789abcdefABCDEF" for c in local):
            return plugin.casefold() + ":" + local.upper().zfill(6)
    return value.strip().casefold()


def check(checks: dict[str, bool], diagnostics: list[dict], name: str,
          passed: bool, expected: Any = None, actual: Any = None, note: str = "") -> None:
    checks[name] = bool(passed)
    if not passed:
        diagnostics.append({"check": name, "expected": expected, "actual": actual, "note": note})


def normalized_pair_state(decoded: dict) -> dict:
    return {
        "cell": decoded.get("cell"), "xp": decoded.get("xp"), "level": decoded.get("level"),
        "pending": decoded.get("pending"), "gold": decoded.get("gold"),
        "lessons_used_this_level": decoded.get("lessons"), "skills": decoded.get("skills"),
        "attributes": decoded.get("attributes"), "inventory": decoded.get("inventory"),
        "collected_refs": decoded.get("removed"), "saved_npc_actors": decoded.get("actors"),
        "se38_journal": decoded.get("journal"), "se38_done": decoded.get("done"),
        "se38_stage": decoded.get("stage"), "snapshot_player_cell": decoded.get("cell"),
        "snapshot_player_yaw": pose_yaw(decoded.get("pose")),
        "snapshot_player_location": pose_location(decoded.get("pose")),
    }


def normalized_receipt_state(state: dict) -> dict:
    skills = state.get("skills", {})
    if isinstance(skills, list):
        skills = {row.get("key", row.get("SkillKey")): row.get("rank", row.get("Rank"))
                  for row in skills if isinstance(row, dict)}
    return {
        "cell": state.get("cell"), "xp": state.get("xp"), "level": state.get("level"),
        "pending": state.get("pending"), "gold": state.get("gold"),
        "lessons_used_this_level": state.get("lessons_used_this_level"), "skills": skills,
        "attributes": state.get("attributes"), "inventory": state.get("inventory"),
        "collected_refs": state.get("collected_refs"), "saved_npc_actors": state.get("saved_npc_actors"),
        "se38_journal": state.get("se38_journal"), "se38_done": state.get("se38_done"),
        "se38_stage": state.get("se38_stage"), "snapshot_player_cell": state.get("snapshot_player_cell"),
        "snapshot_player_yaw": state.get("snapshot_player_yaw"),
        "snapshot_player_location": state.get("snapshot_player_location"),
    }


def pose_location(pose: Any) -> list[float] | None:
    if not isinstance(pose, dict):
        return None
    values = pose.get("Translation")
    if not isinstance(values, list) or len(values) != 3:
        return None
    try:
        result = [float(v) for v in values]
    except (TypeError, ValueError):
        return None
    return result if all(math.isfinite(v) for v in result) else None


def pose_yaw(pose: Any) -> float | None:
    if not isinstance(pose, dict):
        return None
    q = pose.get("Rotation")
    if not isinstance(q, list) or len(q) != 4:
        return None
    try:
        x, y, z, w = [float(v) for v in q]
    except (TypeError, ValueError):
        return None
    yaw = math.degrees(math.atan2(2.0 * (w * z + x * y), 1.0 - 2.0 * (y * y + z * z)))
    return yaw if math.isfinite(yaw) else None


def wrapped_degrees(a: float, b: float) -> float:
    return abs((a - b + 180.0) % 360.0 - 180.0)


def bool_value(value: Any) -> bool | None:
    if isinstance(value, bool):
        return value
    if isinstance(value, dict) and "serialized_bool_flag" in value:
        flag = value.get("serialized_bool_flag")
        if flag in (0, 16):
            return flag == 16
    return None


def run_process(exe: Path, phase: str, profile: Path, out: Path, timeout: float) -> dict:
    report = out / f"{phase}.json"
    log = out / f"{phase}.log"
    stdout = out / f"{phase}.stdout.txt"
    stderr = out / f"{phase}.stderr.txt"
    args = [str(exe), "-nullrhi", "-unattended", "-nosound", "-nopause", "-NoSplash",
            "-NoSteam", "-usefixedtimestep", "-fps=60", "-benchmark",
            f"-UserDir={profile}", f"-AbsLog={log}", f"-ParityScenario={phase}",
            f"-ParityReport={report}"]
    record = {"phase": phase, "args": args, "profile": str(profile)}
    started = time.monotonic()
    try:
        with stdout.open("xb") as out_stdout, stderr.open("xb") as out_stderr:
            proc = subprocess.Popen(args, cwd=exe.parent, stdout=out_stdout, stderr=out_stderr,
                                    creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
            record["pid"] = proc.pid
            try:
                record["exit_code"] = proc.wait(timeout=timeout)
                record["timed_out"] = False
            except subprocess.TimeoutExpired:
                proc.kill()
                record["exit_code"] = proc.wait()
                record["timed_out"] = True
    except OSError as exc:
        record.update({"launch_error": repr(exc), "exit_code": None, "timed_out": False})
    record["elapsed_seconds"] = round(time.monotonic() - started, 3)
    for label, path in (("log", log), ("stdout", stdout), ("stderr", stderr), ("report", report)):
        record[label + "_sha256"] = sha(path) if path.is_file() else None
    if report.is_file():
        try:
            record["receipt"] = read_json(report)
        except (OSError, json.JSONDecodeError, UnicodeDecodeError) as exc:
            record["report_parse_error"] = repr(exc)
    else:
        record["report_missing"] = True
    return record


def report_pass(phase: dict, name: str) -> tuple[bool, str]:
    report = phase.get("receipt")
    if not isinstance(report, dict):
        return False, "missing or invalid JSON report"
    reported_phase = report.get("phase", report.get("scenario"))
    if reported_phase is not None and reported_phase != name:
        return False, f"report phase mismatch: {reported_phase!r}"
    explicit_results = [report[k] for k in ("passed", "pass", "scenario_pass", "phase_pass") if k in report]
    if explicit_results and not all(v is True for v in explicit_results):
        return False, f"one or more explicit pass fields are false/nonboolean: {explicit_results!r}"
    checks = report.get("checks")
    if isinstance(checks, dict) and checks and not all(v is True for v in checks.values()):
        return False, "one or more report checks are false/nonboolean"
    if explicit_results and all(v is True for v in explicit_results):
        return True, "all explicit pass fields true"
    if isinstance(checks, dict) and checks and all(v is True for v in checks.values()):
        return True, "all explicit checks true"
    return False, "no explicit all-passed field or all-true checks"


def inventory(profile: Path) -> dict[str, dict]:
    folder = profile / "Saved" / "SaveGames"
    rows = {}
    if folder.is_dir():
        for path in sorted(folder.glob("*.sav")):
            rows[path.name] = {"path": str(path), "size": path.stat().st_size, "sha256": sha(path)}
    return rows


def decode_slot(path: Path, out: Path, tag: str) -> dict | None:
    result_path = out / "decoded" / f"{tag}.json"
    stdout_path = out / "decoded" / f"{tag}.stdout.txt"
    stderr_path = out / "decoded" / f"{tag}.stderr.txt"
    result_path.parent.mkdir(parents=True, exist_ok=True)
    cmd = [sys.executable, str(DECODER), str(path)]
    try:
        proc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=120, check=False)
        stdout_path.write_bytes(proc.stdout)
        stderr_path.write_bytes(proc.stderr)
        if proc.returncode != 0:
            return None
        decoded = json.loads(proc.stdout.decode("utf-8-sig"))
        result_path.write_text(json.dumps(decoded, indent=2) + "\n", encoding="utf-8")
        return decoded
    except (OSError, subprocess.TimeoutExpired, json.JSONDecodeError, UnicodeDecodeError):
        return None


def paired_match(decoded: dict, paired: dict) -> bool:
    normalized = normalized_pair_state(decoded)
    expected = normalized_receipt_state(paired)
    return normalized == expected


def phase_rows(phase: dict) -> dict:
    report = phase.get("receipt")
    if not isinstance(report, dict):
        return {}
    rows = report.get("live_slot_loads")
    if isinstance(rows, list):
        return {str(row.get("slot", "")).upper(): row for row in rows if isinstance(row, dict)}
    # Allow a named frame schema while the producer is being finalized; still fail
    # closed unless both A and B have explicit cold-load records.
    frames = report.get("frames")
    if isinstance(frames, list):
        found = {}
        for row in frames:
            if not isinstance(row, dict):
                continue
            slot = str(row.get("slot", row.get("slot_name", ""))).upper()
            if slot in ("A", "B") and any(k in row for k in ("cold_loaded", "title_loaded", "loaded")):
                found[slot] = row
        return found
    return {}


def get_control_rotation(row: dict) -> tuple[float, float, float] | None:
    value = row.get("control_rotation_degrees", row.get("control_rotation"))
    if isinstance(value, dict):
        seq = [value.get("pitch"), value.get("yaw"), value.get("roll")]
    elif isinstance(value, (list, tuple)) and len(value) == 3:
        seq = list(value)
    else:
        return None
    try:
        result = tuple(float(v) for v in seq)
    except (TypeError, ValueError):
        return None
    return result if all(math.isfinite(v) for v in result) else None


def live_pose_checks(report: dict, paired: dict, checks: dict, diagnostics: list) -> None:
    rows = phase_rows(report)
    check(checks, diagnostics, "shared_read_cold_load_reports_both_slots", set(rows) == {"A", "B"},
          ["A", "B"], sorted(rows))
    for slot in ("A", "B"):
        row = rows.get(slot)
        if not row:
            continue
        state = paired[f"slot_{slot.lower()}"]
        cold = (row.get("cold_loaded") is True or row.get("title_loaded") is True or row.get("cold_load") is True)
        loaded = row.get("loaded") is True
        check(checks, diagnostics, f"{slot}_fresh_title_load_confirmed", cold and loaded, True,
              {k: row.get(k) for k in ("loaded", "cold_loaded", "cold_load", "title_loaded", "cold_load_phase", "cold_load_event", "load_source", "edge")})
        actual_cell = row.get("cell", row.get("player_cell"))
        check(checks, diagnostics, f"{slot}_live_cell_matches_snapshot", cell_key(actual_cell) == cell_key(state["snapshot_player_cell"]),
              state["snapshot_player_cell"], actual_cell)
        location = row.get("player_location_cm", row.get("player_location", row.get("location_cm")))
        expected_location = state["snapshot_player_location"]
        try:
            actual = [float(v) for v in location]
            valid_location = len(actual) == 3 and all(math.isfinite(v) for v in actual)
        except (TypeError, ValueError):
            actual, valid_location = [], False
        deltas = [actual[i] - expected_location[i] for i in range(3)] if valid_location else None
        axis_ok = valid_location and all(abs(d) < POSITION_AXIS_TOLERANCE_CM for d in deltas)
        euclidean = math.sqrt(sum(d * d for d in deltas)) if valid_location else None
        check(checks, diagnostics, f"{slot}_live_position_per_axis_lt_0_01cm", axis_ok,
              {"snapshot": expected_location, "each_axis_abs_lt_cm": POSITION_AXIS_TOLERANCE_CM},
              {"live": actual, "delta_cm": deltas})
        check(checks, diagnostics, f"{slot}_live_position_euclidean_le_0_1cm",
              euclidean is not None and euclidean <= POSITION_EUCLIDEAN_TOLERANCE_CM,
              f"<= {POSITION_EUCLIDEAN_TOLERANCE_CM} cm", euclidean)
        live_yaw = row.get("player_yaw_degrees", row.get("player_yaw", row.get("yaw_degrees")))
        control = get_control_rotation(row)
        if live_yaw is None and control is not None:
            live_yaw = control[1]
        try:
            yaw_delta = wrapped_degrees(float(live_yaw), float(state["snapshot_player_yaw"]))
        except (TypeError, ValueError):
            yaw_delta = None
        check(checks, diagnostics, f"{slot}_live_pawn_yaw_wrapped_le_0_01deg",
              yaw_delta is not None and yaw_delta <= YAW_TOLERANCE_DEG,
              {"snapshot_yaw_degrees": state["snapshot_player_yaw"], "wrapped_delta_le": YAW_TOLERANCE_DEG},
              {"live_yaw_degrees": live_yaw, "wrapped_delta_degrees": yaw_delta})
        check(checks, diagnostics, f"{slot}_live_control_rotation_present_and_finite", control is not None,
              "finite pitch/yaw/roll degrees", row.get("control_rotation_degrees", row.get("control_rotation")))
        if control is not None:
            control_yaw_delta = wrapped_degrees(control[1], float(state["snapshot_player_yaw"]))
            check(checks, diagnostics, f"{slot}_control_yaw_wrapped_le_0_01deg",
                  control_yaw_delta <= YAW_TOLERANCE_DEG,
                  {"snapshot_yaw_degrees": state["snapshot_player_yaw"], "wrapped_delta_le": YAW_TOLERANCE_DEG},
                  {"control_yaw_degrees": control[1], "wrapped_delta_degrees": control_yaw_delta})


def actor_matches(actor: dict, ref: str, base: str) -> bool:
    return form_id(actor.get("RefKey")) == ref and form_id(actor.get("BaseKey")) == base


def item_matches(item: dict, ref: str, base: str) -> bool:
    return form_id(item.get("RefKey")) == ref and form_id(item.get("BaseKey")) == base


def semantic_checks(decoded: dict, paired: dict, stock_journal: dict, stock_oranges: list,
                    checks: dict, diagnostics: list) -> None:
    a0, b0 = paired["slot_a"], paired["slot_b"]
    a, b = decoded["A"], decoded["B"]
    # A must remain byte-for-byte stable and semantically free of B's changes.
    a_mutation_free = (a.get("inventory") == [] and a.get("removed") == [] and a.get("actors") == []
                       and a.get("stage") == 0 and a.get("done") == [] and a.get("journal") == [])
    check(checks, diagnostics, "slot_a_contains_none_of_shared_mutations", a_mutation_free, "no Orange, removal, Ulfgar, or quest state",
          {k: a.get(k) for k in ("inventory", "removed", "actors", "stage", "done", "journal")})
    check(checks, diagnostics, "slot_a_semantics_unchanged_from_authentic_input",
          normalized_pair_state(a) == normalized_receipt_state(a0), "exact original A semantic snapshot",
          normalized_pair_state(a))
    # B keeps its earned progression exactly while shared systems add scoped data.
    actual_b = normalized_pair_state(b)
    expected_b = normalized_receipt_state(b0)
    b_stable_fields = ("xp", "level", "pending", "gold", "lessons_used_this_level", "skills", "attributes")
    b_stable = all(actual_b.get(k) == expected_b.get(k) for k in b_stable_fields)
    check(checks, diagnostics, "slot_b_training_and_level_state_preserved", b_stable,
          {k: expected_b.get(k) for k in b_stable_fields}, {k: actual_b.get(k) for k in b_stable_fields})
    check(checks, diagnostics, "slot_b_expected_level2_xp_rank_gold_attributes",
          b.get("level") == 2 and b.get("xp") == 3101.74169921875 and b.get("gold") == 3
          and len(b.get("skills", {})) == EXPECTED_SKILLS and b.get("skills", {}).get("armorer") == 31
          and b.get("attributes") == {"Strength": 59, "Intelligence": 44, "Willpower": 40,
                                       "Agility": 30, "Speed": 30, "Endurance": 59,
                                       "Personality": 50, "Luck": 50},
          {"level": 2, "xp": 3101.74169921875, "armorer": 31, "gold": 3, "skills": EXPECTED_SKILLS,
           "attributes": "59/44/40/30/30/59/50/50"},
          {"level": b.get("level"), "xp": b.get("xp"), "armorer": b.get("skills", {}).get("armorer"),
           "gold": b.get("gold"), "skills": len(b.get("skills", {})), "attributes": b.get("attributes")})

    items = b.get("inventory", [])
    oranges = [x for x in items if isinstance(x, dict) and item_matches(x, ORANGE_REF, ORANGE_BASE)]
    check(checks, diagnostics, "slot_b_has_first_real_orange_only", len(oranges) == 1 and len(items) == 1,
          [{"ref": ORANGE_REF, "base": ORANGE_BASE, "owner": ""}], items)
    owner = oranges[0].get("OwnerKey", "__missing__") if oranges else None
    check(checks, diagnostics, "slot_b_orange_owner_is_blank", owner == "", "explicit blank OwnerKey", owner)
    check(checks, diagnostics, "slot_b_does_not_have_second_orange", not any(
        isinstance(x, dict) and form_id(x.get("RefKey")) == SECOND_ORANGE for x in items),
        f"no ref {SECOND_ORANGE}", items)
    removed = [form_id(x) for x in b.get("removed", [])]
    check(checks, diagnostics, "slot_b_removed_only_first_orange", removed == [ORANGE_REF], [ORANGE_REF], removed)

    stock_before = next((row for row in stock_oranges if row.get("file", "").startswith("SolOrangeBefore29")), None)
    stock_one = next((row for row in stock_oranges if row.get("file", "").startswith("SolOrangeOne29")), None)
    before_refs = ({form_id(k): v for k, v in stock_before.get("refs", {}).items()}
                   if isinstance(stock_before, dict) and isinstance(stock_before.get("refs"), dict) else {})
    one_refs = ({form_id(k): v for k, v in stock_one.get("refs", {}).items()}
                if isinstance(stock_one, dict) and isinstance(stock_one.get("refs"), dict) else {})
    stock_source_ok = (isinstance(stock_before, dict) and isinstance(stock_one, dict)
                       and stock_before.get("count") == 0
                       and set(before_refs) >= {ORANGE_REF, SECOND_ORANGE}
                       and stock_one.get("count") == 1 and stock_one.get("stack_delta") == [1]
                       and set(one_refs) >= {ORANGE_REF, SECOND_ORANGE}
                       and before_refs.get(ORANGE_REF, {}).get("payload_sha256") != one_refs.get(ORANGE_REF, {}).get("payload_sha256")
                       and before_refs.get(SECOND_ORANGE, {}).get("payload_sha256") == one_refs.get(SECOND_ORANGE, {}).get("payload_sha256"))
    check(checks, diagnostics, "stock_orange_receipt_has_before_and_first_pickup_controls", stock_source_ok,
          "before count 0 with both refs; first pickup count 1 with both refs", {"before": stock_before, "one": stock_one})
    check(checks, diagnostics, "candidate_first_orange_identity_matches_stock_control",
          len(oranges) == 1 and form_id(oranges[0].get("RefKey")) == form_id(ORANGE_REF)
          and form_id(oranges[0].get("BaseKey")) == form_id(ORANGE_BASE),
          {"ref": ORANGE_REF, "base": ORANGE_BASE}, oranges)

    journal_row = stock_journal["slots"][0]
    exact_stock_text = journal_row["journal"]
    check(checks, diagnostics, "slot_b_real_quest10_not_stage5", b.get("stage") == 10 and b.get("done") == [10],
          {"stage": 10, "done": [10]}, {"stage": b.get("stage"), "done": b.get("done")})
    check(checks, diagnostics, "slot_b_journal_exact_stock_text", b.get("journal") == exact_stock_text,
          exact_stock_text, b.get("journal"))

    actors = b.get("actors", [])
    ulfgar = [x for x in actors if isinstance(x, dict) and actor_matches(x, ULFGAR_REF, ULFGAR_BASE)]
    good_ulfgar = len(ulfgar) == 1 and ulfgar[0].get("Health") == 86 and bool_value(ulfgar[0].get("bDead")) is False
    if good_ulfgar:
        good_ulfgar = form_id(ulfgar[0].get("Cell")) == ULFGAR_CELL
    check(checks, diagnostics, "slot_b_ulfgar_identity_health_and_house_cell", good_ulfgar,
          {"ref": ULFGAR_REF, "base": ULFGAR_BASE, "health": 86, "dead": False, "cell": ULFGAR_CELL}, ulfgar)
    check(checks, diagnostics, "slot_a_has_no_ulfgar_mutation", not any(
        isinstance(x, dict) and actor_matches(x, ULFGAR_REF, ULFGAR_BASE) for x in a.get("actors", [])),
        "no Ulfgar saved actor row", a.get("actors"))
    check(checks, diagnostics, "slot_b_final_player_cell_is_ulfgar_house", form_id(b.get("cell")) == HOUSE_CELL,
          HOUSE_CELL, b.get("cell"))


def decode_pair_shape(state: dict) -> dict:
    """Convert pair-receipt shape to the read_shared_slot shape for exact A check."""
    return {
        "cell": state.get("cell"), "xp": state.get("xp"), "level": state.get("level"),
        "pending": state.get("pending"), "gold": state.get("gold"),
        "lessons": state.get("lessons_used_this_level"), "skills": state.get("skills"),
        "attributes": state.get("attributes"), "inventory": state.get("inventory"),
        "removed": state.get("collected_refs"), "actors": state.get("saved_npc_actors"),
        "journal": state.get("se38_journal"), "done": state.get("se38_done"),
        "stage": state.get("se38_stage"),
    }


def load_report_live_actor(report: dict, ref: str) -> dict | None:
    """Locate explicit shared-read live actor row for Ulfgar; never infer from success."""
    data = report.get("receipt")
    if not isinstance(data, dict):
        return None
    candidates = []
    for key in ("live_npc_actors", "live_actors", "loaded_actors", "actors"):
        value = data.get(key)
        if isinstance(value, list):
            candidates.extend(v for v in value if isinstance(v, dict))
    for candidate in candidates:
        if form_id(candidate.get("RefKey", candidate.get("ref_key", candidate.get("ref")))) == ref:
            return candidate
    return None


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path, help="final Shipping executable")
    parser.add_argument("trainer_bed_output", type=Path, help="run_trainer_bed.py output containing paired-trainer-bed.json and authentic A/B")
    parser.add_argument("output", type=Path, help="new or empty directory for copied profile, logs and receipt")
    parser.add_argument("--timeout", type=float, default=240.0)
    args = parser.parse_args()
    exe, trainer, output = args.exe.resolve(), args.trainer_bed_output.resolve(), args.output.resolve()
    checks: dict[str, bool] = {}
    diagnostics: list[dict] = []
    if not exe.is_file():
        parser.error(f"missing executable: {exe}")
    pair_path = trainer / "paired-trainer-bed.json"
    if not pair_path.is_file():
        parser.error(f"missing paired trainer/bed receipt: {pair_path}")
    pair = read_json(pair_path)
    actual_exe_hash = sha(exe)
    # The final shared-systems EXE is expected to differ from the earlier
    # trainer/bed producer. Pin both identities; source saves are authenticated
    # by their exact paired receipt hashes below.
    trainer_exe_hash = pair.get("exe_sha256")
    check(checks, diagnostics, "trainer_receipt_has_valid_producer_exe_hash",
          isinstance(trainer_exe_hash, str) and len(trainer_exe_hash) == 64
          and all(c in "0123456789abcdefABCDEF" for c in trainer_exe_hash),
          "64-hex SHA-256", trainer_exe_hash)
    save_dir = trainer / "profile" / "Saved" / "SaveGames"
    source_a, source_b = (save_dir / SLOT_NAMES[s] for s in ("A", "B"))
    for path in (source_a, source_b):
        if not path.is_file():
            parser.error(f"missing authentic source slot: {path}")
    original_hashes = {"A": sha(source_a), "B": sha(source_b)}
    check(checks, diagnostics, "trainer_source_slot_hashes_match_receipt",
          original_hashes == {"A": pair.get("purchased_a_sha256"), "B": pair.get("allocated_b_sha256")},
          {"A": pair.get("purchased_a_sha256"), "B": pair.get("allocated_b_sha256")}, original_hashes)
    if output.exists():
        if not output.is_dir() or any(output.iterdir()):
            parser.error(f"output must be new or empty; refusing overwrite: {output}")
    else:
        output.mkdir(parents=True)
    if output == trainer or trainer in output.parents or output in trainer.parents:
        parser.error("output and authentic trainer input must be separate trees")
    profile = output / "profile"
    saves = profile / "Saved" / "SaveGames"
    saves.mkdir(parents=True, exist_ok=False)
    copy_a, copy_b = saves / source_a.name, saves / source_b.name
    shutil.copyfile(source_a, copy_a)
    shutil.copyfile(source_b, copy_b)
    copied_initial = {"A": sha(copy_a), "B": sha(copy_b)}
    check(checks, diagnostics, "both_authentic_slots_copied_without_change", copied_initial == original_hashes,
          original_hashes, copied_initial)

    initial = {s: decode_slot(saves / SLOT_NAMES[s], output, f"initial-{s}") for s in ("A", "B")}
    for s in ("A", "B"):
        check(checks, diagnostics, f"initial_{s}_slot_decodes", initial[s] is not None, "decoder success", initial[s])
        if initial[s] is not None:
            check(checks, diagnostics, f"initial_{s}_matches_pair_receipt", paired_match(initial[s], pair[f"slot_{s.lower()}"]),
                  pair[f"slot_{s.lower()}"] , normalized_pair_state(initial[s]))
    before_write = inventory(profile)
    write = run_process(exe, "shared-write", profile, output, args.timeout)
    after_write = inventory(profile)
    read = run_process(exe, "shared-read", profile, output, args.timeout)
    after_read = inventory(profile)
    phases = {"shared-write": write, "shared-read": read}
    check(checks, diagnostics, "two_distinct_unreal_processes", write.get("pid") is not None and read.get("pid") is not None
          and write.get("pid") != read.get("pid"), "different non-null PIDs", [write.get("pid"), read.get("pid")])
    for name, phase in phases.items():
        passed, why = report_pass(phase, name)
        check(checks, diagnostics, f"{name}_report_passed", passed, "explicit pass report", why)
        check(checks, diagnostics, f"{name}_process_completed", phase.get("exit_code") == 0 and not phase.get("timed_out"),
              {"exit_code": 0, "timed_out": False}, {"exit_code": phase.get("exit_code"), "timed_out": phase.get("timed_out")})

    hash_a = SLOT_NAMES["A"]
    hash_b = SLOT_NAMES["B"]
    a_preserved_write = (before_write.get(hash_a, {}).get("sha256") == after_write.get(hash_a, {}).get("sha256")
                         == copied_initial["A"])
    check(checks, diagnostics, "shared_write_preserves_A_bytes", a_preserved_write, copied_initial["A"],
          {"before": before_write.get(hash_a), "after": after_write.get(hash_a)})
    b_written_once = (before_write.get(hash_b, {}).get("sha256") == copied_initial["B"]
                      and after_write.get(hash_b, {}).get("sha256") not in (None, copied_initial["B"]))
    check(checks, diagnostics, "shared_write_changes_B_once", b_written_once,
          "B differs after shared-write", {"before": before_write.get(hash_b), "after": after_write.get(hash_b)})
    check(checks, diagnostics, "shared_read_preserves_A_bytes", after_read.get(hash_a, {}).get("sha256")
          == after_write.get(hash_a, {}).get("sha256"), after_write.get(hash_a), after_read.get(hash_a))
    check(checks, diagnostics, "shared_read_preserves_B_bytes", after_read.get(hash_b, {}).get("sha256")
          == after_write.get(hash_b, {}).get("sha256"), after_write.get(hash_b), after_read.get(hash_b))
    check(checks, diagnostics, "authentic_source_saves_unchanged", {"A": sha(source_a), "B": sha(source_b)} == original_hashes,
          original_hashes, {"A": sha(source_a), "B": sha(source_b)})
    for slot in ("A", "B"):
        check(checks, diagnostics, f"{slot}_slot_hash_unchanged_by_cold_read", after_read.get(SLOT_NAMES[slot], {}).get("sha256")
              == after_write.get(SLOT_NAMES[slot], {}).get("sha256"), after_write.get(SLOT_NAMES[slot]), after_read.get(SLOT_NAMES[slot]))

    decoded = {
        "A_initial": initial["A"], "B_initial": initial["B"],
        "A_after_write": decode_slot(saves / SLOT_NAMES["A"], output, "write-A"),
        "B_after_write": decode_slot(saves / SLOT_NAMES["B"], output, "write-B"),
        "A_after_read": decode_slot(saves / SLOT_NAMES["A"], output, "read-A"),
        "B_after_read": decode_slot(saves / SLOT_NAMES["B"], output, "read-B"),
    }
    for key, value in decoded.items():
        check(checks, diagnostics, f"decoder_{key}_succeeded", value is not None, "decoder success", value)
    if all(decoded[k] is not None for k in ("A_initial", "A_after_write", "A_after_read")):
        # The full serialized state should be byte-identical in A; semantic check
        # also catches decoder-visible changes if a hash inventory is incomplete.
        a_exact = (normalized_pair_state(decoded["A_initial"]) == normalized_pair_state(decoded["A_after_write"])
                   == normalized_pair_state(decoded["A_after_read"]))
        check(checks, diagnostics, "slot_a_semantics_identical_initial_write_read", a_exact,
              normalized_pair_state(decoded["A_initial"]),
              {"write": normalized_pair_state(decoded["A_after_write"]), "read": normalized_pair_state(decoded["A_after_read"])})
    if all(decoded[k] is not None for k in ("B_after_write", "B_after_read")):
        b_semantics_stable = normalized_pair_state(decoded["B_after_write"]) == normalized_pair_state(decoded["B_after_read"])
        check(checks, diagnostics, "slot_b_semantics_identical_after_write_and_cold_read", b_semantics_stable,
              normalized_pair_state(decoded["B_after_write"]), normalized_pair_state(decoded["B_after_read"]))
        stock_journal = read_json(STOCK_JOURNAL)
        stock_oranges = read_json(STOCK_ORANGES)
        semantic_checks({"A": decoded["A_after_read"], "B": decoded["B_after_read"]}, pair,
                        stock_journal, stock_oranges, checks, diagnostics)
        live_pair = {
            "slot_a": normalized_pair_state(decoded["A_initial"]),
            "slot_b": normalized_pair_state(decoded["B_after_write"]),
        }
        live_pose_checks(read, live_pair, checks, diagnostics)
        learned_preserved = (decoded["B_initial"].get("learned") == decoded["B_after_write"].get("learned")
                             == decoded["B_after_read"].get("learned"))
        check(checks, diagnostics, "slot_b_learned_books_preserved", learned_preserved,
              decoded["B_initial"].get("learned"), {"write": decoded["B_after_write"].get("learned"),
                                                   "read": decoded["B_after_read"].get("learned")})
        b_load_row = phase_rows(read).get("B", {})
        live_actors = b_load_row.get("live_npc_actors", []) if isinstance(b_load_row, dict) else []
        ulfgar_live = next((x for x in live_actors if isinstance(x, dict)
                            and form_id(x.get("RefKey", x.get("ref_key", x.get("ref")))) == ULFGAR_REF), None)
        if ulfgar_live is None:
            # Compatibility fallback only when a report explicitly tags the actor
            # row with the B slot; an untagged process-wide actor observation is
            # not enough to associate it with the B cold-load event.
            candidate_live = load_report_live_actor(read, ULFGAR_REF)
            if candidate_live and str(candidate_live.get("slot", candidate_live.get("loaded_slot", ""))).upper() == "B":
                ulfgar_live = candidate_live
        live_actor_ok = (isinstance(ulfgar_live, dict)
                         and form_id(ulfgar_live.get("base", ulfgar_live.get("BaseKey", ulfgar_live.get("base_key")))) == ULFGAR_BASE
                         and ulfgar_live.get("health", ulfgar_live.get("Health")) == 86
                         and bool_value(ulfgar_live.get("dead", ulfgar_live.get("bDead"))) is False
                         and form_id(ulfgar_live.get("cell", ulfgar_live.get("Cell"))) == ULFGAR_CELL
                         and ulfgar_live.get("loaded_snapshot_record", True) is True
                         and ulfgar_live.get("live_world_actor_active", True) is True
                         and form_id(ulfgar_live.get("live_ref", ulfgar_live.get("ref", ulfgar_live.get("RefKey")))) == ULFGAR_REF
                         and form_id(ulfgar_live.get("live_base", ulfgar_live.get("base", ulfgar_live.get("BaseKey")))) == ULFGAR_BASE
                         and ulfgar_live.get("live_health", ulfgar_live.get("health", ulfgar_live.get("Health"))) == 86
                         and bool_value(ulfgar_live.get("live_dead", ulfgar_live.get("dead", ulfgar_live.get("bDead")))) is False
                         and form_id(ulfgar_live.get("live_cell", ulfgar_live.get("cell", ulfgar_live.get("Cell")))) == ULFGAR_CELL)
        check(checks, diagnostics, "shared_read_live_cold_ulfgar_state_matches", live_actor_ok,
              {"ref": ULFGAR_REF, "base": ULFGAR_BASE, "health": 86, "dead": False, "cell": ULFGAR_CELL}, ulfgar_live)
    else:
        stock_journal = read_json(STOCK_JOURNAL)
        check(checks, diagnostics, "shared_read_live_pose_and_actor_checked", False,
              "decoded B after shared-read", "decode missing")

    final_inventory = inventory(profile)
    loaded_rows = phase_rows(read)
    control_rotation_observed = {}
    for slot in ("A", "B"):
        control = get_control_rotation(loaded_rows.get(slot, {}))
        if control is not None:
            control_rotation_observed[slot] = {
                "pitch_degrees": control[0], "yaw_degrees": control[1], "roll_degrees": control[2]}
    receipt = {
        "schema": 1, "purpose": "independent shared-write/shared-read case qualification on authentic trainer/bed slots",
        "exe": str(exe), "exe_sha256": actual_exe_hash, "trainer_output": str(trainer),
        "trainer_producer_exe_sha256": trainer_exe_hash,
        "trainer_pair_receipt": str(pair_path), "trainer_pair_receipt_sha256": sha(pair_path),
        "stock_journal_receipt_sha256": sha(STOCK_JOURNAL), "stock_oranges_receipt_sha256": sha(STOCK_ORANGES),
        "authentic_source_slots": {"A": {"path": str(source_a), "sha256": original_hashes["A"]},
                                   "B": {"path": str(source_b), "sha256": original_hashes["B"]}},
        "output": str(output), "profile": str(profile), "phases": phases,
        "slot_inventory": {"before_write": before_write, "after_write": after_write, "after_read": after_read},
        "decoded_files": {p.name: sha(p) for p in sorted((output / "decoded").glob("*.json"))},
        "live_control_rotation_observed": control_rotation_observed,
        "validation_tools": {
            "runner": {"path": str(Path(__file__).resolve()), "sha256": sha(Path(__file__).resolve())},
            "slot_decoder": {"path": str(DECODER.resolve()), "sha256": sha(DECODER)},
            "typed_record_parser": {
                "path": str((HERE.parent / "inventory-and-actor-independent" / "read_candidate_actor.py").resolve()),
                "sha256": sha(HERE.parent / "inventory-and-actor-independent" / "read_candidate_actor.py")},
        },
        "tolerances": {"position_axis_cm_strictly_less_than": POSITION_AXIS_TOLERANCE_CM,
                       "position_euclidean_cm_at_most": POSITION_EUCLIDEAN_TOLERANCE_CM,
                       "wrapped_yaw_degrees_at_most": YAW_TOLERANCE_DEG},
        "checks": checks, "diagnostics": diagnostics, "passed": bool(checks) and all(checks.values()),
    }
    receipt_path = output / "shared-end-to-end-receipt.json"
    receipt_path.write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({"passed": receipt["passed"], "receipt": str(receipt_path),
                      "failed": [k for k, value in checks.items() if not value]}, indent=2))
    return 0 if receipt["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())

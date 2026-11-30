"""Replay the earned slots, check every final snapshot field and inspect the two save files."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import shutil
import subprocess

from read_shared_slot import snapshot


def digest(path):
    with path.open("rb") as source:
        return hashlib.file_digest(source, "sha256").hexdigest()


def read(path):
    return json.loads(path.read_bytes())


def replay(exe, earned, output):
    exe_hash = digest(exe)
    parent = read(earned / "paired-trainer-bed.json")
    assert parent["exe_sha256"] == exe_hash
    output.mkdir(exist_ok=False)
    profile = output / "profile"
    saves = profile / "Saved/SaveGames"
    shutil.copytree(earned / "profile/Saved/SaveGames", saves)
    a, b = [saves / f"OblivionParitySlot{i}.sav" for i in (1, 2)]
    original = [digest(a), digest(b)]
    assert original == [parent["purchased_a_sha256"],parent["allocated_b_sha256"]]
    pids, reports, slots = [], [], []
    for phase in ("shared-write", "shared-read"):
        report = output / f"{phase}.json"
        argv = [str(exe), "-NullRHI", "-Unattended", "-NoSound", "-NoSplash",
                f"-UserDir={profile}", f"-ParityScenario={phase}", f"-ParityReport={report}"]
        with subprocess.Popen(argv) as child:
            code = child.wait(timeout=90)
            pids.append(child.pid)
        result = read(report)
        assert result["phase"] == phase and code == 0 and result["passed"], (phase, code)
        assert not [k for k,v in result.items() if v is False], phase
        reports.append(result)
        slots.append([digest(a), digest(b)])
    assert pids[0] != pids[1] and slots[0] == slots[1] and slots[0][0] == original[0] and slots[0][1] != original[1]
    assert [digest(earned / "profile/Saved/SaveGames" / i.name) for i in (a,b)] == original
    write, cold = reports
    final = write["slot2_saved_snapshot"]
    assert final == cold["slot2_fresh_title_loaded_snapshot"]
    before = cold["slot1_loaded_snapshot"]
    unsaved = cold["slot1_unsaved_heldout_mutation_snapshot"]
    assert not before["inventory"] and [i["ref"] for i in unsaved["inventory"]] == ["Oblivion.esm:03FEB4"]
    assert [i["ref"] for i in final["inventory"]] == ["Oblivion.esm:03FEA3"]
    raw_a, raw_b = snapshot(a), snapshot(b)
    for i, (raw, serialized, live) in enumerate(zip((raw_a,raw_b),(before,final),cold["live_slot_loads"],strict=True)):
        assert live["loaded"] and live["cold_load"] and live["cell"] == raw["cell"] == serialized["player_cell"]
        assert len(raw["skills"]) == 21 and len(raw["attributes"]) == 8
        assert raw["stage"] == serialized["se38_stage"] and raw["done"] == serialized["se38_done"]
        assert raw["journal"] == serialized["se38_journal"] and raw["gold"] == serialized["player_gold"] == 3
        assert raw["xp"] == serialized["leveling_experience_pool"] and raw["level"] == serialized["level"]
        assert raw["lessons"] == serialized["training_lessons_used_this_level"] == 1-i
        pos = live["player_location_cm"]
        assert math.dist(pos,raw["pose"]["Translation"]) <= .1
        assert max(abs(x-y) for x,y in zip(pos,raw["pose"]["Translation"],strict=True)) < .01
        rotation = serialized["player_transform"]["rotation"]
        actual = live["control_rotation_degrees"]
        errors = [abs((x-actual[k]+180)%360-180) for x,k in zip(rotation,("pitch","yaw","roll"),strict=True)]
        assert max(errors) <= .01
    source = Path(__file__).resolve().parent
    stock_journal = read(source / "stock-una-journal-01.json")["slots"][0]["journal"]
    assert raw_b["journal"] == stock_journal and raw_b["stage"] == 10 and raw_b["done"] == [10]
    assert len(raw_b["inventory"]) == len(raw_b["removed"]) == 1
    item = raw_b["inventory"][0]
    assert item["BaseKey"] == "Oblivion.esm:07588E" and item["RefKey"] == raw_b["removed"][0] == "Oblivion.esm:03FEA3" and item["OwnerKey"] == ""
    actor, = raw_b["actors"]
    live, = cold["live_slot_loads"][1]["live_npc_actors"]
    assert actor["RefKey"] == live["live_ref"] == "Oblivion.esm:00BC82" and actor["BaseKey"] == live["live_base"] == "Oblivion.esm:00A27B"
    assert live["live_world_actor_active"] and not live["live_dead"] and live["live_health"] == actor["Health"] == 86
    assert len(write["una_authored_path_node_positions"]) == 13 and write["una_walk_steps"] > 0
    assert [write[k] for k in ("first_orange_prompt","una_prompt","ulfgar_prompt")] == ["Take  Orange","Talk  Una Armina","Talk  Ulfgar Fog-Eye"]
    result = dict(executable_sha256=exe_hash, earned_slots=original, final_slots=slots[-1], pids=pids,
                  phase_digests=[digest(output / (d["phase"]+".json")) for d in reports],
                  saved_and_loaded_fields=list(final), complete_b_equal=True, live_pose_and_control_rotation_passed=True,
                  raw_slots=[raw_a,raw_b], journal_source_sha256=digest(source/"stock-una-journal-01.json"), passed=True)
    (output / "independent-comparison.json").write_text(json.dumps(result, indent=2)+"\n",encoding="utf8")
    print(pids, len(final), slots[-1])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("exe","earned","output"):
        parser.add_argument(name,type=Path)
    args = parser.parse_args()
    replay(args.exe.resolve(),args.earned.resolve(),args.output.resolve())

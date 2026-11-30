"""Compare the unspent three-gold retail bed path with both independently stored Unreal slots."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import sys

HERE = Path(__file__).resolve().parent
FACTORY = HERE.parents[1]
STOCK = HERE.parent / "sol-native/sleep-economy-20261129"
sys.path[:0] = [str(FACTORY / "persistence/case8-training"), str(FACTORY / "quests/player-inventory-readback")]
from verify_case8_attributes import read_slot
import read_player_inventory as inventory
from player_save_readback import inspect
from save_readback import decode, field
from read_shared_slot import snapshot


def read_stock(pinfile, base):
    pin = json.loads((STOCK / pinfile).read_bytes())
    expected = pin.get("sha256", pin.get("Hash")).lower()
    path = STOCK / "saves" / Path(pin.get("path", pin.get("Path"))).name
    character = read_slot(path, expected, pinfile)
    inv = inventory.read_one(path, expected, base)
    player = inspect(field(decode(path)[0], "OblivionData", "ArrayProperty"), {0x14})
    ref = player["tracked_changes"]["00000014"]
    raw = bytes.fromhex(ref["payload_hex"])
    assert ref["kind"] == 50 and ref["version"] == 127 and len(raw) == ref["length"]
    return dict(path=str(path), sha256=expected, level=character["player_level"], xp=struct.unpack_from("<f", raw, len(raw)-4)[0],
                gold=inv["counts_of_interest"]["Gold001"]["computed_net"], skills=character["skill_ranks"],
                attributes=character["attributes"], cell=character["location_key"])


def compare(trial):
    paired = json.loads((trial / "paired-trainer-bed.json").read_bytes())
    base = inventory.read_base_player_inventory()["base_counts"]
    retail = [read_stock(name, base) for name in ["pre-save-pin.json", "staged-before-pin.json", "post-save-pin.json"]]
    candidate = [snapshot(trial / "profile/Saved/SaveGames" / f"OblivionParitySlot{i}.sav") for i in (1, 2)]
    assert [row["sha256"] for row in candidate] == [paired["purchased_a_sha256"], paired["allocated_b_sha256"]]
    assert [row["cell"] for row in retail] == ["LOC_FN_ICMarketDistrictAFightingChance",
                                               "LOC_FN_ICWaterfrontAbandonedShack", "LOC_FN_ICWaterfrontAbandonedShack"]
    assert [row["cell"] for row in candidate] == ["Atlas:Oblivion.esm:02C170", "Atlas:Oblivion.esm:0477C9"]
    fields = ("level", "xp", "gold", "skills", "attributes")
    for i, j in [(0, 0), (0, 1), (1, 2)]:
        for name in fields:
            assert candidate[i][name] == retail[j][name], (i, j, name, candidate[i][name], retail[j][name])
    assert [r["gold"] for r in retail] == [3, 3, 3]
    assert [r["xp"] for r in retail] == [5101.74169921875,5101.74169921875,3101.74169921875]
    assert [r["lessons"] for r in candidate] == [1,0]
    return dict(executable_sha256=paired["exe_sha256"], parent_receipt_sha256=hashlib.sha256((trial/"paired-trainer-bed.json").read_bytes()).hexdigest(),
                matched_fields=fields, retail=retail, candidate=candidate, passed=True,
                scope="Retail staged the same shack via its console. The candidate used its atlas, door and bed. The raw comparison covers gold, rank arrays, level, XP and attribute arrays. The lesson counters listed here are from the candidate.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trial", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    result = compare(args.trial)
    with args.output.open("x", encoding="utf-8") as out:
        json.dump(result, out, indent=2)
        out.write("\n")
    print([(r["level"], r["gold"], r["xp"]) for r in result["retail"]])

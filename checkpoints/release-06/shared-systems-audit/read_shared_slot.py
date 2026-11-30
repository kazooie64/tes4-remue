"""Read the reconstruction's saved character, placed references and SE38 state without launching it."""
import argparse
import json
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "inventory-and-actor-independent"))
from read_candidate_actor import parse, Reader


def string_tag(name):
    raw = name.encode("ascii") + b"\0"
    return struct.pack("<i", len(raw)) + raw


def payload(raw, name, kind, desc):
    marker = string_tag(name) + string_tag(kind)
    if raw.count(marker) != 1:
        raise ValueError(f"Expected one {kind} property named {name}")
    reader = Reader(raw)
    reader.p = raw.index(marker)
    assert reader.string() == name and reader.tree() == desc["type"]
    length = reader.u32()
    assert length == desc["bytes"] and raw[reader.p] == 0
    data = raw[reader.p+1:reader.p+1+length]
    assert len(data) == length
    return Reader(data)


def snapshot(path):
    row = parse(path)
    state = row["properties"]["Snapshot"]
    raw = path.read_bytes()
    attributes = {}
    if "Attributes" in state:
        r = payload(raw, "Attributes", "MapProperty", state["Attributes"])
        assert r.u32() == 0
        count = r.u32()
        assert count < 256
        for _ in range(count):
            key = r.string()
            assert key not in attributes
            attributes[key] = r.u32()
        assert r.p == len(r.b)
    done = []
    if "SE38Done" in state:
        r = payload(raw, "SE38Done", "ArrayProperty", state["SE38Done"])
        count = r.u32()
        assert count < 256
        done = [r.u32() for _ in range(count)]
        assert r.p == len(r.b)
    return dict(file=str(path), sha256=row["sha256"], cell=state["PlayerCell"], pose=state["PlayerTransform"],
                skills={x["SkillKey"]:x["Rank"] for x in state["Skills"]}, attributes=attributes,
                level=state.get("Level", 1), xp=state.get("LevelingExperiencePool", 0),
                pending=state.get("bLevelUpPending", {}).get("serialized_bool_flag", 0)==16,
                gold=state.get("PlayerGold",0), lessons=state.get("TrainingLessonsUsedThisLevel",0),
                learned=state.get("ReadSkillBookBaseKeys",[]), inventory=state.get("Inventory",[]),
                removed=state.get("CollectedRefs",[]), actors=state.get("NPCs",[]), stage=state.get("SE38Stage",0),
                done=done, journal=state.get("SE38Journal",[]))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("path", type=Path)
    print(json.dumps(snapshot(p.parse_args().path.resolve()), indent=2))

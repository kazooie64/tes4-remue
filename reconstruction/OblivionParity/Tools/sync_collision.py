"""Sync verified Adrian collision and preserve the current room content and item data."""
import argparse
import hashlib
import json
import math
from pathlib import Path

import numpy as np


def load_pinned(path, digest):
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError(f"Collision evidence changed on disk: {path}")
    return json.loads(data)


def sync(workspace, project):
    factory = workspace / "scenarios/gameplay-rules/factory-20261127"
    fixture = load_pinned(factory / "world/adrian-multicollider-dispatch/pad-controls/inputs/remastered-convex-stock-root.json",
                          "260d615576635e69e89c80f1ba8f6fbedd71aeba37953a2e86fa6390baf541e3")
    stock = load_pinned(factory / "review/sol-native/timed-benchmark-20261129/pre-crossing-control.json",
                        "131047500795527addacccdb9cab28d24007fada6f83508be81f58fe64b06d11")
    cooked = load_pinned(factory / "world/adrian-pad-clock-integration/pad-cooked-chaos.json",
                         "62130467babeaf55b8ed4dbdf7669cfafc7fedeeb566302cf2569353d0d604ec")
    assert cooked["ordinal"] == 135285 and len(cooked["hulls"]) == 4
    bodies = {b["ref_id"]: b for b in fixture["collision_bodies"] if b["name"] == "PracticePad01"}
    for ref, key in (("0009CAFF", "pad0"), ("0009CB00", "pad1")):
        body, capture = bodies[ref], stock[key]
        transform = np.array(body["matrix_local_to_world_ue_cm"])
        assert np.array_equal(transform[:3, 3], capture["xyz"]) and body["shape_count"] == 2
        heading, pitch, roll = capture["displayed_rotation_tuple"]
        yaw = math.radians(heading)
        rotation = [[math.cos(yaw), -math.sin(yaw), 0], [math.sin(yaw), math.cos(yaw), 0], [0, 0, 1]]
        assert pitch == roll == 0 and np.allclose(transform[:3,:3], rotation, rtol=0, atol=1e-12)
        placement = body["placement_source"]
        placement["actor_xyz"] = capture["xyz"]
        placement["displayed_native_rotation"] = capture["displayed_rotation_tuple"]
        body["local_hull_pose"] = {"location_cm": capture["xyz"], "yaw_degrees": heading}
        for i in range(body["shape_count"]):
            h = cooked["hulls"][i]
            assert all(h[k] == cooked["hulls"][i+2][k] for k in ("vertices", "faces", "planes_point_normal", "margin_cm"))
            shape = fixture["shapes"][body["shape_first"]+i]
            transformed = np.array(h["vertices"]) @ transform[:3,:3].T + transform[:3,3]
            expected = np.asarray(shape["vertices_world_ue_cm"])
            assert sorted(map(tuple, transformed)) == sorted(map(tuple, expected))
            shape["cooked_hull_local"] = dict(vertices=h["vertices"], planes=h["planes_point_normal"],
                                              faces=h["faces"], margin=h["margin_cm"])
    fixture["collision_source"]["practice_pad_cooked_tail_sha256"] = cooked["cooked_tail_sha256"]
    extra_path = "world/adrian-second-angle/geometry-01/floors-mat-and-rack.json"
    extra_hash = "ffdc5057c23401b2b799c53d5de43e4b9109c4ec87a7862ca907bc1a579fc55c"
    extra = load_pinned(factory / extra_path, extra_hash)
    body_count = len(fixture["collision_bodies"])
    for key in ("shapes", "collision_bodies"):
        existing = fixture[key]
        if extra[key][:len(existing)] != existing:
            raise ValueError(f"The archived Adrian approach fixture has a different {key} baseline")
        fixture[key] = extra[key]
    fixture["collision_source"]["second_approach"] = {"source": extra_path, "sha256": extra_hash,
        "body_indices": [body["body_index"] for body in extra["collision_bodies"][body_count:]]}
    path = project / "Content/ParityData/world-adrian.json"
    room = json.loads(path.read_bytes())
    for key in ("shapes", "collision_bodies", "collision_source"):
        room[key] = fixture[key]
    data = (json.dumps(room, ensure_ascii=False, separators=(",", ":"), allow_nan=False) + "\n").encode()
    if data != path.read_bytes():
        temp = path.with_suffix(".sync.tmp")
        with temp.open("xb") as stream: stream.write(data)
        temp.replace(path)
    print(f"{len(room['collision_bodies'])} bodies, {len(room['shapes'])} shapes, {hashlib.sha256(data).hexdigest()}")


if __name__ == "__main__":
    project_root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--workspace", type=Path, default=None)
    workspace = parser.parse_args().workspace
    sync(workspace if workspace is not None else project_root.parents[3], project_root)

"""Export a baked Oblivion path between an incoming door and a placed item or actor."""
import argparse
import hashlib
import heapq
import json
import math
from pathlib import Path
import sqlite3
import struct
import sys
from contextlib import closing


def read_json(path):
    return json.loads(path.read_bytes())


def read_grid(archive, cell):
    sys.path.insert(0, str(archive / "legacy/tools"))
    from common import DATA_REL
    from records import decoded_payload, subfields
    installed = Path(read_json(archive / "state/source-inventory.json")["root"])
    with closing(sqlite3.connect((archive / "legacy/records.sqlite").as_uri() + "?mode=ro", uri=True)) as db:
        rows = db.execute(
            "SELECT r.form_key,r.offset,p.name,p.sha256 FROM listed_winners r "
            "JOIN plugins p ON r.plugin_id=p.id JOIN groups g ON g.id=r.group_id "
            "WHERE r.signature='PGRD' AND g.form_key=?", (cell,)).fetchall()
    if len(rows) != 1:
        raise ValueError(f"Expected one winning PGRD in {cell}, found {len(rows)}")
    key, offset, plugin, pin = rows[0]
    with (installed / DATA_REL / plugin).open("rb") as source:
        if hashlib.file_digest(source, "sha256").hexdigest() != pin:
            raise ValueError(f"Plugin hash mismatch for {plugin}")
        source.seek(offset)
        tag, size, flags, form, _ = struct.unpack("<4sIIII", source.read(20))
        if tag != b"PGRD" or form & 0x00ffffff != int(key.split(":")[-1], 16):
            raise ValueError(f"Wrong record at {plugin} offset {offset}")
        blob = decoded_payload(source.read(size), 0, size, flags)
    fields = {name: blob[i:i+n] for _, name, i, n in subfields(blob)}
    points = list(struct.iter_unpack("<3fB3x", fields["PGRP"]))
    edges = [row[0] for row in struct.iter_unpack("<H", fields.get("PGRR", b""))]
    if len(points) != struct.unpack("<H", fields["DATA"])[0] or len(edges) != sum(row[3] for row in points):
        raise ValueError("Point or link counts disagree with the record")
    if any(index >= len(points) for index in edges):
        raise ValueError("Path grid links to an absent node")
    graph = []
    start = 0
    for _, _, _, degree in points:
        graph.append(edges[start:start+degree])
        start += degree
    return points, graph, dict(form=key, plugin=plugin, offset=offset, sha256=pin)


def shortest_path(points, links, start_position, target_position):
    def nearest(position):
        return min(range(len(points)), key=lambda i: math.dist(position, points[i][:3]))
    start, target = nearest(start_position), nearest(target_position)
    pending = [(0.0, start)]
    previous, distances = {}, {start: 0.0}
    while pending:
        distance, current = heapq.heappop(pending)
        if distance != distances[current]:
            continue
        if current == target:
            route = [target]
            while route[-1] != start:
                route.append(previous[route[-1]])
            return route[::-1]
        for neighbor in links[current]:
            cost = distance + math.dist(points[current][:3], points[neighbor][:3])
            if cost < distances.get(neighbor, math.inf):
                previous[neighbor] = current
                distances[neighbor] = cost
                heapq.heappush(pending, (cost, neighbor))
    raise ValueError(f"No path from node {start} to node {target}")


def resolve(project, archive, door_key, target_key):
    data = project / "Content/ParityData"
    atlas = data / "Atlas"
    portal, = [p for p in read_json(atlas / "world-atlas.json")["portals"] if p["ref"] == door_key]
    cell = portal["destination_cell"]
    actors = [a["position_tes"] for a in read_json(data / "placed-actors.json")["actors"]
              if a["cell"] == cell and a["ref"] == target_key]
    items = [i["xyz"] for group in read_json(atlas / "placed-items.json")["cells"] if group["cell"] == cell
             for i in group["items"] if i["ref"] == target_key]
    positions = actors + items
    if len(positions) != 1:
        raise ValueError(f"Expected one placed target {target_key} in {cell}, found {len(positions)}")
    matches = [p for p in read_json(atlas / "mesh-index.json")["entries"] if p["cell"] == cell]
    if len(matches) != 1:
        raise ValueError(f"No unique packaged room mesh for {cell}")
    mesh = read_json((atlas / matches[0]["file"]).with_suffix(".json"))
    origin = mesh["origin_cm"]
    points, links, source = read_grid(archive, cell)
    indices = shortest_path(points, links, portal["arrival"][:3], positions[0])
    route = []
    for i in indices:
        x, y, z = points[i][:3]
        route.append(dict(index=i, tes=[x, y, z], floor_ue_cm=[
            x*1.42875-origin[0], -y*1.42875-origin[1], z*1.42875-origin[2]]))
    return dict(cell=cell, door=door_key, target=target_key, source=source, point_count=len(points),
                directed_links=sum(map(len, links)), route=route,
                scope="Original path-grid guidance. Validate movement and contacts in the packaged game.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("incoming_door")
    parser.add_argument("target")
    parser.add_argument("output", type=Path)
    parser.add_argument("--project", type=Path, default=Path(__file__).resolve().parents[1])
    args = parser.parse_args()
    result = resolve(args.project, args.archive, args.incoming_door, args.target)
    with args.output.open("x", encoding="utf-8") as out:
        json.dump(result, out, indent=2)
        out.write("\n")
    print(f"{result['source']['form']} contains {result['point_count']} nodes, route uses {len(result['route'])}")

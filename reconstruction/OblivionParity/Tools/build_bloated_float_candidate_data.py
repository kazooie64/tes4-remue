#!/usr/bin/env python3
"""Add the pinned, unowned Bloated Float Apple to an isolated candidate copy."""
import argparse
import hashlib
import json
import math
import sqlite3
from pathlib import Path

PROJECT = Path(__file__).resolve().parents[1]
ARCHIVE = Path(r"C:\Dev\reverse-games\oblivion-research\19115871")
RECORDS = ARCHIVE / "legacy" / "records.sqlite"
ATLAS = PROJECT / "Content" / "ParityData" / "Atlas"
BASELINE = Path(r"C:\Dev\gp-awb28")
EVIDENCE = Path(r"C:\Dev\game-parity\scenarios\gameplay-rules\factory-20261127\persistence\bloated-float-apple\evidence")
BASELINE_HASHES = {
    "placed-items.json": "52a04de58b7f71174656b1c79e19b9f0791b79637a3f21c220d8ddbed34b6b2d",
    "mesh-index.json": "c889b99426209737aa1aabddf9bbc900ef31515d7fbe7023b2b957abf1c77c61",
    "world-atlas.json": "8a1cc7d05ea2db59013ff5516242c800913c2912f926e8c4bc25b1c1680a33aa",
    "apple01-render.bin": "6d40f6bf2556b64d3cae2a4a99bb808ee06e5b90f27f27ad4021cdb4f16d1042",
    "apple01-diffuse.png": "c6c03a920f35caea99dbecbfac158bdd88d92e8d0e08787cf847577489aaa85d",
}
PLUGIN_HASHES = {
    "Oblivion.esm": "a26e21ea8c3041f8737ffb3a266129dedb7f8a88590625ecfecd5eb7f66b4a70",
    "AltarESPMain.esp": "1771d044249ccf20577711a0d5692dce785812a761cb46d0ac345224af2060ca",
}
EXPECTED_PLACEMENT = (-5.026082515716553, 38.502357482910156, 490.86737060546875,
                      0.0, 0.7853984236717224, 0.0)


def digest(path):
    h = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            h.update(block)
    return h.hexdigest()


def winner(db, key):
    row = db.execute("""select r.*,p.name plugin,p.sha256 plugin_sha,g.parent group_parent,
                              parent.form_key parent_key
                       from listed_winners r join plugins p on p.id=r.plugin_id
                       join groups g on g.id=r.group_id
                       left join groups parent on parent.id=g.parent
                       where r.form_key=?""", (key,)).fetchone()
    if row is None:
        raise ValueError(f"missing winning record {key}")
    return dict(row)


def fields(db, record_id):
    return [row[0] for row in db.execute(
        "select signature from fields where record_id=? order by ordinal", (record_id,))]


def main():
    global PROJECT, ATLAS, BASELINE
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--project', type=Path, default=PROJECT, help='Target project; use a scratch copy for reproduction.')
    parser.add_argument('--baseline', type=Path, default=BASELINE, help='Immutable pre-integration project; five exact hashes required.')
    parser.add_argument('--evidence', type=Path, default=EVIDENCE, help='Retained input evidence directory; read only.')
    parser.add_argument('--receipt', type=Path, required=True, help='New receipt path; existing files are refused.')
    args = parser.parse_args()
    for name in ('project', 'baseline', 'evidence', 'receipt'):
        if not getattr(args, name).is_absolute():
            parser.error('--' + name + ' must be absolute')
    if args.receipt.exists():
        parser.error('receipt exists; choose a fresh output path')
    PROJECT, BASELINE = args.project.resolve(), args.baseline.resolve()
    ATLAS = PROJECT / 'Content' / 'ParityData' / 'Atlas'
    if not RECORDS.is_file():
        raise FileNotFoundError(RECORDS)
    db = sqlite3.connect(f"file:{RECORDS.as_posix()}?mode=ro", uri=True)
    db.row_factory = sqlite3.Row
    ref = winner(db, "Oblivion.esm:03FE91")
    base = winner(db, "Oblivion.esm:03365D")
    cell = winner(db, "Oblivion.esm:00C1F3")
    if (ref["signature"], ref["plugin"], ref["plugin_sha"], ref["offset"], ref["parent_key"]) != (
            "REFR", "Oblivion.esm", PLUGIN_HASHES["Oblivion.esm"], 16585558, "Oblivion.esm:00C1F3"):
        raise ValueError(f"unexpected Apple placed-reference winner: {ref}")
    if (base["signature"], base["plugin"], base["plugin_sha"], base["offset"], base["edid"]) != (
            "INGR", "AltarESPMain.esp", PLUGIN_HASHES["AltarESPMain.esp"], 3958472, "Apple"):
        raise ValueError(f"unexpected Apple base winner: {base}")
    if (cell["signature"], cell["plugin"], cell["plugin_sha"], cell["offset"], cell["edid"]) != (
            "CELL", "AltarESPMain.esp", PLUGIN_HASHES["AltarESPMain.esp"], 10551170,
            "ICWaterfrontTheBloatedFloat"):
        raise ValueError(f"unexpected Bloated Float cell winner: {cell}")
    if fields(db, ref["id"]) != ["NAME", "DATA"]:
        raise ValueError("Apple ref no longer has exactly NAME/DATA fields")
    if "XOWN" in fields(db, cell["id"]):
        raise ValueError("cell now has XOWN; it is no longer known unowned")
    if "XOWN" in fields(db, ref["id"]):
        raise ValueError("Apple ref now has XOWN; it is no longer known unowned")
    linked_base = db.execute("select target_key from links where record_id=? and role='placed base'",
                             (ref["id"],)).fetchone()
    if not linked_base or linked_base[0] != "Oblivion.esm:03365D":
        raise ValueError("winning Apple ref does not directly link to the Apple base")
    placement = tuple(db.execute("select x,y,z,rx,ry,rz from placements where record_id=?",
                                 (ref["id"],)).fetchone())
    if len(placement) != 6 or any(not math.isclose(a, b, rel_tol=0, abs_tol=1e-6)
                                  for a, b in zip(placement, EXPECTED_PLACEMENT, strict=True)):
        raise ValueError(f"unexpected Apple source transform: {placement}")

    canonical_atlas = BASELINE / "Content" / "ParityData" / "Atlas"
    for name, expected in BASELINE_HASHES.items():
        path = canonical_atlas / name if name in ("placed-items.json", "mesh-index.json", "world-atlas.json") else \
            BASELINE / "Content" / "ParityData" / name
        if digest(path) != expected:
            raise ValueError(f"immutable baseline input drift for {name}: {path}")

    item_path = ATLAS / "placed-items.json"
    items = json.loads(item_path.read_text(encoding="utf-8"))
    canonical_items = json.loads((canonical_atlas / "placed-items.json").read_text(encoding="utf-8"))
    target_cell = "Oblivion.esm:00C1F3"
    canonical_item_cells = {row["cell"] for row in canonical_items["cells"]}
    current_item_cells = [row.get("cell") for row in items["cells"]]
    if len(current_item_cells) != len(set(current_item_cells)):
        raise ValueError("candidate placed-items has duplicate cell keys before upsert")
    candidate_base = [row for row in items["cells"] if row.get("cell") in canonical_item_cells]
    if sorted(candidate_base, key=lambda row: row["cell"]) != sorted(canonical_items["cells"], key=lambda row: row["cell"]):
        raise ValueError("candidate changed unrelated baseline placed-item rows")
    candidate_extra = [row for row in items["cells"] if row.get("cell") not in canonical_item_cells and row.get("cell") != target_cell]
    if len({row.get("cell") for row in candidate_extra}) != len(candidate_extra):
        raise ValueError("candidate placed-items has duplicate non-baseline cell keys")
    items["cells"] = candidate_base + candidate_extra
    x, y, z, rx, ry, rz = placement
    apple = {
        "ref": "Oblivion.esm:03FE91",
        "base": "Oblivion.esm:03365D",
        "name": "Apple",
        "name_source": "winning INGR EDID Apple / FULL LOC_FN_Apple",
        "xyz": [x, y, z],
        "tes_rotation": [rx, ry, rz],
        "scale": 1.0,
        "visual_source": "ParityData/apple01-render.bin",
        "reference_owner": "",
        "reference_owner_type": "",
        "effective_owner": "",
        "effective_owner_source": "winning ref and cell have no XOWN owner field",
        "ref_record_flags": 0,
        "cell_record_flags": 0,
        "source_plugin": "Oblivion.esm",
        "source_record_offset": 16585558,
        "source_plugin_sha256": PLUGIN_HASHES["Oblivion.esm"],
        "source_cell_plugin": "AltarESPMain.esp",
        "source_cell_record_offset": 10551170,
        "source_cell_plugin_sha256": PLUGIN_HASHES["AltarESPMain.esp"],
    }
    items["source"] = "Original Atlas items plus the winning direct, unowned Apple reference 03FE91 in 00C1F3. Empty ownership fields encode known unowned; absent legacy ownership metadata remains unresolved."
    items["cells"].append({
        "cell": target_cell,
        "owner": "",
        "owner_type": "",
        "owner_source": "winning ref and cell have no XOWN owner field",
        "items": [apple],
    })
    items["cells"].sort(key=lambda row: row["cell"])
    if len({row["cell"] for row in items["cells"]}) != len(items["cells"]):
        raise ValueError("placed-items cell keys are not unique after upsert")
    item_path.write_text(json.dumps(items, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")

    index_path = ATLAS / "mesh-index.json"
    index = json.loads(index_path.read_text(encoding="utf-8"))
    canonical_index = json.loads((canonical_atlas / "mesh-index.json").read_text(encoding="utf-8"))
    canonical_mesh_cells = {row["cell"] for row in canonical_index["entries"]}
    current_mesh_cells = [row.get("cell") for row in index["entries"]]
    if len(current_mesh_cells) != len(set(current_mesh_cells)):
        raise ValueError("candidate mesh-index has duplicate cell keys before upsert")
    candidate_base = [row for row in index["entries"] if row.get("cell") in canonical_mesh_cells]
    if sorted(candidate_base, key=lambda row: row["cell"]) != sorted(canonical_index["entries"], key=lambda row: row["cell"]):
        raise ValueError("candidate changed unrelated baseline Atlas mesh-index rows")
    candidate_extra = [row for row in index["entries"] if row.get("cell") not in canonical_mesh_cells and row.get("cell") != target_cell]
    if len({row.get("cell") for row in candidate_extra}) != len(candidate_extra):
        raise ValueError("candidate mesh-index has duplicate non-baseline cell keys")
    index["entries"] = candidate_base + candidate_extra + [{"cell": target_cell, "file": "bloated-float.bin"}]
    index["entries"].sort(key=lambda row: row["cell"])
    index_path.write_text(json.dumps(index, indent=2) + "\n", encoding="utf-8")

    # Check the two authored portal records before claiming ordinary Atlas travel.
    atlas = json.loads((ATLAS / "world-atlas.json").read_text(encoding="utf-8"))
    doors = {row["ref"]: row for row in atlas["portals"]
             if row["ref"] in ("Oblivion.esm:0355F0", "Oblivion.esm:03756D")}
    if set(doors) != {"Oblivion.esm:0355F0", "Oblivion.esm:03756D"}:
        raise ValueError("reciprocal Bloated Float doors missing from pinned Atlas portal data")
    if doors["Oblivion.esm:0355F0"]["destination_ref"] != "Oblivion.esm:03756D" or \
       doors["Oblivion.esm:03756D"]["destination_ref"] != "Oblivion.esm:0355F0":
        raise ValueError("Bloated Float portal pair is not reciprocal")

    mesh_bin = ATLAS / "bloated-float.bin"
    mesh_json = ATLAS / "bloated-float.json"
    if digest(mesh_bin) != "82ecb96b763cc52cc3654a7f87092ff15b2b76aa17bed3cf5f3e4b23fb95c170":
        raise ValueError("exported Bloated Float geometry differs from the accepted source-derived bytes")
    mesh_receipt_data = json.loads(mesh_json.read_text(encoding="utf-8"))
    if mesh_receipt_data.get("cell") != "Oblivion.esm:00C1F3" or mesh_receipt_data.get("vertices") != 56207 or \
       mesh_receipt_data.get("triangles") != 38259:
        raise ValueError("exported geometry receipt changed")
    remaster_mapping_path = args.evidence / "remaster-mapping.json"
    remaster_mapping = json.loads(remaster_mapping_path.read_text(encoding="utf-8"))
    receipt = {
        "schema": 1,
        "post_build_tool_sha256": digest(Path(__file__)),
        "immutable_baseline": str(BASELINE),
        "target_project": str(PROJECT),
        "input_evidence": str(args.evidence),
        "purpose": "case-13 ordinary Atlas candidate: source-derived Bloated Float interior, exact unowned Apple ref, real aim/use and persisted placed identity",
        "steam_build": 19115871,
        "records_db": str(RECORDS),
        "records_db_sha256": digest(RECORDS),
        "winning_records": {
            "ref": {"key": ref["form_key"], "type": ref["signature"], "plugin": ref["plugin"], "offset": ref["offset"], "plugin_sha256": ref["plugin_sha"], "fields": fields(db, ref["id"]), "record_flags": ref["flags"], "parent_cell": ref["parent_key"]},
            "base": {"key": base["form_key"], "type": base["signature"], "plugin": base["plugin"], "offset": base["offset"], "plugin_sha256": base["plugin_sha"], "editor_id": base["edid"], "full_name": base["full_name"]},
            "cell": {"key": cell["form_key"], "type": cell["signature"], "plugin": cell["plugin"], "offset": cell["offset"], "plugin_sha256": cell["plugin_sha"], "editor_id": cell["edid"], "fields": fields(db, cell["id"]), "record_flags": cell["flags"]},
        },
        "placement_tes": {"xyz": [x, y, z], "rotation_radians": [rx, ry, rz], "scale": 1.0},
        "ownership": {"reference_owner": "", "cell_owner": "", "source": "no XOWN subrecord on the winning REFR or CELL; this is known unowned", "all_other_owner_states": "unknown/legacy/missing ownership metadata is not converted to Take"},
        "reciprocal_portals": doors,
        "geometry": {
            "binary": str(mesh_bin), "binary_sha256": digest(mesh_bin),
            "receipt": str(mesh_json), "receipt_sha256": digest(mesh_json),
            "exporter": "world/cheese-ownership/candidate/Tools/export_legacy_expanded.py",
            "archive_input": "Oblivion - Meshes.bsa.zip",
            "geometry_scope": "legacy source-derived winning placed room architecture and props in 00C1F3; not Remastered cooked geometry",
            "collision_scope": "visible architecture triangles used as a practical query-collision proxy; not Havok or authored Remastered collision; exported props are render-only",
            "exporter_sha256": digest(PROJECT / "Tools" / "export_legacy_expanded.py"),
            "archive_zip_sha256": digest(ARCHIVE / "legacy" / "output" / "bsa" / "Oblivion - Meshes.bsa.zip"),
        },
        "reusable_apple_art": {
            "mesh_sha256": digest(PROJECT / "Content" / "ParityData" / "apple01-render.bin"),
            "diffuse_sha256": digest(PROJECT / "Content" / "ParityData" / "apple01-diffuse.png"),
            "source": "already recovered and accepted Apple render stream and diffuse from the pinned build-19115871 asset pipeline",
        },
        "candidate_data_sha256": {
            "placed-items.json": digest(item_path), "mesh-index.json": digest(index_path),
        },
        "remastered_room_mapping": {
            "receipt": str(remaster_mapping_path),
            "receipt_sha256": digest(remaster_mapping_path),
            "catalog_index_sha256": remaster_mapping["catalog_index_sha256"],
            "map_asset": next((row for row in remaster_mapping["mapped_remastered_assets"]["levels"]
                               if row["title"] == "L_ICWaterfrontTheBloatedFloat"), None),
            "candidate_uses_exact_remastered_room": False,
            "placement_limit": remaster_mapping["mapped_remastered_assets"]["placement_limit"],
        },
        "canonical_baseline_sha256": BASELINE_HASHES,
        "limits": [
            "Stock UI/Take behavior has not been captured for this unowned reference.",
            "No walking, line-of-sight, or stock world interaction is proven by the archived source records.",
            "The runtime candidate is tested separately from this source-data receipt.",
        ],
    }
    out = args.receipt
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(receipt, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(json.dumps({"receipt": str(out), "ref": ref["form_key"], "base": base["form_key"],
                      "cell": cell["form_key"], "mesh_sha256": receipt["geometry"]["binary_sha256"],
                      "items_sha256": digest(item_path), "index_sha256": digest(index_path)}, indent=2))


if __name__ == "__main__":
    main()

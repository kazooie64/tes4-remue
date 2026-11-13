"""Build or open the portable title index. Paths in this module are archive-relative."""
import gzip
import hashlib
import itertools
import json
import os
import re
import sqlite3
import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
CATALOG = ROOT / "catalog"
PARTS = {"glb":"Static mesh", "dds":"Texture", "wav":"Audio", "rig":"Skeleton",
         "skinned_mesh":"Skinned mesh data"}
LEGACY = {"animation":"Legacy animation", "motion":"Legacy motion data", "mesh":"Legacy mesh",
          "texture":"Legacy texture", "audio":"Legacy audio"}
KINDS = {"blueprint":"Blueprint bytecode", "bsa":"BSA member", "cef":"Chromium resource",
         "command":"Script command", "cpp-type":"C++ type", "file":"Retail file",
         "level-hint":"Level name", "quest-entry":"Quest stage", "script":"Gameplay script",
         "shader":"Shader assembly", "source-path":"Native source path", "ue-chunk":"IoStore chunk",
         "ue-pak":"Loose cooked file", "ue-script-object":"Unreal script object"}
SIGNATURES = {"QUST":"Quest", "NPC_":"NPC", "PACK":"AI package", "CELL":"Cell", "WRLD":"Worldspace",
              "REFR":"Placed reference", "ACHR":"Placed actor", "ACRE":"Placed creature",
              "WEAP":"Weapon", "ARMO":"Armor", "SPEL":"Spell", "BOOK":"Book", "DIAL":"Dialogue"}


def read_db(path):
    db = sqlite3.connect(Path(path).resolve().as_uri() + "?mode=ro", uri=True, timeout=60)
    db.row_factory = sqlite3.Row
    return db


def slug(label):
    return re.sub(r"[^a-zA-Z0-9]+", "-", label).strip("-").lower()


def source_rows(archive):
    def connect(rel):
        return read_db(archive / rel)

    db = connect("native/functions.sqlite")
    for r in db.execute("""select substr(m.sha256,1,16) mid,m.path,m.directory,f.* from functions f
                           join modules m using(sha256) order by m.path,f.address"""):
        name = "Native function" if r["status"]=="written" else "Native assembly" if r["status"]=="failed" else "External declaration"
        yield name, r["name"], Path(r["path"]).name, "native", r["mid"]+"@"+r["address"]
    db.close()
    db = connect("legacy/records.sqlite")
    for r in db.execute("""select r.id,r.signature,r.edid,r.full_name,r.form_key,p.name from records r
                            join plugins p on p.id=r.plugin_id order by r.id"""):
        title=r["edid"] or r["full_name"] or r["form_key"] or r["signature"]
        label=SIGNATURES.get(r["signature"],"Record "+r["signature"])
        hint=r["name"]
        if r["full_name"] and r["full_name"]!=title:
            hint += " · "+r["full_name"]
        yield label,title,hint,"record",str(r["id"])
    db.close()
    db = connect("unreal/unreal.sqlite")
    for r in db.execute("select rowid,class,asset_name,package_name from registry_asset order by rowid"):
        yield r["class"] or "Unreal asset",r["asset_name"],r["package_name"],"ue-asset",str(r["rowid"])
    for r in db.execute("select kind,source,output from conversion where output is not null and status='decoded'"):
        title = r["source"].rsplit("/",1)[-1].rsplit(".",1)[-1] if r["source"].startswith("/") else Path(r["source"]).stem
        yield PARTS[r["kind"]],title,r["source"],"file","unreal/"+r["output"]
    db.close()
    for rel,table,label,col in [
        ("catalog/skinned-glb/skinned.sqlite","conversion","Skinned mesh","output"),
        ("catalog/bone-animation/animation.sqlite","glb","Bone animation","path"),
        ("catalog/bone-animation/animation.sqlite","neutral","Bone channels","path")]:
        db=connect(rel)
        for r in db.execute(f"select source,{col} from {table} where {col} is not null"):
            yield label,r["source"].rsplit(".",1)[-1],r["source"],"file",(Path(rel).parent/r[col]).as_posix()
        db.close()
    db=connect("legacy/port.sqlite")
    db.execute("attach ? as b",((archive/"legacy/bsa.sqlite").as_uri()+"?mode=ro",))
    for r in db.execute("""select a.kind, a.output_path, min(b.path) path from assets a
                 join b.members b on b.sha256=a.source_sha where a.output_path is not null group by a.source_sha,a.kind"""):
        yield LEGACY[r["kind"]],Path(r["path"]).stem,r["path"],"file","legacy/"+r["output_path"]
    db.close()
    db=connect("catalog/archive.sqlite")
    for r in db.execute("select kind,key,title,path from items where kind not in ('native','record','ue-asset') order by id"):
        kind = r["kind"]
        if kind=="file":
            yield KINDS[kind],Path(r["key"]).name,r["key"],"file","snapshot/"+r["key"]
        else:
            yield KINDS[kind],r["title"] or r["key"] or "(unnamed)",r["path"] or "",kind,r["key"]
    db.close()
    for p in sorted((archive/"catalog/media").glob("*.mp4")):
        yield "Movie",p.stem,"MP4","file",p.relative_to(archive).as_posix()
    # Both mapping databases have sorted, disjoint keys. Merge them alongside the original Zen inventory.
    import heapq
    import contextlib
    with contextlib.ExitStack() as stack:
        def opened(rel):
            return stack.enter_context(contextlib.closing(connect(rel)))
        zen=opened("unreal/state/zen.sqlite")
        primary=opened("unreal/state/mapped-properties.sqlite")
        extra=opened("unreal/state/mapped-complement.sqlite")
        primary_rows=primary.execute("select ordinal,export_index,class from object_result order by ordinal,export_index")
        extra_rows=extra.execute("""select r.ordinal,r.export_index,c.name from object_result r
                     join class_name c on c.id=r.class_id order by r.ordinal,r.export_index""")
        classes=heapq.merge(primary_rows,extra_rows,key=lambda r:(r[0],r[1]))
        packs=dict(zen.execute("select ordinal,name from zen_package"))
        objects=zen.execute("select ordinal,export_index,name from zen_export order by ordinal,export_index")
        for obj,cls in itertools.zip_longest(objects,classes):
            if obj is None or cls is None or (obj[0],obj[1])!=(cls[0],cls[1]):
                raise ValueError("Mapped class and Zen export identity mismatch.")
            yield "Unreal object",obj[2] or "(unnamed)",f"{cls[2]} · {packs[obj[0]]}","ue-export",f"{obj[0]}#{obj[1]}"


def write_record(out,values):
    out.write(json.dumps(values,ensure_ascii=False,separators=(",",":"))+"\n")


def build_titles(archive):
    CATALOG.mkdir(exist_ok=True)
    dest=CATALOG/"titles"
    dest.mkdir(exist_ok=True)
    chunks=[]
    names={}
    counts={}
    hints={}
    def intern(name,table):
        if name not in table:table[name]=len(table)
        return table[name]
    source=iter(source_rows(archive))
    while batch:=list(itertools.islice(source,16000)):
        file=f"titles/{len(chunks):04d}.jsonl.gz"
        with gzip.open(CATALOG/file,"wt",encoding="utf-8",compresslevel=6,newline="\n") as out:
            for label,title,hint,kind,key in batch:
                ix=intern(label,names)
                counts[label]=counts.get(label,0)+1
                write_record(out,[ix,title,hint or "",intern(kind,hints),key])
        chunks.append({"path":file,"rows":len(batch),"sha256":hashlib.sha256((CATALOG/file).read_bytes()).hexdigest()})
    structure={"format":1,"build":19115871,"labels":list(names),"kinds":list(hints),"counts":counts,"chunks":chunks}
    tmp=CATALOG/"index.pending"
    tmp.write_text(json.dumps(structure,indent=2,ensure_ascii=False)+"\n",encoding="utf-8")
    os.replace(tmp,CATALOG/"index.json")


def index_db():
    """The key follows the git content; an atomic replacement allows independent callers."""
    import tempfile
    meta=(CATALOG/"index.json").read_bytes()
    info=json.loads(meta)
    stamp=hashlib.sha256(meta).hexdigest()[:16]
    cache=ROOT/".download-cache"
    cache.mkdir(exist_ok=True)
    result=cache/f"lookup-{stamp}.sqlite"
    if result.is_file():
        return result
    print("Preparing the local search index for this checkout…",file=sys.stderr,flush=True)
    fd,stage=tempfile.mkstemp(dir=cache,suffix=".building")
    os.close(fd)
    try:
        db=sqlite3.connect(stage)
        db.executescript("""pragma journal_mode=off; pragma synchronous=off;
          create table item(id integer primary key,type integer,title text,hint text,kind integer,key text);
          create virtual table find using fts5(title,hint,type,content='',tokenize='unicode61 remove_diacritics 2');
          create table type(id integer primary key,label text unique);
          create table kind(id integer primary key,label text unique);
        """)
        db.executemany("insert into type values(?,?)",enumerate(info["labels"]))
        db.executemany("insert into kind values(?,?)",enumerate(info["kinds"]))
        next_id=0
        for chunk in info["chunks"]:
            path=CATALOG/chunk["path"]
            if chunk.get("sha256") and hashlib.sha256(path.read_bytes()).hexdigest()!=chunk["sha256"]:
                raise ValueError("Title shard checksum mismatch: "+chunk["path"])
            with gzip.open(path,"rt",encoding="utf-8") as f:
                rows=[json.loads(line) for line in f]
            if len(rows)!=chunk["rows"]:raise ValueError("Title shard count mismatch")
            db.executemany("insert into item values(?,?,?,?,?,?)",((next_id+i,*r) for i,r in enumerate(rows,1)))
            db.executemany("insert into find(rowid,title,hint,type) values(?,?,?,?)",
                           ((next_id+i,r[1],r[2],info["labels"][r[0]]) for i,r in enumerate(rows,1)))
            next_id+=len(rows)
        db.execute("create index lookup_key on item(kind,key)")
        db.execute("create index lookup_type on item(type,id)")
        db.commit()
        db.close()
        if not result.exists():
            try:os.rename(stage,result)
            except FileExistsError:pass
    finally:
        Path(stage).unlink(missing_ok=True)
    return result


if __name__=="__main__":
    import argparse
    cmd=argparse.ArgumentParser(description="Regenerate the title inventory from a restored archive.")
    cmd.add_argument("archive",type=Path)
    build_titles(cmd.parse_args().archive.resolve())

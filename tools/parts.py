"""Search the private archive, get a single item, or restore selected collections."""
import argparse
import contextlib
import functools
import gzip
import hashlib
import json
import os
import re
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import urllib.parse
import zipfile
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path, PurePosixPath

from catalog import CATALOG, ROOT, index_db, read_db


REPOSITORY = "kazooie64/tes4-remue"


@functools.lru_cache(maxsize=1)
def connection_path():
    return index_db()


def lookup():
    return read_db(connection_path())


def manifest_db():
    src=CATALOG/"volumes.json"
    cache=ROOT/".download-cache"
    cache.mkdir(exist_ok=True)
    index=cache/("files-"+file_digest(src)[:16]+".sqlite")
    if index.exists():return read_db(index)
    manifest=json.loads(src.read_text(encoding="utf-8"))
    with tempfile.TemporaryDirectory(dir=cache) as tmp:
        staging=Path(tmp)/"files.sqlite"
        with contextlib.closing(sqlite3.connect(staging)) as db:
            db.executescript("""pragma journal_mode=off; pragma synchronous=off;
                create table file(path text primary key,size integer,sha text,slices text) without rowid;
                create table volume(id integer primary key,name text,tag text,bytes integer,sha text,asset integer,collection text);""")
            for v in manifest["volumes"]:
                db.execute("insert into volume values(?,?,?,?,?,?,?)",(v["id"],v["name"],v["tag"],v["bytes"],v["sha256"],v["asset_id"],v["collection"]))
            for shard in manifest["file_shards"]:
                path=CATALOG/shard["path"]
                if file_digest(path)!=shard["sha256"]:raise ValueError("File index shard checksum mismatch")
                with gzip.open(path,"rt",encoding="utf-8") as f:rows=[json.loads(line) for line in f]
                if len(rows)!=shard["rows"]:raise ValueError("File index shard count mismatch")
                db.executemany("insert into file values(?,?,?,?)",((p,n,h,json.dumps(s)) for p,n,h,s in rows))
            db.commit()
        try:os.link(staging,index)
        except FileExistsError:pass
    return read_db(index)


def search(query, label="", limit=35, offset=0):
    words = re.findall(r"[^\W_]+",query,flags=re.UNICODE)
    limit=max(1,min(int(limit),100))
    offset=max(0,int(offset))
    with contextlib.closing(lookup()) as db:
        columns="i.title,i.hint,t.label as type,k.label as kind,i.key"
        params=[]
        if words:
            sql=f"select {columns} from find join item i on i.id=find.rowid"
            params.append(" AND ".join('"'+w+'"*' for w in words))
            where=" where find match ?"
        else:
            sql=f"select {columns} from item i"
            where=" where 1=1"
        sql+=" join type t on t.id=i.type join kind k on k.id=i.kind"+where
        if label:
            sql+=" and t.label=? collate nocase"
            params.append(label)
        if words:
            sql+=" order by rank"
        else:
            sql+=" order by i.id"
        rows=list(map(dict,db.execute(sql+" limit ? offset ?",(*params,limit+1,offset))))
    return {"items":rows[:limit],"more":len(rows)>limit}


def file_digest(path):
    with Path(path).open("rb") as f:
        return hashlib.file_digest(f,"sha256").hexdigest()


def safe_path(text):
    p=PurePosixPath(text)
    if p.is_absolute() or ".." in p.parts or "\\" in text or ":" in text:
        raise ValueError("Expected an archive-relative filename.")
    return p


class Archive:
    def __init__(self,cache,source=None):
        self.cache=Path(cache).resolve()
        self.source=Path(source).resolve() if source else None
        self.db=manifest_db()
        self.downloads=self.cache/"volumes"
        self.files=self.cache/"files"
        self.checked=set()

    def close(self):
        self.db.close()

    def volume(self,volume_id):
        v=self.db.execute("select * from volume where id=?",(volume_id,)).fetchone()
        if v is None:
            raise KeyError(f"Unknown volume {volume_id}")
        directory=self.downloads/v["sha"]
        directory.mkdir(parents=True,exist_ok=True)
        dest=directory/v["name"]
        if dest.is_file() and dest.stat().st_size==v["bytes"] and (v["sha"] in self.checked or file_digest(dest)==v["sha"]):
            self.checked.add(v["sha"])
            return dest
        with tempfile.TemporaryDirectory(dir=directory) as tmp:
            new=Path(tmp)/v["name"]
            for attempt in range(3):
                with new.open("wb") as stream:
                    result=subprocess.run(["gh","api","-H","Accept: application/octet-stream",
                                    f"repos/{REPOSITORY}/releases/assets/{v['asset']}"],
                                   stdout=stream,stderr=subprocess.PIPE)
                if result.returncode==0:break
                message=result.stderr.decode(errors="replace").strip()
                if "rate limit" in message.lower():
                    raise OSError("GitHub temporarily limited downloads. Retry after its limit resets, or set TEV4_ARCHIVE to an offline copy.")
                if attempt==2:
                    raise OSError(message or "GitHub download failed.")
                import time
                time.sleep(2**attempt)
            if new.stat().st_size!=v["bytes"] or file_digest(new)!=v["sha"]:
                raise ValueError("Release asset digest mismatch for "+v["name"])
            os.replace(new,dest)
        self.checked.add(v["sha"])
        return dest

    def file(self,rel):
        safe_path(rel)
        r=self.db.execute("select * from file where path=?",(rel,)).fetchone()
        if self.source:
            local=(self.source/rel).resolve()
            if not local.is_relative_to(self.source):raise ValueError("File is outside the local archive.")
            if local.is_file():
                # Local WAL pages are part of a SQLite read. Release databases are checkpointed.
                if r is None or rel.endswith(".sqlite") or (local.stat().st_size==r["size"] and file_digest(local)==r["sha"]):
                    return local
        if r is None:
            if not json.loads((CATALOG/"volumes.json").read_bytes()).get("complete"):
                raise FileNotFoundError("This file is outside the currently published manifest. After publication, run git pull: "+rel)
            raise KeyError("Unknown archived path: "+rel)
        dest=self.files/rel
        if dest.is_file() and dest.stat().st_size==r["size"] and file_digest(dest)==r["sha"]:
            return dest
        dest.parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
            new=Path(tmp)/"file"
            with new.open("wb") as out:
                for v,entry,n in json.loads(r["slices"]):
                    with zipfile.ZipFile(self.volume(v)) as archive:
                        if archive.getinfo(entry).file_size!=n: raise ValueError("Wrong ZIP member length")
                        with archive.open(entry) as z:shutil.copyfileobj(z,out,1024**2)
            if new.stat().st_size!=r["size"] or file_digest(new)!=r["sha"]:
                raise ValueError("Archive file digest mismatch: "+rel)
            os.replace(new,dest)
        return dest

    def one(self,path,sql,args):
        with contextlib.closing(read_db(self.file(path))) as db:
            row=db.execute(sql,args).fetchone()
        if row is None:raise KeyError("No matching entry in "+path)
        return dict(row)

    def properties(self,ordinal,index):
        with contextlib.closing(read_db(self.file("unreal/state/mapped-properties.sqlite"))) as db:
            row=db.execute("select payload_zlib from object_result where ordinal=? and export_index=?",(ordinal,index)).fetchone()
        if row is not None:
            p=json.loads(zlib.decompress(row[0]))
        else:
            b=self.one("unreal/state/mapped-complement.sqlite",
                """select b.batch,b.offset,b.size,r.block_line from object_result r join block b on b.id=r.block_id
                   where r.ordinal=? and r.export_index=?""",(ordinal,index))
            path=self.file("unreal/converted/mapped-complement-blocks/"+b["batch"]+".blocks")
            with path.open("rb") as stream:
                stream.seek(b["offset"])
                p=json.loads(gzip.decompress(stream.read(b["size"])).splitlines()[b["block_line"]])
        if (p["o"],p["i"])!=(ordinal,index):raise ValueError("Mapped object identity mismatch")
        for field in p.get("f",[]):
            if "v_file" in field:
                path=self.file("unreal/"+field["v_file"])
                if file_digest(path)!=field["sha256"]:raise ValueError("Mapped property digest mismatch")
                with gzip.open(path,"rb") as f:field["v"]=json.load(f)
        return p

    def native(self,key):
        module,address=key.split("@",1)
        row=self.one("native/functions.sqlite",
            """select f.*,m.directory from functions f join modules m using(sha256)
               where m.sha256 like ? and address=?""",(module+"%",address))
        base=PurePosixPath("native",row["directory"])
        chunk=base/row["container"]
        if row["source"]:
            return self.file((chunk.parent/row["source"]).as_posix())
        if row["line"] is None:return row
        with gzip.open(self.file(chunk.as_posix()),"rt",encoding="utf-8") as stream:
            for i,line in enumerate(stream,1):
                if i==row["line"]:
                    obj=json.loads(line)
                    if obj["address"]!=address:raise ValueError("Native address mismatch")
                    return obj.get("pseudocode") or obj.get("listing_text") or obj
        raise ValueError("Native chunk ended before the indexed line")

    def resolve(self,kind,key):
        if kind=="file":return self.file(key)
        if kind=="native":return self.native(key)
        if kind=="ue-export":return self.properties(*map(int,key.split("#")))
        if kind=="bsa":
            archive,num=key.rsplit("#",1)
            record=self.one("legacy/bsa.sqlite","select * from members where archive=? and ordinal=?",(archive,int(num)))
            with zipfile.ZipFile(self.file("legacy/output/bsa/"+archive+".zip")) as z:
                data=z.read(record["zip_member"])
            if hashlib.sha256(data).hexdigest()!=record["sha256"]:raise ValueError("BSA member digest mismatch")
            return data
        if kind in {"script","quest-entry"}:
            ident,ix=map(int,key.split("#"))
            table="scripts" if kind=="script" else "quest_entries"
            row=self.one("legacy/records.sqlite",f"select * from {table} where record_id=? and ordinal=?",(ident,ix))
            return (row.get("source") or row.get("bytecode") or row) if kind=="script" else row
        if kind=="record":
            with contextlib.closing(read_db(self.file("legacy/records.sqlite"))) as db:
                row=db.execute("select r.*,p.name as plugin from records r join plugins p on p.id=r.plugin_id where r.id=?",(int(key),)).fetchone()
                if not row:raise KeyError(key)
                result=dict(row)
                for t in ("fields","stages","placements","packages","conditions","scripts","links","remaster_refs","quest_entries"):
                    found=list(map(dict,db.execute(f"select * from {t} where record_id=?",(int(key),))))
                    if found:result[t]=found
                return result
        if kind=="blueprint":
            o,i=map(int,key.split("#"))
            row=self.one("catalog/blueprints.sqlite","select * from functions where ordinal=? and export_index=?",(o,i))
            for field in ("fields","code"):row[field]=json.loads(row.pop(field+"_json"))
            return row
        if kind=="command":
            row=self.one("catalog/commands.sqlite","select * from command where id=? or name=? collate nocase",(key,key))
            result={"command":row}
            for role in ("execute","evaluate","parse"):
                if row.get(role+"_va"):result[role+"_key"]="b7be7e6ebe9424f6@ram:"+row[role+"_va"]
            return result
        if kind in {"cef","shader"}:
            name,num=key.rsplit("#",1)
            if kind=="shader":
                return self.one("catalog/loose.sqlite","select c.assembly from shaders s join shader_code c using(sha256) where s.path=? and s.ordinal=?",(name,int(num)))["assembly"]
            row=self.one("catalog/loose.sqlite","select * from cef where path=? and resource_id=?",(name,int(num)))
            with self.file("snapshot/"+name).open("rb") as f:
                f.seek(row["offset"]);data=f.read(row["size"])
            if hashlib.sha256(data).hexdigest()!=row["sha256"]:raise ValueError("Resource digest mismatch")
            return data
        if kind=="ue-pak":
            row=self.one("unreal/unreal.sqlite","select output from pak_entry where rowid=?",(key,))
            return self.file("unreal/"+row["output"])
        if kind=="ue-asset":
            row=self.one("unreal/unreal.sqlite","select * from registry_asset where rowid=?",(key,))
            if row.get("tags_json"):row["tags"]=json.loads(row.pop("tags_json"))
            if row.get("owner_id"):
                with contextlib.closing(read_db(self.file("unreal/unreal.sqlite"))) as db:
                    row["chunks"]=[dict(r) for r in db.execute("""select c.container,c.ordinal,c.chunk_id,c.type,p.path
                        from io_chunk c left join io_path p using(container,ordinal) where owner_id=?""",(row["owner_id"],))]
            return row
        if kind=="ue-chunk":
            name,num=key.rsplit("#",1)
            return self.one("unreal/unreal.sqlite","select c.*,p.path from io_chunk c left join io_path p using(container,ordinal) where c.container=? and c.ordinal=?",(name,int(num)))
        if kind=="ue-chunk-bytes":
            row=self.resolve("ue-chunk",key)
            container=self.one("unreal/unreal.sqlite","select relative_path from container where name=?",(row["container"],))
            if os.name!="nt":
                raise ValueError("Raw IoStore extraction requires the bundled Windows reader. Chunk metadata and portable assets work on other platforms.")
            toc=PurePosixPath("snapshot",container["relative_path"])
            # Split IoStore containers use the shipped _sN.ucas sibling naming convention.
            prefix=toc.with_suffix("").as_posix()
            names=[r[0] for r in self.db.execute("select path from file where path>=? and path<?",(prefix,prefix+"\uffff"))]
            if self.source:
                parents=self.source/toc.parent
                if parents.is_dir():
                    names.extend(p.relative_to(self.source).as_posix() for p in parents.glob(toc.stem+"*.ucas"))
            files=sorted({p for p in names if re.fullmatch(re.escape(prefix)+r"(?:_s\d+)?\.ucas",p,re.I)})
            if not files:raise FileNotFoundError("No IoStore payload found for "+str(toc))
            staged=self.cache/"io"/toc.parent
            staged.mkdir(parents=True,exist_ok=True)
            for rel in [toc.as_posix(),*files]:
                dest=staged/PurePosixPath(rel).name
                if not dest.exists():
                    try:os.link(self.file(rel),dest)
                    except FileExistsError:pass
            reader=self.file("unreal/tools/retoc.exe")
            dll=self.file("unreal/tools/oo2core_9_win64.dll")
            env=os.environ.copy()
            env["PATH"]=str(dll.parent)+os.pathsep+env.get("PATH","")
            with tempfile.TemporaryDirectory(dir=self.cache) as tmp:
                out=Path(tmp)/"chunk"
                subprocess.run([str(reader),"get",str(staged/toc.name),row["chunk_id"],str(out)],
                               cwd=reader.parent,env=env,check=True,stdout=subprocess.DEVNULL)
                if out.stat().st_size!=row["bytes"]:raise ValueError("Decoded chunk size mismatch")
                return out.read_bytes()
        table,path,col = {
            "cpp-type":("types","catalog/native-types.sqlite","rva"),
            "source-path":("source_paths","catalog/native-types.sqlite","file_offset"),
            "level-hint":("level_hint","catalog/links.sqlite","hint"),
            "ue-script-object":("script_object","unreal/unreal.sqlite","global_id"),
        }[kind]
        return self.one(path,f"select * from {table} where {col}=?",(key,))


def as_json(obj):
    return json.dumps(obj,ensure_ascii=False,indent=2,default=lambda v:v.hex() if isinstance(v,bytes) else str(v))


def save_item(dest,value):
    dest=Path(dest)
    if dest.exists():raise FileExistsError("Choose a new output file: "+str(dest))
    dest.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
        part=Path(tmp)/"item"
        if isinstance(value,Path):shutil.copyfile(value,part)
        elif isinstance(value,bytes):part.write_bytes(value)
        elif isinstance(value,str):part.write_text(value,encoding="utf-8",newline="\n")
        else:part.write_text(as_json(value)+"\n",encoding="utf-8",newline="\n")
        # A hard link publishes the finished file without replacing a concurrent caller's output.
        os.link(part,dest)


def serve(port):
    connection_path()
    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            url=urllib.parse.urlsplit(self.path)
            try:
                if url.path=="/api/search":
                    q=urllib.parse.parse_qs(url.query)
                    data=as_json(search(q.get("q",[""])[0],q.get("type",[""])[0],int(q.get("limit",[35])[0]),
                                        int(q.get("offset",[0])[0]))).encode()
                    mime="application/json"
                elif url.path=="/api/types":
                    info=json.loads((CATALOG/"index.json").read_text(encoding="utf-8"))
                    data=as_json(info["counts"]).encode();mime="application/json"
                elif url.path in ("/","/index.html"):
                    data=(ROOT/"index.html").read_bytes();mime="text/html"
                else:
                    self.send_error(404);return
                self.send_response(200);self.send_header("Content-Type",mime+"; charset=utf-8")
                self.send_header("Content-Length",str(len(data)));self.end_headers();self.wfile.write(data)
            except (ValueError,KeyError) as e:self.send_error(400,str(e))
            except (ConnectionAbortedError,ConnectionResetError,BrokenPipeError):pass
        def log_message(self,*args):pass
    with ThreadingHTTPServer(("127.0.0.1",port),Handler) as server:
        print(f"Archive index at http://127.0.0.1:{server.server_port}/",flush=True)
        server.serve_forever()


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    sub=parser.add_subparsers(dest="action",required=True)
    s=sub.add_parser("search");s.add_argument("query",nargs="?",default="");s.add_argument("--type",default="")
    s.add_argument("--limit",type=int,default=20)
    s=sub.add_parser("serve");s.add_argument("--port",type=int,default=8783)
    s=sub.add_parser("get");s.add_argument("kind");s.add_argument("key");s.add_argument("--out",required=True,type=Path)
    s.add_argument("--view",choices=["bytes"],help="Export raw decompressed payload for an IoStore chunk.")
    s=sub.add_parser("restore");s.add_argument("destination",type=Path);s.add_argument("--collection",action="append",default=[])
    args=parser.parse_args()
    try:
        if args.action=="serve":serve(args.port);return
        if args.action=="search":
            print(as_json(search(args.query,args.type,args.limit)));return
        arc=Archive(ROOT/".download-cache",os.environ.get("TEV4_ARCHIVE"))
        try:
            if args.action=="get":
                if args.view and args.kind!="ue-chunk":
                    raise ValueError("--view bytes applies to ue-chunk entries.")
                save_item(args.out,arc.resolve("ue-chunk-bytes" if args.view else args.kind,args.key))
                print(as_json({"path":str(args.out.resolve()),"bytes":args.out.stat().st_size,"sha256":file_digest(args.out)}));return
            restore(arc,args.destination,args.collection)
        finally:arc.close()
    except (ValueError,KeyError,OSError,sqlite3.Error,subprocess.CalledProcessError) as e:
        parser.exit(1,str(e)+"\n")


def restore(arc,destination,collections):
    from collections import defaultdict
    dest=destination.resolve()
    dest.mkdir(parents=True,exist_ok=True)
    volumes={r["id"]:r for r in arc.db.execute("select * from volume")}
    known={r["collection"] for r in volumes.values()}
    if set(collections)-known:raise ValueError("Unknown collection. Available: "+", ".join(sorted(known)))
    selected={i for i,v in volumes.items() if not collections or v["collection"] in collections}
    # Process each volume once. Incomplete large files remain restartable in the cache.
    by_volume=defaultdict(list)
    dest_preexisted=any(dest.iterdir())
    for row in arc.db.execute("select * from file"):
        pieces=json.loads(row["slices"])
        if pieces[0][0] not in selected:continue
        path=dest/safe_path(row["path"])
        if dest_preexisted and path.exists():
            if path.is_file() and path.stat().st_size==row["size"] and file_digest(path)==row["sha"]:continue
            raise FileExistsError("Different file already exists: "+str(path))
        for number,(v,entry,n) in enumerate(pieces):
            by_volume[v].append((path,entry,n,number,len(pieces),row["sha"]))
    staged=dest/".tev4-restore"
    staged.mkdir(exist_ok=True)
    for vid,items in sorted(by_volume.items()):
        v=volumes[vid]
        cache_path=arc.downloads/v["sha"]/v["name"]
        already_cached=cache_path.exists()
        local=arc.volume(vid)
        with zipfile.ZipFile(local) as volume:
            for path,entry,size,i,count,sha in items:
                if not path.resolve().is_relative_to(dest):
                    raise ValueError("An output path leaves the chosen restore directory.")
                path.parent.mkdir(parents=True,exist_ok=True)
                name=hashlib.sha256(str(path.relative_to(dest)).encode()).hexdigest()
                piece=staged/(name+f".{i}")
                with volume.open(entry) as f,piece.open("wb") as o:shutil.copyfileobj(f,o,1024**2)
                if piece.stat().st_size!=size:raise ValueError("Bad restored slice of "+str(path))
                if i==count-1:
                    whole=piece if count==1 else staged/(name+".whole")
                    if count>1:
                        with whole.open("wb") as output:
                            for j in range(count):
                                with (staged/(name+f".{j}")).open("rb") as f:shutil.copyfileobj(f,output,1024**2)
                    if file_digest(whole)!=sha:raise ValueError("Restored file digest mismatch: "+str(path))
                    os.link(whole,path)
                    if count>1:whole.unlink()
                    for j in range(count):(staged/(name+f".{j}")).unlink()
        if not already_cached:
            local.unlink(missing_ok=True)
        print(volumes[vid]["name"],flush=True)
    if not any(staged.iterdir()):staged.rmdir()


if __name__=="__main__":
    main()

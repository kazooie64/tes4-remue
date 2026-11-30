# Working with this archive

Use the collection directory in `catalog/README.md` to choose a type. The title index identifies each part by a kind and a stable key. Use `python tools/parts.py search "SetStage"` to find an entry and `python tools/parts.py get KIND KEY --out FILE` to retrieve it. Native addresses include a module identifier. Unreal object coordinates use `ordinal#export_index`.

The private release volumes hold the source snapshot, native analysis, cooked game data and portable derivatives. `catalog/volumes.json` maps file and volume checksums. Use a separate output directory when porting a part. Preserve the source identity in derived work.

Files under `catalog/titles/` and `catalog/files/` are generated JSON Lines compressed with gzip. The type and kind dictionaries in `catalog/index.json` apply to every title shard. File shard rows contain the archive-relative path, byte count, SHA-256 and ordered ZIP members. A release can be restored by collection using `python tools/parts.py restore archive --collection static-meshes`.

For new Nitro Unreal builds, follow [Build and verify](reconstruction/OblivionParity/README.md#build-and-verify). Run the slot report before dispatching build work. Workers can prepare changes concurrently and submit commits or patches to the single packaging slot. Historical UAT commands record earlier runs and bypass the current space check.

# Packaged runtime acceptance and evidence

This is the acceptance matrix for this Unreal reconstruction. A row becomes a verified candidate result only when `verify_package.py` runs successfully against the actual shipped package and its `verification.json` contains the corresponding passing checks. The script pins retail files before running two independent, relocated package scenarios in separate initially empty user directories. It runs write and read in separate native processes, checks their actual exit status and timeout, hashes each package file and save file, and compares both receipts. It does not launch retail or write its saves. Run from any directory:

```powershell
python Tools/verify_package.py <packaged-Windows-directory> --output <new-evidence-directory>
```

| Acceptance | Retail or reconstruction basis | Candidate test and limit |
| --- | --- | --- |
| Standalone, relocation and clean profile | Package behavior, no retail equivalence implied | Copy and hash all package files; execute the actual Win64 executable in a new location with `-nullrhi`, a unique `-UserDir` and bounded timeouts, twice. Confirms headless startup, not visible rendering, input hardware or a separate PC. |
| Cell and wedge pickup | Capture `56816af717cca70af06dd6875c620595357918ee2aa950f856363adf598c8761`; baseline `07-initial-console.png`, target `19-target-aligned.png`, and count `25-recheck-inventory.png`. Retail console transcribed 1 to 2, HUD identified a Cheese Wedge; the hex placement identity is static evidence. | Compare cell `0002C1C1`, base `00033668`, placed ref `0003EFE7`, prompt and count 1 to 2. Scripted aim/use calls share gameplay methods, but are not physical keyboard input or matching retail pose. |
| Save and reload | Same retail capture and `38-after-slot-reload.png`: count 2 after loading, reversing an unsaved removal. Retail capture was made in one retail process. | Two distinct save files in an isolated directory; a second game process loads both and matches cell, inventory references/owners, progression, quest, NPCs and transform. Candidate persistence is not retail save-format compatibility. |
| Quest branches | `quest-readbacks.json` SHA-256 `939d24b5db3b905641390d6824f5a7a96e9f694097c8a0a06949b89c7870fdc2`; direct stage 200 read `[200,0,1]`; via 190 read `[200,1,1]`, with latter restored and repeated. Raw `quest-direct-200.png`, `quest-via-190.png`, and `quest-via-after-reload.png` are hash-pinned by the verifier. | Compare the two stage/done triples; exercise repeat, persistence and two distinct slots. The initial implementation used summaries. The release compares the full English text, completion flag and dated entry count using verify_quest_journal.py and actual retail saves. |
| Menus, doors and world | Candidate implementation only unless independently captured | Script invokes menu selection/confirmation/cancel and door-use methods, and reports actual results and scene geometry; no claim of physical input, visual equivalence, navigation route, complete world, or retail transition timings. |
| Collision/movement | Prior held-out retail collision differs from prior candidate. | Not exercised here. No collision or movement parity pass should be inferred. |

The retail transcription is tied to preserved frames, not automated OCR. Exact original inputs, start pose, whole-game content, unobserved game rules and original save compatibility remain outside the test. Prior comparisons do not establish a result for this new Unreal package. A passing verifier does not establish all-game parity or desktop graphical playability.

## Optional Windows network-isolated regression

```powershell
python Tools/offline_appcontainer.py <packaged-Windows-directory> --output <new-evidence-directory>
```

Requires 64-bit Windows supporting AppContainer profile creation and process security-capability attributes, permission to create and delete a per-user AppContainer profile and change ACLs on the disposable temporary tree, Python 3, `icacls.exe`, and Windows `curl.exe`. Two TCP controls require a functioning loopback listener; the local-interface control also requires an available routed IPv4 interface. No GPU or hardware virtualization is required for this headless test. The harness creates a unique disposable profile, grants its SID access to a new temporary copy and user directory only, runs the packaged game with no capabilities, then deletes the profile and temporary tree. Its save evidence is copied to the new output directory. It does not configure the machine firewall or alter retail saves.

The verifier inspects each suspended process's actual Windows token and requires `TokenIsAppContainer` true and zero capabilities. An ordinary process must reach a controlled TCP listener; a container process must fail to reach it and the listener must not see the container request. Both loopback and, where a routed IPv4 exists, a local-interface address are exercised. A timeout is accepted only for curl's connection failure, with no received request. This is evidence of the tested TCP boundaries and game operation under a no-capability token; it does not prove the absence of all network mechanisms or that a normal launch is network-isolated. The package still uses scripted methods, `-nullrhi`, and isolated saves.

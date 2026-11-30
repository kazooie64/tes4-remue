# Oblivion Parity

A standalone Windows reconstruction in Unreal Engine 5.9 using the archived Steam build 19115871. The [project scorecard](../../../../docs/oblivion-parity-scorecard.md) describes coverage and the open retail comparisons.

Launch the [Windows Shipping build](../../../../scenarios/gameplay-rules/factory-20261127/review/shared-systems-audit/shared-release-06/Windows/OblivionParity.exe) to play offline. Keep its adjacent Engine and OblivionParity directories together. Choose New for Adrian's house, Continue to resume the newest usable slot, or Load to choose a slot. In game, press Tab, then 4, then 0 for the Imperial City Waterfront. Walk to the Bloated Float door and press E to enter. You can take the apple and save inside or outside the tavern. The ship and tavern use untextured legacy geometry. The Shipping package passed 130 relocation and save checks. At Adrian's house, the measured timing replay passed all three settled endpoints and signed lateral gates. The second hold still has a 0.702 cm intermediate position error. On a second approach, one of three holds passes. [Paired collision replay](../../../../scenarios/gameplay-rules/factory-20261127/world/retail-frame-clock/paired-20261129/comparison.json) and [package regression](../../../../scenarios/gameplay-rules/factory-20261127/review/shared-systems-audit/qualification-release-06.json).

The [Windows Development build](../../../../scenarios/gameplay-rules/factory-20261127/review/ownership-package/Packaged-corrected/Windows/OblivionParity.exe) contains the same load-confirmation and placed-item changes and supports Unreal trace diagnostics. The [November 24 distribution](../Packaged/Windows/OblivionParity.exe) is retained for historical comparisons.

| Action | Controls |
| --- | --- |
| Move, look, jump | WASD, mouse, Space |
| Use the object in sight | E |
| Journal and inventory | J |
| Save or load | Tab, then 1 or 2. Choose slot 1 or 2 and press Enter. Esc backs out. |
| Travel | Tab, then 4. Choose 1 for Adrian’s house, 5 for the museum inspection, 6 for the portal atlas, 7 for Anvil, 8 for Bruma or 9 for Tamriel terrain. |
| Browse the atlas | 1 and 2 move one entry. 3 and 4 move twenty. Enter loads the displayed cell. |

Adrian’s house uses archived remaster placement meshes. Anvil and Bruma include building shells and placements converted from the shipped legacy archives. The lighthouse floor uses its archived diffuse texture. Most materials and other atlas rooms have simplified presentation. The landscape streams legacy elevation around the forest starting area. Terrain by itself has no town buildings or inhabitants.

In the museum inspection, speak to Una, collect an oddity and bring it back. Donation advances the model through Una’s placement event. The labeled death control exercises the alternate journal branch. The inspection bed uses the adjacent pending-level fixture. Ordinary skill-XP accumulation, NPC scheduling and retail timing are still under investigation.

## Shared gameplay and saves

The player can buy an Armorer lesson from Rohssan, rest in the Waterfront shack and allocate the earned points. From the travel atlas, select the Bloated Float to pick up two distinct unowned oranges. The actual Museum of Oddities interior places the player at the archived doorway. Follow the stairs down to Una Armina and use Talk to start SE38. Ulfgar Fog-Eye in his house has a separate identity and starts with 86 health. Saving and loading uses two independent local slots.

The trainer purchase and reload tests use the actual Market District shop and placed trainer. The separate training-controls report uses synthetic inputs for cancellation and inadequate funds. The museum and Ulfgar use simplified character models. The five-book comparison starts near each warehouse shelf. The second tested collision approach in Adrian's house still has two failed holds. See the [qualification receipts](../../../../scenarios/gameplay-rules/factory-20261127/review/shared-systems-audit/qualification-release-06.json) for the exact retail and packaged cases.

## Build and verify

Run `Package.ps1` from this directory on the Nitro to rebuild the Windows distribution using its UE 5.9 installation. The build cooks the project map, material assets and archived data into the distribution. The verification scripts require a new output directory for each trial.

| Script in Tools | Evidence it produces |
| --- | --- |
| verify_package.py and offline_appcontainer.py | Relocation, two independent profiles, cross-process saves and network-isolated runtime checks |
| verify_walkthrough.py | Keyboard-driven navigation in two connected interior pairs, archived ground contact, XTEL comparisons and character progression checks |
| verify_world_state.py | Placed-reference identity, inherited ownership and persistence across travel and a new process |
| verify_landscape_run.py | A real player crossing a streamed tile boundary, source-height comparisons and fresh-process reload |
| verify_playable.py | Rendered HUD and keyboard menu, museum branches, portal destinations and the three original collision holds |
| verify_quest_journal.py | The exact remaster English journal, completion flag and done bits for two retail saves |
| verify_packaged_census.py | Per-reference runtime mesh, collision and material coverage in the four walked interiors |

Run `python -B Tools/verify_release.py ..\Packaged\Windows <new-output-directory>` for a full release comparison. Run `python -B Tools/verify_checkpoint.py` to recheck the published local checkpoint against the current distribution. For a later build, supply its receipt directory with `--release` and its packaging log with `--build-log`.

The collision suite reports a failing exit code while any of the three holds misses its endpoint or either signed sideways-speed gate. See the [world acceptance matrix](Tools/WORLD-ACCEPTANCE.md) and [package acceptance matrix](Tools/ACCEPTANCE.md) for the scope of each suite.


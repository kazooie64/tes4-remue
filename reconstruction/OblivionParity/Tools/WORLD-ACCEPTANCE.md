# World and content integration, Steam build 19115871

This is the implementation suite for the scorecard's existing 12-point world and content group. A source readback alone cannot close this group. Review the package with all of the following together.

| Representative case | Required observation |
| --- | --- |
| Stream content | The native game loads archived room geometry and placed content for Adrian's house, plus an independently selected connected pair of non-Adrian cells. Choose the pair from the previously pinned Battlehorn, Cheydinhal, Bruma or Anvil controls. Identify authored render and collision separately, the fraction of placements rendered, and every proxy in the held-out pair. An isolated inspection plane fails. |
| Navigate through authored geometry | Ground a live player capsule on the authored floor in each cell of the pair. Reach and activate the sourced door through the normal movement and interaction systems. Verify both destinations and XTEL pose (0.1 cm, 0.01°). Render the room before and after. Teleporting the observer directly to a test target can test the door handler only. |
| Resolve context and changes | Observe a placed object's sourced identity and ownership, take one unique reference, leave and reenter. The object must stay removed, the new cell and reference must survive a separate-process load, and another same-base reference must keep its own identity. |
| Independent source controls | Compare eight held-out portal directions from four geographic areas to independent raw plugin reads. Validate source asset digests and transforms, at least one independently recognizable material or texture in an additional area, and verify the installed distribution can read its content from a relocated package. |

The portal atlas is a subset. Locked, script-dependent and conditionally enabled doors have explicit exclusions. A world-integration decision does not establish full-game environment art, lighting, freely traversable exteriors, NPC behavior or the outstanding 0.1 cm house collision replay. Preserve separate evidence for each. No partial points are assigned from a door count.


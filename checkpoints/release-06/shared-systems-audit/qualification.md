# Shared systems and save state

The original scorecard allocated 12 implementation points to this group and left the representative scenarios to the project lead. This November 29 qualification uses the existing item, character, quest, actor and training scenarios. Scoring awaits one integrated Windows release and a two-slot cross-system run. The original point allocation and completed world and offline-install milestones stay as recorded.

| Shared system | Required observation in the review build |
| --- | --- |
| Player, scene and item identity | Walk, aim, use an owned or unowned placed item, change cells and return. Verify unique reference, owner, inventory and removed placement. Check a second object of the same base type independently. |
| Character progression and economy | Complete a normal trainer interaction, pay the observed price, gain a rank and account for its XP. Use a sourced bed and allocate the available level-up points. Verify gold, lessons, rank, XP, eight attributes and remaining eligibility against retail. |
| Placed actor and quest state | Exercise the existing sourced actor and SE38 cases. Read back the actual named actor and the complete journal before and after restoration. Test an absent or incorrect actor identity as a negative control. |
| Cross-system persistence | Save two distinguishable states by normal game handlers. In a fresh process use the title menu to load each slot. Read the selected cell, player pose, inventory, progression, actor and quest state from the live game and compare with the state saved in that slot. Test a mutation in the first loaded state before choosing the other slot. |
| Compatibility and failure | Exercise an earlier slot, cancelled inputs, inadequate gold, and corrupt or interrupted slot writes. Verify with the existing tests that the last usable slot survives and an invalid slot cannot replace current state. |

Use the tolerances already registered for each domain. Compare IDs, counts, booleans, journal order, integer attributes and integer currency exactly. Compare the recovered serialized XP as float32 and the restored candidate transform with the existing save tolerances. An initial snapshot may reproduce a measured retail starting state. Every subsequent mutation used to earn this milestone must enter through an ordinary gameplay action. The publisher's file count, an archived function, or a passed room-geometry test cannot establish this milestone.

Record the integrated package digest, retail comparison receipts, the inputs and per-slot results. Independently rerun them before changing the score. Keep individual passes visible if another system still fails.

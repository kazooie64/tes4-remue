# Exact no-spend postlesson → sleep comparison

2026-11-29. Sol independent retail capture. Installed stock build 19115871, Steam 2623190, Shipping SHA b7be7e6ebe9424f6fdf274f5e7a59372de103e043ab5b66c60e021c0c89df457. Actual disposable PID78156/Session1 command line is pinned in process.json. No candidate was launched.

Loaded the protected exact Sol8PostLesson29 title slot (SHA 1d92fc0757b3dea702ccfd8616ea282f2113cd96b70ea343d4d32ba45c6eeff8). Live player.GetItemCount 0000000F returned 3.00. Only location staging was `coc ICWaterfrontAbandonedShack`; made SolSleepGoldBefore29 before sleeping. No barter, purchase, inventory grant, rank/XP/attribute setter, or other economy action occurred.

Disclosed console dispatch `"000370ED".Activate player` opened the ordinary bed UI. Selected default 1 Hour (Loredas 10:23am, 1st Hearthfire 3E433). Ordinary level allocation opened: level2, twelve virtues. Clicked Strength four times (55→59), Intelligence four times (40→44), Endurance four times (55→59). Confirmed with zero virtues left. Other attributes remained Willpower40, Agility30, Speed30, Personality50, Luck50. Saved SolSleepGoldAfter29; actual console Game Saved and post-sleep GetItemCount=3.00 observed and pinned. This is a new exact no-spend comparison, separate from historical Sol8SleepLevel2_29 which had intermediate purchases and gold0.

| State | Pin | SHA256 |
|---|---|---|
| Exact postlesson source | pre-save-pin.json / saves | 1d92fc0757b3dea702ccfd8616ea282f2113cd96b70ea343d4d32ba45c6eeff8 |
| Same-room before sleep | staged-before-pin.json / saves | 60734e4cd10c3f6ed60e4a6ecb286ee19dd082f602cc6434cba7a00cae957a10 |
| After sleep and allocation | post-save-pin.json / saves | cd23829c2604e151d4ad10c6de3cd02ec2449a8bfe345255235f7b5d0bd73da3 |

Frame originals copied under frames with original Steam filenames: 065128 selected title source; 065219 starting gold; 065318 ordinary sleep menu; 065410 allocation; 065657 saved after + gold3 console. Filename clock is local EST; file UTC pins are in manifest. Independent typed save decoding is owned by lead. Lesson counter was not reopened after level-up and existing typed reader does not decode it; do not claim this run observes reset to0. No new cold reload was required by this bounded replacement pair and none is claimed.

## Preservation and launch incident

An initial mistaken registered Steam shortcut launched PID92140 without the disposable suffix. It was caught at loading art before any character load and closed normally with AltF4. There were no display flags and no settings UI interaction. Comparison to the prior Orange handback then found seven original-file differences: eight resolution keys in GameUserSettings.ini and six absent CrashReportClient INIs (unisolated-launch-differences.json). All original .sav hashes remained unchanged. There was no immediately prelaunch current-owner hash, so the wrong launch is temporally associated with the discrepancy but is not independently proved its sole cause. Windows monitor settings were not changed. Current owner settings are preserved as owner-GameUserSettings-current.ini; no original restoration was performed.

Corrected disposable PID78156 closed normally via AltF4. handback.json verifies all77 current-original entries unchanged during the corrected session, retains the7 historical differences explicitly, restores only the disposable Save_Settings.sav/Input.ini/EnhancedInput.ini to this run's before copies, and verifies protected collision-start and historical level2 hashes. No stock process remained. This receipt awards no score.

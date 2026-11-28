# TODO.md

Numbered work list. Finished and committed items move to DONE. The agent adds tests but does
not compile or run them. Add a **MANUAL** line only when a change comes with new coded tests
for the user to build and run (simple changes need none); one test run resolves every manual
line waiting for it, and the agent then removes them.

## TODO

1. Playtest the real client and work off the user's notes.
1.1 Full single-player game: UI, rules, town and battle screens.
1.2 Two-client network game: connect, disconnect, reconnect and take seats back.
1.3 Write down each problem (what, where, expected) before fixing it.
2. Balance leftovers.
2.1 Buff Sylvan (weakest, ~20% wins).
2.2 Nerf Tidefolk (strong over 3 weeks).
2.3 Re-check with `kot_balance weeks` (budgets 4000/6000/9000 gold, 1-4 weeks).
3. Real art in the 2.5D style (replace the code-drawn pictures file by file).
3.1 Units, heroes and portraits.
3.2 Towns, buildings, mines and map objects.
3.3 Terrain, coasts, decorations, trees/hills/peaks.
3.4 UI buttons, cursors, spell and artifact icons.
4. Playing over the internet.
4.1 Document and test a remote server setup (port, TLS, allowed tokens).
4.2 Make connect and reconnect robust on slow or flaky links.
5. Better battle AI.
5.1 Measure the current battle AI with `kot_aiplay` and `kot_balance` duels.
5.2 Improve target choice, spell use and retreat/surrender decisions.
6. Object memory after a reconnect.
6.1 Keep remembered towns, mines, dwellings and treasures on the server.
6.2 Send them back in the view after a reconnect.
91. At the start of turn 22 a hero walked onto an enemy-owned mine, but the mine was
    not taken over. She actually stopped one tile short: an unseen enemy came into sight
    and the move ended there, so there was no arrival to capture on. Keep that rule,
    but show a clear on-screen note when a move stops before its destination.

91.1 **MANUAL**: run `make test`; client tests cover the wording of the stop note.
    On screen, move towards a mine with an unseen enemy nearby and check the note says
    the move stopped and that Enter continues the kept route.

90. The town build list's upgrade text was too wordy: it repeated the old dwelling's
    attack/defense/HP and always printed the weekly growth, even when an upgrade creates
    units at the same rate. Say only what the upgrade recruits; add "(+N extra/w)" only
    when the rate actually changes.

90.1 **MANUAL**: run `make test`; client tests cover the shorter upgrade text and the
    changed-rate suffix. Then check the town build list on screen.

89. In the last battle a single attack looked wrong: the attacker and its target kept
    lunging toward each other and back, several hexes apart. Replies that arrive mid-swing
    (an empty batch, a round marker, the next action) restarted the effect, auto-play sent
    its next command before the last blow finished, and a stack that had just moved into
    melee lunged from its old hex across the field. Cap the lunge, keep effects in order,
    and let auto-play wait for the animation.

89.1 **MANUAL**: run `make test`; client tests cover extra event batches not restarting a
    blow, a bounded lunge and auto-play waiting for the animation. Then watch a battle on
    screen, including the final blow with auto-play on, and confirm each attack lunges once
    over a short distance.

88. The embedded campaign browser stretched the Campaign column to fill the table, leaving the
    description panel cramped. Size every column to its text plus a small margin, cap the table's
    width to those columns, and give the details panel the rest of the space.

88.1 **MANUAL**: run `make test`; client tests cover content-width campaign columns and a bounded
    table width. Then check on screen that the campaign name column no longer eats the window and
    the full description is easy to read.


## TBD

1. If the 512 px art masters stutter on first show: smaller copies or load them in the
background (needs playtesting).
2. Whether a QGraphicsView comparison is still needed for map drawing (only if it comes up).
3. Exact balance numbers for Sylvan and Tidefolk (wait for `kot_balance weeks`).
4. How players share a server address and token outside the game (copy/paste now; maybe a
file or link later).
6. In battles it is hard to se which side is which. Units should face towards the enemy side (so they attack backwards). i guess that needs a lot of redrawing units and then mirrror them?
7. A town held by both a visiting hero and a garrison is fought as two battles in a row. The
   result dialogs look like one fight continuing; say which defender was beaten and that another
   remains.

## DONE

36. The "All town" is not needed when you only have one town, or the current city is the only one not having that building.
37. No upper limit on level on heros.
38. CTRL+s for save, +l for load.
39. After a battle the hero Level-up dialog appears before the battle result (losses), and the battle map is still active behind them. Show the result first, on the map, then the level-up.
40. In battle map, the hero spells should be short-cut S, the unit spells: X
41. The spells should be displayd on something that looks like a book, and there should be an illustration of the spell (saved as png in some art data directory so it can be replaced).
42. On first opening the spell book in a fresh battle, only the top few percent of the first spell's illustration is visible (the book window itself is normal sized).
43. Add a playable necromancer race (`necroman`): race data, hero class(es), hero templates, units with upgrades, dwellings and starting army.
44. Add a playable giants race: race data, hero class(es), hero templates, units with upgrades, dwellings and starting army.
45. Add a playable halflings race: race data, hero class(es), hero templates, units with upgrades, dwellings and starting army.
46. Add more buildings and upgrade chains, including the metals idea from TBD 5.
47. Make the graphics more advanced: richer generated art for the new content and improved detail/effects where practical.
48. Custom-art overlay: a `data/custom_art` folder with the same file names as `data/art`, checked first by the client, so `kot_artexport` can be rerun any time without destroying hand-made pictures.
49. Have plain `make` regenerate `data/art` when content or the drawings change (safe now that custom art lives in its own folder), without redoing it on every build.
50. Add the one-eyed, one-horned, flying purple people eater: a non-recruitable neutral monster with its own art, plus a "slay the monster" victory goal that generated scenarios/campaigns can use.
51. Allow campaigns of up to 20 scenarios, and add more generated goals: rotating bosses for slay goals, finding a particular artifact, and exploring the map.
52. Ship the fixed `intrinsic-1` five-chapter benchmark campaign and five built-in goal scenarios, expose campaign/goal generation in `kot_mapgen`, and add an all-AI `kot_aiplay --campaign` difficulty report.
53. Make campaigns a solo mode for one human: the setup lobby offers campaign (random or
    shipped) or map (random or pre-built), and the server fills every other seat with AI for
    the current chapter. Choosing a campaign hides all other setup options.
54. In-game menu: allow abandoning the current game with no save, resetting the lobby and
    returning to setup; add an option to show the current scenario goal again; and do not
    report taking an unowned/neutral mine ("You took a mine from somebody.").
55. For slay-goal scenarios and campaigns, slaying the purple monster is the only win
    condition; remove the "defeat everyone" conquest fallback.
56. Animate other players' (AI/enemy) moves with a configurable speed from slow to immediate
    (instant location change, no animation), so their direction is visible.
57. Sort the resource bar so gold is first, then the cheaper resources up to the rarer ones.
58. `make test` prints the current git commit and, when the working tree is dirty, a hash of
    its changes, so a test report says exactly what was rebuilt and run.
59. Fix the Solo Play chooser: it showed literal `<b>Play...` markup and the light-blue card
    colours clashed with the game's dark brown/gold look.
60. Campaign carry-over: keep only a hero's name, class and level between chapters - no army,
    spells, artefacts, traits or experience (an army can be grown without risk otherwise).
    Add a configurable maximum level for carried heroes; 0 means no limit.
61. Re-run the intrinsic-1 all-AI benchmark after item 60: `./run-intrinsic-1-benchmark.sh`
    (200 runs, seed 1, simple profile). The report goes to stdout; nothing tracked needs updating.
62. An artifact that was a chapter's goal (FindArtifact) stays with the carried hero in later
    chapters. Other loot still does not carry over.
63. Generic campaign Legacy plumbing: a per-campaign storyline (intro, per-chapter text,
    epilogue) plus persistent threads — spells learned, monuments raised, best-day records.
    Carry the state in progress, apply/award it at chapter boundaries, and show the story in-game.
64. Ship the Codex campaign: a spell-research storyline where each won chapter teaches the
    carried hero a page/spell that lasts into later chapters.
65. Switching from scenario to campaign in game setup is slow: hide the other setup
    controls immediately instead of waiting for the server round trip.
66. Loading a saved game failed with "explored: '<team>' is not a team in this game":
    starting a scenario kept fog memory for its original teams after remapping them.
67. Enemy heroes should move to attack you when you come into their zone of control, even
    when your army is stronger; standing close outside the zone still leaves them idle.
68. Balance: in the Codex ch1 autosaves the AI took all three gold mines (1000 gold/day
    each) and out-earned the player 7:1 by day 16. Cut gold mine income so losing the mine
    race is not an instant loss, and extend the town hall upgrade chain with gold-producing
    buildings so developing towns is the main way to grow an economy.
69. Capitals should earn extra gold. Give each player's first town a Palace: a grant-only
    building with an income effect, so the bonus shows up in the town screen and is earned
    by whoever holds the capital, not bought in ordinary towns.
70. `run-intrinsic-1-benchmark.sh` reused an old `build-play/bin/kot_aiplay` when that binary
    existed, so the benchmark rejected new content fields. Always refresh `make play` first.
71. Add `playtest.sh`: build the play variant, run the client with a timestamped log, and start
    its local server with 100 autosaves so a whole campaign can be inspected afterwards.
72. The town dialog's "Buy all units here" always said "(trading spare resources if needed)".
    Only show that extra text when the units actually cost more of something than we have.
73. When weak monsters offered to join, the hero could stop on the target tile, but the move
    skipped the arrival actions: a gold mine or artifact under him was not taken. Run the same
    capture/pickup as an ordinary arrival when the join offer ends on the target.
74. Units sent from map dwellings arrived in a town as their base type even when that town had
    built the upgraded dwelling for the chain. Store them as the best upgrade the town can
    recruit at that moment; never downgrade a creature that is already further along.
75. A spellcasting stack should be able to cast once per round for as long as its own spell
    points last, and never twice in the same round (even with a morale extra action). The hero's
    one spell per round is separate and still works alongside any stack cast.
76. A hostile hero that moved through unexplored land simply appeared at its new tile: no walk,
    no camera movement. Show him walking in from the last tile the player saw, at the
    "Other heroes move" speed, and follow him on the map while he walks. Instant stays instant.
77. When another player was eliminated, only the log and the kingdoms panel said so. Show a dialog
    naming the player who just went out; your own elimination keeps its existing dialog and the
    end screen is unchanged.
78. Winning a campaign chapter only said to choose the campaign in the lobby again. Put a
    "Continue to chapter N" button on the victory screen: the host starts the next chapter for
    everyone straight away, with no trip through the lobby.
79. Battle animations got out of sync: a stack was taken off the board and only then showed the
    arrow (or other hit effect) striking it. Keep the impact and the removal in one ordered
    sequence so the hit lands while the stack is still visible.
80. Winning the final battle swallowed the hero's level-up: the game ended before the upgrade could
    be picked. Let the last level-up be chosen (or applied) before the victory screen so the carried
    hero reaches the next chapter at the right level.
81. A carried hero changed the race of his units between chapters, which broke the story. Keep his
    race, class and level, but convert the next chapter's starting army into his race at the same
    tier (the choice made in playtesting), so he leads his own people without a snowballing army.
82. Dialogs with a single OK button only closed by clicking it. Let Esc, Enter and Space accept them
    too, without changing dialogs that offer a real choice.
83. There is Save game in the in-game Game menu but no Load game: loading a saved game meant leaving
    to the lobby first. Add Load game (Ctrl+L) beside Save in that menu so a save can be opened
    straight from the map or end screen.
84. The "A new week" event stopped the game until its OK button was pressed. Make it a quick
    non-blocking splash/banner (keeping the bell and the log entry) so play is not interrupted.
85. Selecting Codex always resumed its saved progress, so a new game opened at chapter 2. Make the
    solo setup a two-step choice: confirm Map or Campaign with Next and go Back, then show a full
    campaign browser with descriptions, chapter counts and average map size, sortable by name,
    chapters or size and filterable by text. Offer Start from beginning (clear progress) and
    Continue from last saved (the existing Load game dialog).
86. Solo setup still needed a Next click after choosing Map or Campaign, Continue from last saved was
    offered even with no loadable game, and the campaign browser put long descriptions in the list.
    Open the chosen setup directly, show Continue only when a save can actually be loaded, and make
    the browser a table with the full description in a separate panel.
87. Choosing Campaign still opened a separate browser window, while Map settings live in the setup
    window. Embed the campaign browser in that same window: the Map/Campaign cards switch pages,
    hiding the scenario controls when Campaign is active and vice versa. Keep the searchable table,
    separate details panel and save-aware Continue button.

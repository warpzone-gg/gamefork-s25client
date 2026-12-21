# AI arena (ROADMAP M8)

`tools/ai/arena.py` plays AI A against AI B on every map of `DATA/MAPS3` and `DATA/MAPS4` of the original game
(30 maps), with both start positions swapped and fixed seeds, headless through `ai-battle`, in parallel, and writes
one markdown table. A game is won by defeating the other player; otherwise the larger country (land area) wins at
the time limit (default 300000 GF, about 4 hours of game time), within 2% it is a draw. The summary line has a
two-sided sign test (draws ignored), so "clearly better" means a small p, not a good feeling.

    RTTR_GAME_DIR=/path/to/S2 tools/ai/arena.py --a aijh:strong --b aijh:hard --seeds 1,2 --out doc/ai/arena/x.md

`ai-battle --ai aijh:<easy|medium|hard|strong>` picks the level (plain `aijh` stays Hard), and every run ends with
machine-readable `Result:` lines. 120 games (seeds 1,2) take about 6–10 minutes on 12 cores.

Results are kept in `doc/ai/arena/`, so every later change is compared to the same baseline.

## Findings (2026-11-03)

- **Position beats level.** Many maps are lopsided (e.g. AKARTE14: start position 0 wins almost every game).
  That is why every pairing plays both positions; single games say nothing.
- **Hard is barely better than Medium**: 32:28 over 60 games (p = 0.7).
- **Attack tactics do not decide games.** Strong-only experiments against Hard, 120 games each:
  best-ratio target with margin 1.2 / 1.5 / 2.0: 50% / 52% / 56%; up to 3 or 10 attacks at once: 50%;
  defenders setting 5: 49%; planning twice as often: 49%; more armories and breweries: 42% (worse).
- **Training at the front decides games.** Hard trains soldiers with gold in a single "upgrade" building and keeps
  coins away from all others. Letting the front-line buildings take coins as well, so the soldiers who actually
  fight get promoted: **86 : 34 (72%), p = 2·10⁻⁶** (seeds 1,2). With an attack margin of 2: 87 : 32 (73%).
  Sending more armories/breweries on top made it worse (59%).
- **Final, on seeds the tuning never saw (3,4,5, 180 games):** Strong vs Hard **123 : 57 (68%), p = 10⁻⁶**;
  Strong won 84 games by defeating Hard, Hard 37. Table: [arena/strong-vs-hard.md](arena/strong-vs-hard.md).
  (Ranking guarded headquarters first instead of last: 124 : 56, the same.)

## The Strong level

`AI::Level::Strong` is Hard plus:

1. front-line military buildings (frontier distance "near") accept coins, besides the upgrade building;
2. attacks go to the reachable military building where our attackers outnumber its troops most (hit points, at
   least 2:1); undefended headquarters/harbors first, guarded ones only when nothing else qualifies.

Added after Hard in the enum, so saves and replays with the old levels load unchanged (older builds cannot read a
save with a Strong player). Lobby: Opponents "Computer (strong)", classic lobby cycles easy → medium → hard →
strong; map scripts use `SetAI(4)`. `AI::strongInLobby` switches the lobby entry off for a future level that is
still being tuned.

## Next (ROADMAP M8)

- More training: mid-distance buildings, more mints/gold mines for Strong, coins priority.
- Settings matrix (addons, nations, start goods) in the arena, then weaknesses one per step (doc/ai/Goals.md).

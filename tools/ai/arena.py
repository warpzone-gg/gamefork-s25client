#!/usr/bin/env python3
"""AI arena (ROADMAP M8 step 0): AI A against AI B on many maps, both start positions, fixed seeds, in parallel.

Each game is one headless ai-battle run. A game is won by defeating the other player, otherwise on points at the
time limit: the larger country (land area) wins; within 2% it is a draw. Writes one markdown table.

Example:
  tools/ai/arena.py --a aijh:strong --b aijh:hard --out doc/ai/arena/strong-vs-hard.md
Needs RTTR_GAME_DIR (original S2 folder) or --game-dir, and a built ai-battle (default build/release-linux).
"""
import argparse
import concurrent.futures as cf
import math
import os
import re
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RESULT = re.compile(r"Result: (.*)")


def parse_kv(text):
    return dict(part.split("=", 1) for part in text.split())


def run_game(binary, game_dir, map_path, ai_first, ai_second, seed, max_gf, timeout):
    cmd = [str(binary), "--map", str(map_path), "--ai", ai_first, "--ai", ai_second, "--random_init", str(seed),
           "--random_ai_init", str(seed), "--maxGF", str(max_gf), "--objective", "domination"]
    env = dict(os.environ, RTTR_GAME_DIR=str(game_dir), USER=os.environ.get("USER") or "arena")
    start = time.time()
    try:
        proc = subprocess.run(cmd, capture_output=True, env=env, timeout=timeout)
    except subprocess.TimeoutExpired:
        return {"error": "timeout", "secs": time.time() - start}
    out = proc.stdout.decode("utf-8", "replace")
    lines = [parse_kv(m.group(1)) for m in RESULT.finditer(out)]
    if proc.returncode != 0 or len(lines) < 3:
        tail = (out + proc.stderr.decode("utf-8", "replace")).strip().splitlines()[-1:] or ["?"]
        return {"error": f"exit {proc.returncode}: {tail[0][:80]}", "secs": time.time() - start}
    game = lines[0]
    players = lines[1:3]
    return {"gf": int(game["gf"]), "finished": game["finished"] == "1", "players": players,
            "secs": time.time() - start}


def judge(res, a_pos):
    """'A', 'B' or 'draw' and how ('defeat' or 'points')."""
    a, b = res["players"][a_pos], res["players"][1 - a_pos]
    if a["defeated"] != b["defeated"]:
        return ("A" if b["defeated"] == "1" else "B"), "defeat"
    ca, cb = int(a["country"]), int(b["country"])
    if abs(ca - cb) <= 0.02 * max(ca, cb, 1):
        return "draw", "points"
    return ("A" if ca > cb else "B"), "points"


def sign_test_p(wins, losses):
    """Two-sided binomial sign test (draws ignored)."""
    n = wins + losses
    if n == 0:
        return 1.0
    k = max(wins, losses)
    p = sum(math.comb(n, i) for i in range(k, n + 1)) / 2 ** n
    return min(1.0, 2 * p)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--a", required=True, help="AI A, e.g. aijh:strong")
    ap.add_argument("--b", required=True, help="AI B, e.g. aijh:hard")
    ap.add_argument("--game-dir", default=os.environ.get("RTTR_GAME_DIR", "S2"))
    ap.add_argument("--maps", nargs="*", help="WLD files (default: DATA/MAPS3 and DATA/MAPS4 of the game dir)")
    ap.add_argument("--seeds", default="1", help="comma separated, e.g. 1,2,3")
    ap.add_argument("--max-gf", type=int, default=300000, help="time limit in game frames (300000 = ~4h game time)")
    ap.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) - 1))
    ap.add_argument("--binary", default=str(ROOT / "build/release-linux/bin/ai-battle"))
    ap.add_argument("--timeout", type=int, default=1800, help="seconds per game")
    ap.add_argument("--out", help="write the markdown table here too")
    args = ap.parse_args()

    game_dir = Path(args.game_dir)
    maps = [Path(m) for m in args.maps] if args.maps else sorted(
        list((game_dir / "DATA/MAPS3").glob("*.WLD")) + list((game_dir / "DATA/MAPS4").glob("*.WLD")))
    seeds = [int(s) for s in args.seeds.split(",")]
    games = [(m, seed, a_pos) for m in maps for seed in seeds for a_pos in (0, 1)]

    results = {}
    with cf.ThreadPoolExecutor(max_workers=args.jobs) as pool:
        futures = {}
        for g in games:
            m, seed, a_pos = g
            first, second = (args.a, args.b) if a_pos == 0 else (args.b, args.a)
            futures[pool.submit(run_game, args.binary, game_dir, m, first, second, seed, args.max_gf,
                                args.timeout)] = g
        for i, fut in enumerate(cf.as_completed(futures), 1):
            results[futures[fut]] = fut.result()
            print(f"\r{i}/{len(games)} games", end="", file=sys.stderr, flush=True)
    print(file=sys.stderr)

    rows = []
    tally = {"A": 0, "B": 0, "draw": 0, "error": 0}
    by_defeat = {"A": 0, "B": 0}
    for g in games:
        m, seed, a_pos = g
        res = results[g]
        if "error" in res:
            tally["error"] += 1
            rows.append(f"| {m.stem} | {seed} | {a_pos} | error | {res['error']} | | | |")
            continue
        winner, how = judge(res, a_pos)
        tally[winner] += 1
        if how == "defeat":
            by_defeat[winner] += 1
        a, b = res["players"][a_pos], res["players"][1 - a_pos]
        rows.append(f"| {m.stem} | {seed} | {a_pos} | {winner} | {how} | {res['gf']} | "
                    f"{a['country']} / {b['country']} | {a['military']} / {b['military']} |")

    p = sign_test_p(tally["A"], tally["B"])
    decided = tally["A"] + tally["B"] + tally["draw"]
    share = (tally["A"] + 0.5 * tally["draw"]) / decided if decided else 0.0
    text = [f"# Arena: {args.a} (A) vs {args.b} (B)", "",
            f"{len(maps)} maps, seeds {args.seeds}, both start positions, time limit {args.max_gf} GF, "
            f"objective domination. Won by defeat, else larger country (draw within 2%).", "",
            f"**A {tally['A']} : B {tally['B']}, draws {tally['draw']}, errors {tally['error']}** — "
            f"A scores {share:.0%} (draw = half); by defeat A {by_defeat['A']} / B {by_defeat['B']}; "
            f"sign test p = {p:.3g}", "",
            "| map | seed | A at | winner | how | GF | country A / B | military A / B |",
            "|---|---|---|---|---|---|---|---|", *rows, ""]
    out = "\n".join(text)
    print(out)
    if args.out:
        Path(args.out).parent.mkdir(parents=True, exist_ok=True)
        Path(args.out).write_text(out)
    return 0 if tally["error"] == 0 else 1


if __name__ == "__main__":
    sys.exit(main())

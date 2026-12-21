#!/usr/bin/env python3
"""Read-only entry audit. Inputs: state JSON, event JSONL, C feature CSV, output JSON.

Feature reconstruction uses audit_entry_features.c. Selection diagnostics retain
historical trades; they do not simulate replacement orders or a different portfolio.
The final 40% of elapsed post-upgrade time is a chronological diagnostic holdout.
"""
import bisect
import collections
import csv
import datetime
import json
import statistics
import sys


def aggregate(rows):
    if not rows:
        return {"n": 0, "mean_net_bps": None}
    bps = [x["bps"] for x in rows]
    wins = sum(x["net"] > 0 for x in rows)
    positives = sum(max(0, x["net"]) for x in rows)
    negatives = -sum(min(0, x["net"]) for x in rows)
    return {
        "n": len(rows), "wins": wins, "win_rate": wins / len(rows),
        "net": sum(x["net"] for x in rows),
        "gross": sum(x["gross"] for x in rows),
        "fees": sum(x["fees"] for x in rows),
        "funding": sum(x["funding"] for x in rows),
        "mean_net_bps": statistics.mean(bps),
        "median_net_bps": statistics.median(bps),
        "mean_gross_bps": statistics.mean(x["gross"] / x["notional"] * 10000 for x in rows),
        "hold_seconds": statistics.mean(x["hold_s"] for x in rows),
        "profit_factor": positives / negatives if negatives else None,
    }


def main():
    if len(sys.argv) != 5:
        raise SystemExit("Usage: analyze_profitability.py state.json events.jsonl features.csv output.json")
    state = json.load(open(sys.argv[1]))
    cutoff, upgrade = int(state["now_ms"]), int(state["research_started_ms"])
    split = int(upgrade + .6 * (cutoff - upgrade))
    groups = collections.defaultdict(list)
    with open(sys.argv[3]) as f:
        for r in csv.DictReader(f):
            q = {k: float(v) for k, v in r.items() if k != "symbol"}
            q["at_ms"] = int(q["at_ms"])
            q["mid"] = (q["bid"] + q["ask"]) / 2
            groups[r["symbol"]].append(q)
    times = {}
    for symbol, quotes in groups.items():
        times[symbol] = [q["at_ms"] for q in quotes]
        high, low = collections.deque(), collections.deque()
        for q in quotes:
            t, p = q["at_ms"], q["mid"]
            while high and high[0][0] < t - 300000:
                high.popleft()
            while low and low[0][0] < t - 300000:
                low.popleft()
            while high and high[-1][1] <= p:
                high.pop()
            while low and low[-1][1] >= p:
                low.pop()
            high.append((t, p))
            low.append((t, p))
            q["range5m"] = (high[0][1] / low[0][1] - 1) * 10000 if t - quotes[0]["at_ms"] >= 300000 else 0

    def quote_before(symbol, at):
        i = bisect.bisect_right(times[symbol], at) - 1
        if i < 0 or at - times[symbol][i] > 2000:
            return None
        return groups[symbol][i]

    events = [json.loads(line)["payload"] for line in open(sys.argv[2])]
    events = [e for e in events if e["at_ms"] <= cutoff]
    opened, intents, trades = {}, {}, []
    unmatched = 0
    for e in events:
        key = (e["agent"], e["symbol"], e["lane"])
        if e["kind"] == "intent":
            intents[key] = e
        elif e["kind"] == "entry":
            opened[key] = (e, intents.get(key))
        elif e["kind"] == "exit":
            if key not in opened:
                unmatched += 1
                continue
            entry, intent = opened.pop(key)
            notional = entry["price"] * entry["qty"]
            gross = (e["price"] - entry["price"]) * entry["side"] * entry["qty"]
            fees = entry["fee"] + e["fee"]
            t = dict(e, entry=entry, intent=intent, notional=notional, gross=gross,
                     fees=fees, funding=gross - fees - e["net"], bps=e["net"] / notional * 10000,
                     hold_s=(e["at_ms"] - entry["at_ms"]) / 1000,
                     new=entry.get("policy_version", 0) > 0,
                     period="train" if e["at_ms"] < split else
                            "holdout" if entry["at_ms"] >= split else "boundary")
            q = quote_before(e["symbol"], intent["at_ms"]) if intent else None
            if q and e["agent"] != "AI policy pilot":
                a = ["Impulse rider", "Liquidity absorption", "Elastic reversion"].index(e["agent"])
                t["features"] = dict(q, signal=q[f"s{a}"],
                                     flow_aligned=q["flow"] * entry["side"],
                                     pressure_aligned=q["pressure"] * entry["side"],
                                     cost=intent.get("estimated_cost_bps", 12 + (q["ask"]-q["bid"])/q["mid"]*10000))
            q0, q1 = quote_before(e["symbol"], entry["at_ms"]), quote_before(e["symbol"], e["at_ms"])
            if q0 and q1:
                t["mid_move_bps"] = entry["side"] * (q1["mid"] / q0["mid"] - 1) * 10000
            lo = bisect.bisect_left(times[e["symbol"]], entry["at_ms"])
            hi = bisect.bisect_right(times[e["symbol"]], e["at_ms"])
            marks = []
            for p in groups[e["symbol"]][lo:hi]:
                px = (p["bid"] if entry["side"] > 0 else p["ask"]) * (1 - entry["side"] * .0001)
                # Default costs, same fee/slippage as this captured session; funding floor 1 bp/hour.
                net = entry["side"] * (px-entry["price"]) / entry["price"] * 10000
                net -= 5 + 5 * px/entry["price"] + (p["at_ms"]-entry["at_ms"])/3600000
                marks.append(net)
            if marks:
                t["max_net_excursion_bps"] = max(marks)
                t["min_net_excursion_bps"] = min(marks)
            trades.append(t)

    champion = [t for t in trades if t["new"] and t["lane"] == 0]
    shadows = [t for t in trades if t["new"] and t["lane"] == 1 and "features" in t]
    assert len(champion) == sum(a["lanes"][0]["closed"] for a in state["agents"]) - len([t for t in trades if not t["new"] and t["lane"] == 0])
    assert abs(sum(t["net"] for t in trades if t["lane"] == 0) - sum(a["lanes"][0]["net"] for a in state["agents"])) < 1e-7
    rules = {
        "all": lambda f: True,
        "strength_ge_0.5": lambda f: abs(f["signal"]) >= .5,
        "strength_ge_0.7": lambda f: abs(f["signal"]) >= .7,
        "strength_ge_0.85": lambda f: abs(f["signal"]) >= .85,
        "flow_aligned_ge_0.2": lambda f: f["flow_aligned"] >= .2,
        "pressure_aligned_ge_0.3": lambda f: f["pressure_aligned"] >= .3,
        "five_min_range_ge_2x_cost": lambda f: f["range5m"] >= 2*f["cost"],
        "five_min_range_ge_3x_cost": lambda f: f["range5m"] >= 3*f["cost"],
        "strength_0.7_and_flow_0.2": lambda f: abs(f["signal"]) >= .7 and f["flow_aligned"] >= .2,
        "range_2x_and_flow_0.2": lambda f: f["range5m"] >= 2*f["cost"] and f["flow_aligned"] >= .2,
    }
    diagnostics = []
    selections = []
    for symbol in sorted(groups):
        ss = [t for t in shadows if t["symbol"] == symbol]
        for name, rule in rules.items():
            picked = [t for t in ss if rule(t["features"])]
            diagnostics.append(dict(symbol=symbol, rule=name,
                train=aggregate([t for t in picked if t["period"] == "train"]),
                holdout=aggregate([t for t in picked if t["period"] == "holdout"])))
        candidates = [d for d in diagnostics if d["symbol"] == symbol and d["train"]["n"] >= 30]
        best = max(candidates, key=lambda d:d["train"]["mean_net_bps"])
        selections.append(best)

    by_asset = {s: aggregate([t for t in champion if t["symbol"] == s]) for s in sorted(groups)}
    by_agent_asset = [dict(symbol=s,agent=a,result=aggregate([t for t in champion if t["symbol"]==s and t["agent"]==a]))
                      for s in sorted(groups) for a in ["Impulse rider","Liquidity absorption","Elastic reversion"]]
    by_exit = {reason:aggregate([t for t in champion if t["reason"]==reason]) for reason in sorted({t["reason"] for t in champion})}
    losers = [t for t in champion if t["net"] <= 0 and "max_net_excursion_bps" in t]
    signal_buckets = {}
    for low,high in [(0,.5),(.5,.7),(.7,.85),(.85,1.001)]:
        signal_buckets[f"{low}-{high}"] = aggregate([t for t in champion if "features" in t and low<=abs(t["features"]["signal"])<high])
    # Independent decision grids within each asset/agent/horizon: no overlapping
    # label intervals and no labels spanning the chronological split. These are
    # fixed-horizon markouts, not simulations of different stop/target policies.
    horizon_results = []
    for symbol, quotes in groups.items():
        ts = times[symbol]
        gaps = [0]
        for i in range(1, len(ts)):
            gaps.append(gaps[-1] + int(ts[i] - ts[i-1] > 5000))
        for horizon in [60000, 300000, 900000, 1800000]:
            samples = [[], [], []]
            for scheduled in range(upgrade, cutoff-horizon, horizon+5000):
                i = bisect.bisect_left(ts, scheduled)
                if i >= len(ts) or ts[i]-scheduled > 5000:
                    continue
                j = bisect.bisect_left(ts, ts[i]+75)
                k = bisect.bisect_left(ts, ts[i]+horizon)
                if k >= len(ts) or ts[k] > cutoff or ts[k]-(ts[i]+horizon)>5000 or gaps[k]!=gaps[i]:
                    continue
                if ts[i] < split <= ts[k]:
                    continue
                for agent in range(3):
                    signal = quotes[i][f"s{agent}"]
                    if abs(signal) < .26:
                        continue
                    side = 1 if signal > 0 else -1
                    entry = (quotes[j]["ask"] if side>0 else quotes[j]["bid"])*(1+side*.0001)
                    exit_price = (quotes[k]["bid"] if side>0 else quotes[k]["ask"])*(1-side*.0001)
                    gross = side*(exit_price-entry)/entry*10000
                    fees = 5+5*exit_price/entry
                    funding = (ts[k]-ts[j])/3600000
                    samples[agent].append(dict(net=gross-fees-funding,bps=gross-fees-funding,
                        gross=gross,fees=fees,funding=funding,notional=10000,
                        hold_s=(ts[k]-ts[j])/1000,period="train" if ts[k]<split else "holdout"))
            for agent in range(3):
                horizon_results.append(dict(symbol=symbol,agent=["Impulse rider","Liquidity absorption","Elastic reversion"][agent],
                    horizon_seconds=horizon//1000,
                    train=aggregate([x for x in samples[agent] if x["period"]=="train"]),
                    holdout=aggregate([x for x in samples[agent] if x["period"]=="holdout"])))
    result = {
        "cutoff_ms":cutoff,"upgrade_ms":upgrade,"split_ms":split,
        "cutoff_utc":datetime.datetime.fromtimestamp(cutoff/1000,datetime.timezone.utc).isoformat(),
        "champion":aggregate(champion),"by_asset":by_asset,"by_agent_asset":by_agent_asset,"by_exit":by_exit,
        "champion_mid_move_bps":statistics.mean(t["mid_move_bps"] for t in champion if "mid_move_bps" in t),
        "champion_signal_buckets":signal_buckets,
        "losers_with_excursion":len(losers),
        "losers_never_positive_after_costs":sum(t["max_net_excursion_bps"]<=0 for t in losers),
        "losers_ever_above_5_net_bps":sum(t["max_net_excursion_bps"]>5 for t in losers),
        "last_champion_entry_ms":max(t["entry"]["at_ms"] for t in champion),
        "new_champion_entry_feature_coverage":sum("features" in t for t in champion),
        "matched_trade_count":len(trades),"unmatched_exits":unmatched,
        "shadow_lane1_deterministic":aggregate(shadows),
        "shadow_lane1_boundary_trades_excluded":sum(t["period"]=="boundary" for t in shadows),
        "fixed_rule_diagnostics":diagnostics,"train_selected_rule_per_asset":selections,
        "horizon_markout_diagnostics":horizon_results,
        "limitations":["One captured session; no independent future validation.",
                        "Shadow trades overlap across agents and time; counts are not independent trials.",
                        "Entry-filter diagnostics omit replacement entries and portfolio interactions.",
                        "Maximum favorable excursion is hindsight, not an executable exit policy.",
                        "Reconstructed features reuse current deterministic code; capture/restart boundaries may differ."]
    }
    with open(sys.argv[4],"w") as f:
        json.dump(result,f,indent=2,allow_nan=False)
        f.write("\n")
    print(json.dumps({k:result[k] for k in ["champion","champion_mid_move_bps","losers_with_excursion","losers_never_positive_after_costs","losers_ever_above_5_net_bps","new_champion_entry_feature_coverage","train_selected_rule_per_asset"]},indent=2))


if __name__ == "__main__":
    main()

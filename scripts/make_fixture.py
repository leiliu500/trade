#!/usr/bin/env python3
"""Generate deliberately synthetic top-of-book data for correctness tests, never a profitability backtest."""
import argparse
import csv
import math
import sys

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--scenario', choices=['trend', 'flat', 'whipsaw'], default='trend')
p.add_argument('--seconds', type=int, default=360)
p.add_argument('--step-ms', type=int, default=100)
args = p.parse_args()
if args.seconds < 1 or not 1 <= args.step_ms <= 1000:
    p.error('positive seconds and step-ms between 1 and 1000 required')
writer = csv.writer(sys.stdout)
writer.writerow(['timestamp_ms', 'symbol', 'bid', 'ask', 'bid_qty', 'ask_qty', 'buy_volume', 'sell_volume'])
for ms in range(0, args.seconds * 1000, args.step_ms):
    t = ms / 1000
    phase = t % 180
    trend = phase if phase < 90 else 180 - phase
    for symbol, base in [('BTC/USD', 90000), ('ETH/USD', 3000)]:
        if args.scenario == 'trend':
            price = base * math.exp(.0014 * trend)
            up = phase < 90
        elif args.scenario == 'whipsaw':
            price = base * math.exp(.0005 * (t % 40) if t % 40 < 35 else 0)
            up = t % 40 < 35
        else:
            price, up = base, True
        writer.writerow([1700000000000 + ms, symbol, f'{price*.99998:.8f}', f'{price*1.00002:.8f}',
                         20 if up else 5, 5 if up else 20, 1 if up else 0, 0 if up else 1])

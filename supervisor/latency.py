"""Bounded rolling latency samples; durations use the local monotonic clock."""
import math
import time

WINDOW = 128


def record(stats, duration_ms, failed=False):
    if not math.isfinite(duration_ms) or duration_ms < 0:
        raise ValueError('Invalid latency duration')
    samples = (stats.get('_samples_ms', [])+[duration_ms])[-WINDOW:]
    ordered = sorted(samples)
    size = len(ordered)
    stats.update(_samples_ms=samples, count=stats.get('count', 0)+1, window_count=size,
                 last_ms=duration_ms, mean_ms=sum(samples)/size,
                 p50_ms=ordered[math.ceil(size*.5)-1], p95_ms=ordered[math.ceil(size*.95)-1],
                 max_ms=ordered[-1], observed_ms=int(time.time()*1000),
                 failures=stats.get('failures', 0)+int(failed), last_failed=failed)
    return stats

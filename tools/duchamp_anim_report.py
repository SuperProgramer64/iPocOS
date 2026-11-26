"""Per-open report of an anim_timeline capture (tools/duchamp_anim_timeline.c).

usage: python3 tools/duchamp_anim_report.py <anim-timeline.txt> [window_ms=1500]

For each app open (M line) it takes the render server's command buffers (F lines) whose commit falls in the window
after the open, and the perf_state samples (P lines) in it, and prints: commits and their intervals (p50/p95/max),
how many intervals exceed 16.7/33.4 ms, GPU commit-to-complete per buffer, kilopixels per buffer, the GPU clock
over the window (first/min/max/time-weighted mean), how long the GPU sat at its lowest OPP while buffers were in
flight, the governor's in-flight share, and the CPU domains' clocks. Then the same for the whole capture.
"""
import statistics
import sys


def pct(values, p):
    if not values:
        return 0.0
    ordered = sorted(values)
    k = min(len(ordered) - 1, max(0, round(p / 100 * (len(ordered) - 1))))
    return ordered[k]


def load(path):
    marks, samples, frames = [], [], []
    for line in open(path, errors='replace'):
        parts = line.split()
        if not parts:
            continue
        try:
            if parts[0] == 'M' and len(parts) >= 4:
                marks.append((int(parts[1]), parts[3]))
            elif parts[0] == 'P' and len(parts) >= 13:
                samples.append([int(x) for x in parts[1:13]])
            elif parts[0] == 'F' and len(parts) >= 9:
                frames.append([int(x) for x in parts[1:9]])
        except ValueError:
            pass
    frames.sort(key=lambda f: f[1])
    return marks, samples, frames


def describe(label, start, end, samples, frames):
    inside = [f for f in frames if start <= f[1] < end]
    drawn = [f for f in inside if f[4] > 0 and f[6] > 0]
    commits = [f[1] for f in drawn]
    gaps = [(b - a) / 1000 for a, b in zip(commits, commits[1:])]
    gpu = [(f[3] - f[1]) / 1000 for f in drawn]
    kpx = [f[6] for f in drawn]
    window = [s for s in samples if start <= s[0] < end]
    print(f'== {label}: {len(drawn)} drawn buffers ({len(inside)} in all) in {(end - start) / 1000:.0f} ms')
    if gaps:
        print(f'   commit interval ms: p50 {pct(gaps, 50):.1f}  p95 {pct(gaps, 95):.1f}  max {max(gaps):.1f}  '
              f'>16.7: {sum(g > 16.7 for g in gaps)}  >33.4: {sum(g > 33.4 for g in gaps)}  '
              f'rate {1000 * len(gaps) / max(1e-9, sum(gaps)):.1f}/s')
    if gpu:
        print(f'   GPU commit->complete ms: p50 {pct(gpu, 50):.1f}  p95 {pct(gpu, 95):.1f}  max {max(gpu):.1f}  '
              f'kpx/buffer p50 {pct(kpx, 50):.0f}  max {max(kpx)}')
    if window:
        khz = [s[1] for s in window]
        low = min(khz)
        busy_low = 0
        for s in window:
            if s[1] == low and any(f[1] <= s[0] < f[3] for f in drawn):
                busy_low += 1
        weighted = statistics.fmean(khz) / 1000
        inflight = [s[4] / s[5] for s in window if s[5]]
        print(f'   GPU MHz: first {khz[0] / 1000:.0f}  min {low / 1000:.0f}  max {max(khz) / 1000:.0f}  mean {weighted:.0f}  '
              f'at min with work in flight: {busy_low * 10} ms  temp {window[0][3]}-{max(s[3] for s in window)} C  '
              f'governor in-flight share p50 {100 * pct(inflight, 50):.0f}%')
        for d in range(3):
            mhz = [s[6 + 2 * d] for s in window]
            util = [s[7 + 2 * d] for s in window]
            print(f'   CPU domain {d}: MHz {min(mhz)}-{max(mhz)} mean {statistics.fmean(mhz):.0f}  busiest core p50 {pct(util, 50)}% max {max(util)}%')
        # When the clock first reached its top after the open.
        top = max(khz)
        first_top = next((s[0] for s in window if s[1] == top), None)
        if first_top is not None:
            print(f'   GPU reached {top / 1000:.0f} MHz {(first_top - start) / 1000:.0f} ms after the start')


def main():
    path = sys.argv[1]
    window_ms = int(sys.argv[2]) if len(sys.argv) > 2 else 1500
    marks, samples, frames = load(path)
    print(f'{len(marks)} opens, {len(samples)} samples, {len(frames)} command buffers')
    for at, name in marks:
        describe(f'open {name} at {at}', at, at + window_ms * 1000, samples, frames)
    if samples:
        describe('whole capture', samples[0][0], samples[-1][0], samples, frames)


if __name__ == '__main__':
    main()

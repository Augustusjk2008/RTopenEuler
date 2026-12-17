#!/usr/bin/env python3
"""Recompute the 2026-12-17 RK1 RTBench V3 run from the public per-core histograms."""
from collections import Counter, defaultdict
import csv
import json
from pathlib import Path

DATA = Path(__file__).resolve().parents[1] / 'validation/20261217-v3/rtbench'


def check(ok, detail):
    if not ok:
        raise SystemExit('FAIL ' + detail)


def rows(name):
    with (DATA / name).open(encoding='utf-8') as stream:
        return list(csv.DictReader(stream))


def load(name):
    return json.loads((DATA / name).read_text(encoding='utf-8'))


def metrics(cpus):
    hist = Counter()
    for cpu in cpus:
        for buckets in cpu['hist'].values():
            for cap, count in buckets:
                hist[cap] += count
    n = sum(hist.values())
    check(n == len(cpus) * 30000, 'histogram count')
    rank = (999 * n + 999) // 1000
    mass = 0
    for cap, count in sorted(hist.items()):
        mass += count
        if mass >= rank:
            return (cap, max(c['max_ns'] for c in cpus) / 1000,
                    max(c['warmup_max_ns'] for c in cpus) / 1000)
    raise ValueError('missing percentile')


def main():
    plan, env = load('plan.json'), load('environment.json')
    check(env['realtime'] == '1' and env['tool_version'] == '1.3.0', 'environment')
    check(plan['cpus'] == plan['load_cpus'] == list(range(8)), 'affinity')
    files = sorted((DATA / 'cases').glob('*.json'))
    table = rows('summary.csv')
    stats = {(r['scenario'], r['group']): r for r in table}
    check(len(table) == len(stats) == 27 and len(files) == plan['cases'] == 9, 'coverage')
    edges = rows('link-events.csv')
    check([e['state'] for e in edges] == ['Up', 'Down'] * 18 + ['Up'], 'GMAC1 edges')
    times = [int(e['relative_ns']) for e in edges]
    check(times == sorted(times), 'GMAC1 event order')
    down = list(zip(times[1::2], times[2::2]))
    expected = {r['scenario']: float(r['overlap_s']) for r in rows('link-timeline.csv')}
    groups = {'A55': range(4), 'A76': range(4, 8), 'all': range(8)}
    values, frequencies, temperatures = defaultdict(list), set(), []
    total = offline_ns = 0
    for path, name in zip(files, plan['scenarios']):
        c = load(path)
        check(c['scenario'] == name and c['status'] == 'complete' and c['backend'] == 'rt', name)
        check(c['seconds'] == 30 and c['period_us'] == 1000 and c['priority'] == 80, name)
        check(c['cpus'] == plan['cpus'] and c['load_cpus'] == plan['load_cpus'], name)
        a, b = c['measure_start_ns'], c['measure_end_ns']
        overlap = sum(max(0, min(b, y) - max(a, x)) for x, y in down)
        check(abs(overlap / 1e9 - expected[name]) < 0.01, 'GMAC1 ' + name)
        offline_ns += overlap
        for t in c['telemetry']:
            frequencies.add(tuple(t['freq_mhz'][k] for k in ('policy0', 'policy4', 'policy6')))
            temperatures.append(t['peak_temp_c'])
        for i in range(8):
            cpu = c['per_cpu'][str(i)]
            check(cpu['samples'] == cpu['class_counts']['unknown'] == 30000, name)
            check(not any(cpu[k] for k in ('skipped', 'dropped', 'wrong_cpu')), name)
            total += cpu['samples']
        for key, indices in groups.items():
            ref = stats[name, key]
            outcome = metrics([c['per_cpu'][str(i)] for i in indices])
            check(int(ref['samples']) == len(indices)*30000 and int(ref['skipped']) == 0, name)
            check(outcome[0] == float(ref['p999_us']) and
                  abs(outcome[1] - float(ref['max_us'])) <= 0.05001, name + ' ' + key)
            values[key].append(outcome)
    check(total == 2160000 and round(offline_ns / 1e9, 3) == 136.529, 'run totals')
    for key in ('A55', 'A76'):
        tail, peak, warm = map(max, zip(*values[key]))
        print(f'{key} worst P99.9 {tail} us, max {peak:.1f} us, warmup max {warm:.1f} us')
    print('MHz', sorted(frequencies), 'peak temperature', max(temperatures), 'C')
    print(f'PASS {total} samples, {len(down)} link outages, overlap {offline_ns / 1e9:.3f} s')


if __name__ == '__main__':
    main()

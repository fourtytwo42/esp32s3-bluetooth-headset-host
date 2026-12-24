#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Score runs of bench_headset.py: bench_score.py <output.json> [board log] [<output.json> [board log] ...]

Prints one Markdown table row per run. Exit status 1 if any run missed what its profile expects.
"""
import json, re, sys

FRAME = 0.00375


def score(run, log=''):
    events = run['events']
    at = lambda name, first=None: next((e[0] for e in events if e[1] == name and (first is None or e[2] == first)), None)
    connected, voice = at('connected'), at('voice', 0)
    kind = next(({0: 'SCO', 2: 'eSCO'}.get(e[4], '?') for e in events if e[1] == 'voice' and e[2] == 0), '-')
    sent = run['last'] - run['first'] + 1
    clean = 100 * run['clean'] / sent if sent > 0 else 0
    problems = []
    asked = re.search(r'RAW minutes=(\d+)', log)
    wanted = 60 * int(asked[1]) if asked else 0
    if any(word in log for word in ('panic', 'Backtrace', 'Guru Meditation')):
        problems.append('the board crashed')
    elif log and not log.rstrip().endswith('>'):
        problems.append('the board did not finish')
    if connected is None:
        problems.append('never connected')
    elif run['expect'] == 'call':
        if voice is None:
            problems.append('no voice link')
        elif sent * FRAME < 4:
            problems.append(f'only {sent * FRAME:.1f} s of audio')
        elif wanted and sent * FRAME < 0.95 * wanted:
            problems.append(f'ended after {sent * FRAME:.0f} of {wanted} s')
        elif clean < 95:
            problems.append('too much audio lost')
    elif run['expect'] == 'drop' and voice is None:
        problems.append('no voice link')
    elif run['expect'] == 'fail' and (voice is not None or at('encryption', 0) is not None):
        problems.append('trusted a device it should not')
    elif run['expect'] == 'pair' and (at('new key') is None or at('encryption', 0) is None):
        problems.append('did not pair')
    took = f'{voice - connected:.1f} s' if voice and connected is not None else '-'
    audio = f'{clean:.1f}%' if sent > 0 else '-'
    # What the board made of the headset's frames. After a late start it still reads most of one.
    total = re.search(r'RAW TALK .*rx=(\d+) of (\d+)', log)
    kept = [tuple(map(int, m)) for m in re.findall(r'RAW KEPT \w+ frames=\d+ samples=(\d+) of \d+ wrong_bits=(\d+)', log)]
    whole = usable = '-'
    if total and int(total[2]):
        whole = f'{100 * int(total[1]) / int(total[2]):.1f}%'
        samples = sum(k[0] for k in kept)
        usable = f'{100 * samples / 30 / int(total[2]):.1f}%' if samples else '-'
    gap = f'{run["longest_gap"] * FRAME * 1000:.0f} ms' if sent > 0 else '-'
    return not problems, f'| {run["profile"]} | {run["about"]} | {"pass" if not problems else ", ".join(problems)} | {kind} | {took} | {audio} | {gap} | {whole} | {usable} |'


def main():
    runs = []
    for name in sys.argv[1:]:
        if name.endswith('.json'):
            runs.append([json.load(open(name)), ''])
        else:
            runs[-1][1] = open(name, encoding='latin1').read()
    print('| Device | Habit | Result | Voice link | Time to audio | Sent undamaged | Longest gap | Heard whole | Heard usable |\n| --- | --- | --- | --- | ---: | ---: | ---: | ---: | ---: |')
    results = [score(*r) for r in runs]
    print('\n'.join(line for _, line in results))
    print(f'\n{sum(ok for ok, _ in results)} of {len(results)} as expected')
    return 0 if results and all(ok for ok, _ in results) else 1


if __name__ == '__main__':
    sys.exit(main())

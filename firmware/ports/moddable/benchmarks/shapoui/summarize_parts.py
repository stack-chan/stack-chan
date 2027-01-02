"""Usage: python3 summarize_parts.py oldpartscpp.txt partscpp.txt oldpartsxs.txt partsxs.txt"""
import sys
from statistics import median
from summarize_regions import samples

def summarize(label, path):
    groups = samples(path)
    engine = 'parts-xs' if 'xs' in label else 'parts-cpp'
    measured = []
    times = []
    for mode in range(4):
        batches = groups[engine, mode]
        if set(batches) != set("0123456"):
            raise ValueError(f"incomplete {label} mode {mode}")
        kept = [batches[str(index)] for index in range(2, 7)]
        measured.extend(kept)
        times.append(median(row['us'] for row in kept) / 24000)
    vm = max((r['slotsB'] + r['chunksB'] for r in measured if 'slotsB' in r), default='-')
    print(label, *(f'{t:.3f}' for t in times),
          sum(r['slow'] for r in measured), max(r['peak'] for r in measured),
          min(r['ram'] for r in measured), min(r['ps'] for r in measured), vm, sep='\t')


if __name__ == '__main__':
    print('engine\tmouth_ms\teyes_ms\tclap_ms\tthinking_ms\tslow\tpeak_us\tram_B\tps_B\tvm_B')
    for label, path in zip(('old-cpp', 'cpp', 'old-xs', 'xs'), sys.argv[1:], strict=True):
        summarize(label, path)

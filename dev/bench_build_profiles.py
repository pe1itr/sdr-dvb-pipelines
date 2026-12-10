"""Measure the production IQ bandfilter under each Linux C build profile."""
import json
from pathlib import Path
import platform
import statistics
import subprocess

ROOT = Path(__file__).resolve().parents[1]
profiles = [('portable', 0), ('native', 0), ('native', 1)]
times = {}
for profile, lto in profiles:
    directory = 'build-' + profile + ('-lto' if lto else '')
    binary = ROOT / directory / 'bench_bandfilter'
    subprocess.run(['make', '-s', '-f', 'tools/build-profile.mk', f'PROFILE={profile}', f'LTO={lto}',
                    'build-config', f'{directory}/bench_bandfilter'], cwd=ROOT, check=True)
    times[binary] = []

# Rotate first position to distribute thermal drift across configurations.
binaries = list(times)
for repeat in range(6):
    offset = repeat % len(binaries)
    for binary in binaries[offset:] + binaries[:offset]:
        output = subprocess.check_output([binary, '10000000', '8000000', '3'], text=True)
        times[binary].append(json.loads(output)['processing_seconds'])

print(json.dumps({'system': platform.platform(), 'rate': 10000000, 'samples': 30000000,
                  'format': 's16', 'bandwidth': 8000000,
                  'profiles': {binary.parent.name: {'seconds': runs, 'median': statistics.median(runs)}
                               for binary, runs in times.items()}}, indent=2))

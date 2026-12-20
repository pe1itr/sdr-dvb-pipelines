"""Offline FM0 test. Pass the receiver and atv-transmitter-analog's atv-tx executable."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

import numpy as np
from scipy.signal import resample_poly


def check(directory, rolloff):
    raw = directory / 'bars.cf32'
    pcm = directory / 'audio.raw'
    args = [sys.argv[2], '--test-pattern', 'bars', '--test-tone', '1000',
            '--sample-rate', '30720000', '--seconds', '0.5', '--output-iq', str(raw)]
    if rolloff:
        args += ['--nicam', 'on', '--nicam-carrier', '6552000', '--nicam-rolloff', rolloff]
    subprocess.run(args, check=True)
    # Centre the 18 MS/s receiver on the simulated carrier, with 95% usable IF.
    iq = resample_poly(np.fromfile(raw, np.complex64), 75, 128, window=('kaiser', 7.0))
    iq /= np.mean(np.abs(iq))
    samples = iq.view(np.float32)
    samples += np.random.default_rng(2026).normal(0, .018, len(samples))
    env = dict(os.environ, SDL_AUDIODRIVER='disk', SDL_DISKAUDIOFILE=str(pcm))
    env.pop('LINRAD_FMATV_CONTROL', None)
    env.pop('LINRAD_FMATV_MUTE', None)
    data = subprocess.check_output([sys.argv[1], '--decoder-worker=fmatv',
        '18000000', '17100000', 's16', 'b210', '0', '1'], env=env,
        input=np.rint(samples*16000).clip(-32768, 32767).astype('<i2').tobytes())
    header = struct.Struct('@HHIdddddd')
    size = header.size + 640*288*4
    assert len(data) % size == 0
    fields = [header.unpack_from(data, i) for i in range(0, len(data), size)]
    assert len(fields) >= 20 and all(f[0] & 8 for f in fields)
    locks = sum(bool(f[2] & 8) for f in fields)
    audio = np.fromfile(pcm, '<f4').reshape(-1, 2)
    assert len(audio) >= 2048
    print('Rolloff', rolloff, 'locked fields', locks, '/', len(fields), 'video SNR', fields[-1][3])
    print("RF SNR", fields[-1][6], "NICAM valid %", fields[-1][7])
    assert np.isnan(fields[0][6]) and np.isnan(fields[0][7])
    assert np.isfinite(fields[-1][6])
    if not rolloff:
        assert fields[-1][7] == 0 or np.isnan(fields[-1][7])
        assert locks == 0 and not audio.any()
        return
    assert 50 < fields[-1][7] <= 100
    assert locks >= len(fields)*.75
    for channel in audio.T:
        parts = [channel[i:i+2048] for i in range(0, len(channel)-2047, 1024)]
        peak = np.argmax(abs(np.fft.rfft(max(parts, key=np.std)*np.hanning(2048))))*48000/2048
        print('Audio peak', peak)
        assert abs(peak-1000) < 60


for shaping in ('1', '0.4', None):
    with tempfile.TemporaryDirectory() as tmp:
        check(Path(tmp), shaping)

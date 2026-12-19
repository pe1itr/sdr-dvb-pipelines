"""Check actual RGB output and burst lock on an FM-modulated PAL test signal."""
import struct
import subprocess
import sys
import numpy as np


def signal(colour):
    rate = 16_000_000
    ticks = np.arange(rate // 5)
    line, x = np.divmod(ticks, 1024)
    field = ticks % 320000
    video = np.where(x < 75, -.3, np.where(x >= 170, .08, 0.))
    if colour:
        phase = ticks * (2 * np.pi * 4433618.75 / rate)
        swing = np.where(line % 2, 1, -1) * 3 * np.pi / 4
        video += np.where((x >= 89) & (x < 129), .15 * np.cos(phase + swing), 0.)
        video += np.where(x >= 170, .12 * np.cos(phase), 0.)
    video[field < 2560] = np.where(field[field < 2560] % 512 < 435, -.3, 0.)
    iq = np.exp(1j * np.cumsum(video) * (2 * np.pi * 4_000_000 / rate))
    return np.rint(iq.view(np.float64) * 16000).astype(np.int16).tobytes()


def check(mode, colour):
    timing = []
    data = subprocess.check_output([sys.argv[1], '--decoder-worker=fmatv',
        '16000000', '14000000', 's16', 'b210', str(mode)], input=signal(colour))
    header = struct.Struct('@HHIddd')
    size = header.size + 640 * 288 * 4
    assert len(data) % size == 0
    locked = visible = synced = 0
    for pos in range(0, len(data), size):
        _, actual, flags, _, line, field = header.unpack_from(data, pos)
        assert actual == mode
        timing.append((flags & 1, line, field))
        synced += bool(flags & 1)
        locked += bool(flags & 2)
        rgb = np.frombuffer(data, np.uint32, 640 * 288, pos + header.size)
        visible += int(np.count_nonzero((rgb & 255) != ((rgb >> 16) & 255)) > 50000)
    print(mode, colour, synced, locked, visible)
    assert synced >= 3
    if not colour:
        assert locked == visible == 0
    elif mode in (0, 2):
        assert locked >= 3 and visible >= 3
    return timing


reference = check(0, True)
for mode in (1, 2):
    np.testing.assert_equal(check(mode, True), reference)
check(0, False)
check(1, False)
check(2, False)

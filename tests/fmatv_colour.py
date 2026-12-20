"""Check actual RGB output and burst lock on an FM-modulated PAL test signal."""
import os
from pathlib import Path
import tempfile
import struct
import subprocess
import sys
import numpy as np


def signal(colour, lf_hz=None, carriers=(), audio_deviation=50_000):
    rate = 16_000_000
    ticks = np.arange(rate // (2 if lf_hz else 5))
    line, x = np.divmod(ticks, 1024)
    field = ticks % 320000
    video = np.where(x < 75, -.3, np.where(x >= 170, .08, 0.))
    if lf_hz:
        # Moving grey bars with front porch. The centre has no fixed level.
        bars = ((x // 110 + line // 50) % 7) * .075
        video = np.where(x < 75, -.3, np.where((x >= 170) & (x < 1000), bars, 0.))
    if colour:
        phase = ticks * (2 * np.pi * 4433618.75 / rate)
        swing = np.where(line % 2, 1, -1) * 3 * np.pi / 4
        video += np.where((x >= 89) & (x < 129), .15 * np.cos(phase + swing), 0.)
        video += np.where(x >= 170, .12 * np.cos(phase), 0.)
    video[field < 2560] = np.where(field[field < 2560] % 512 < 435, -.3, 0.)
    if lf_hz:
        # Linear-phase PAL F.405 pre-emphasis normalized to unity at DC.
        f = np.fft.rfftfreq(len(video), 1e6 / rate)
        video = np.fft.irfft(np.fft.rfft(video) * np.sqrt((1+10.21*f*f)/(1+.4083*f*f)))
    for i, carrier in enumerate(carriers):
        # FM audio tones, adjustable peak audio deviation. Inject each at
        # 150 kHz peak RF deviation after video pre-emphasis.
        tone = 1000 + 300*i
        phase = 2*np.pi*carrier*ticks/rate + (audio_deviation/tone)*np.sin(2*np.pi*tone*ticks/rate)
        video += (150_000/lf_hz)*np.cos(phase)
    iq = np.exp(1j * np.cumsum(video) * (2 * np.pi * (lf_hz or 4_000_000) / rate))
    return np.rint(iq.view(np.float64) * 16000).astype(np.int16).tobytes()


def check(mode, colour):
    timing = []
    data = subprocess.check_output([sys.argv[1], '--decoder-worker=fmatv',
        '16000000', '14000000', 's16', 'b210', str(mode)], input=signal(colour))
    header = struct.Struct('@HHIdddddd')
    size = header.size + 640 * 288 * 4
    assert len(data) % size == 0
    locked = visible = synced = 0
    for pos in range(0, len(data), size):
        _, actual, flags, _, line, field, _, _, deviation = header.unpack_from(data, pos)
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


# Indication must follow sync depth regardless of active picture content.
header = struct.Struct('@HHIdddddd')
def estimate(mode, hz, carriers=(), bandwidth=14_000_000):
    data = subprocess.check_output([sys.argv[1], '--decoder-worker=fmatv',
        '16000000', str(bandwidth), 's16', 'b210', str(mode)], input=signal(False, hz, carriers))
    frames = [header.unpack_from(data, pos) for pos in range(0, len(data), header.size + 640*288*4)]
    assert np.isnan(frames[0][-1])
    print('FM', mode, 'LF reference', hz, 'carriers', carriers, 'estimate', frames[-1][-1])
    np.testing.assert_allclose(frames[-1][-1], hz, rtol=.05)
    return frames[-1][-1]


for mode, hz in [(0, 1_000_000), (0, 1_400_000), (0, 1_800_000), (1, 1_400_000), (2, 1_400_000)]:
    estimate(mode, hz)

baseline = estimate(0, 1_400_000, bandwidth=16_000_000)
for carriers in [(6_000_000,), (6_000_000, 7_020_000, 7_220_000, 7_380_000, 7_560_000)]:
    measured = estimate(0, 1_400_000, carriers, bandwidth=16_000_000)
    np.testing.assert_allclose(measured, baseline, rtol=.02)

# All five carriers are present at once. Check the actual SDL speaker PCM,
# including channel order, independently of carrier detection flags.
iq = signal(False, 1_400_000, (6_000_000, 7_020_000, 7_220_000, 7_380_000, 7_560_000), 15_000)
with tempfile.TemporaryDirectory() as tmp:
    pcm = Path(tmp)/'output.raw'
    mute = Path(tmp)/'mute'
    env = dict(os.environ, SDL_AUDIODRIVER='disk', SDL_DISKAUDIOFILE=str(pcm),
               LINRAD_FMATV_MUTE=str(mute))
    # FM1 and FM2 video must leave high-frequency audio carriers intact.
    for mode, source, expected in [(0, 0, (1000,)), (0, 2, (1300, 1600)), (0, 3, (1900, 2200)),
                                   (1, 3, (1900, 2200)), (2, 2, (1300, 1600)), (0, 2, ())]:
        mute.write_text('0' if expected else '1')
        pcm.unlink(missing_ok=True)
        run = subprocess.run([sys.argv[1], '--decoder-worker=fmatv', '16000000',
            '16000000', 's16', 'b210', str(mode), str(source)], input=iq, stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE, env=env, check=True)
        channels = 2 if b'channels=2' in run.stderr else 1
        audio = np.fromfile(pcm, '<f4').reshape(-1, channels)
        assert len(audio) >= 2048 and channels >= len(expected)
        if not expected:
            assert not audio.any()
        for channel, tone in enumerate(expected):
            chunks = [audio[k:k+2048, channel] for k in range(0, len(audio)-2047, 1024)]
            peak = np.argmax(abs(np.fft.rfft(max(chunks, key=np.std)*np.hanning(2048))))*48000/2048
            print('FM', mode, 'source', source, 'channel', channel, 'peak', peak)
            assert abs(peak-tone) < 50

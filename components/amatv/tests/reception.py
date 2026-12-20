"""Offline regression for the AM worker. Run with a receiver executable as argument."""
import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np


RATE = 16_000_000
HEADER = struct.Struct('@HHIdddddd')
FIELD = HEADER.size + 640 * 288 * 4


def modulate(secam, carrier, impulses=False, burst=.14, alternating=True, rate=RATE):
    # Generate 20 fields, including half-line vertical sync and a real upper
    # sideband with a vestige below the picture carrier.
    for field in range(20):
        count = rate // 50
        samples = np.arange(count) + field * count
        line_samples = round(rate * 64e-6)
        us = (samples % line_samples) * (1e6/rate)
        field_us = np.arange(count) * (1e6/rate)
        line = samples // line_samples
        visible = (field_us >= 1280) & (field_us < 19700)
        active = visible & (us >= 10.5) & (us < 62.5)
        sync = np.where(field_us < 160, field_us % 32 < 27.3,
                        np.where((field_us < 320) | (field_us >= 19840), field_us % 32 < 2.35, us < 4.7))
        video = np.where(sync, -.3, np.where(active, .35, 0.))
        if secam:
            red = line % 2 == 1
            rest = np.where(red, 4406250, 4250000)
            # Red-rich, blue-poor reference patch.
            deviation = np.where(red, -280000 * 1.902 * .25, -230000 * 1.505 * .20)
            phase = np.cumsum(2*np.pi*(rest + active*deviation)/rate)
            video += visible * (us > 5.6) * .10 * np.cos(phase)
        else:
            phase = 2*np.pi*4433618.75*samples/rate
            swing = np.where(line % 2, 3, 5) if alternating else 3
            video += burst*visible*((us >= 5.6) & (us < 8.1))*np.cos(phase + swing*np.pi/4)
            video += .12*active*np.cos(phase)
        env = .75 - video / 1.15
        hz = np.fft.fftfreq(count, 1/rate)
        tx = np.fft.ifft(np.fft.fft(env) * np.clip((hz+750000)/250000, 0, 1))
        audio = .12*np.exp(1j*(2*np.pi*carrier*samples/rate + 18*np.sin(2*np.pi*1000*samples/rate)))
        iq = (tx+audio)*.72
        if impulses:
            # Sub-microsecond broadband impulses, with headroom to avoid ADC clipping.
            iq *= .16
            iq[::3201] += .77
        yield np.round(np.stack((iq.real, iq.imag), axis=1)*32767).astype('<i2').tobytes()


def check(exe, secam, carrier, impulses=False, detector=None):
    with tempfile.TemporaryDirectory() as tmp:
        pcm = Path(tmp)/'sound.raw'
        env = dict(os.environ, SDL_AUDIODRIVER='disk', SDL_DISKAUDIOFILE=str(pcm))
        worker = [exe] if Path(exe).name == 'amatv_worker' else [exe, '--decoder-worker=amatv']
        run = subprocess.run([*worker, str(RATE), str(RATE),
                              's16', str(carrier), 'secam' if secam else 'pal', *([detector] if detector else [])],
                             input=b''.join(modulate(secam, carrier, impulses)), capture_output=True, env=env, check=True)
        assert len(run.stdout) % FIELD == 0
        fields = [HEADER.unpack_from(run.stdout, i) for i in range(0, len(run.stdout), FIELD)]
        locked = [i for i,f in enumerate(fields) if f[2] & 7 == 7]
        assert len(locked) >= 6, (fields, run.stderr)
        if detector in ('synchronous','hybrid'):
            assert all(fields[i][2] & 512 for i in locked)
        _, _, _, _, line, raster, _, _, _ = fields[locked[-1]]
        assert abs(line-15625) < 30 and abs(raster-50) < .3
        pixels = np.frombuffer(run.stdout, '<u4', 640*288, locked[-1]*FIELD+HEADER.size).reshape(288,640)
        red = ((pixels >> 16) & 255).astype(float)
        blue = (pixels & 255).astype(float)
        delta = np.median((red-blue)[60:230,100:530])
        assert (delta > 50 if secam else abs(delta)>10), delta
        audio = np.fromfile(pcm, '<f4')
        if b'channels=2' in run.stderr:
            audio = audio[::2]
        # SDL's disk backend can insert silence between queued audio blocks.
        chunks = [audio[k:k+2048] for k in range(0,len(audio)-2048,1024)]
        chunk = max(chunks,key=lambda x: np.std(x))
        peak = np.argmax(abs(np.fft.rfft(chunk*np.hanning(len(chunk)))))*48000/len(chunk)
        assert abs(peak-1000)<50, peak
        print('SECAM' if secam else 'PAL', carrier, len(locked), 'locked fields, audio', peak, 'Hz')


def check_burst(exe, amplitude, alternating, expect_colour, rate=RATE):
    # Keep sync and active-picture chroma present even with the burst removed.
    worker = [exe] if Path(exe).name == 'amatv_worker' else [exe, '--decoder-worker=amatv']
    run = subprocess.run([*worker, str(rate), str(round(rate*.95)), 's16', '5500000', 'pal'],
                         input=b''.join(modulate(False, 5500000, burst=amplitude, alternating=alternating, rate=rate)),
                         capture_output=True, env=dict(os.environ, SDL_AUDIODRIVER='dummy'), check=True)
    flags = [HEADER.unpack_from(run.stdout, i)[2] for i in range(0,len(run.stdout),FIELD)]
    synced = [f for f in flags if f & 1]
    colour = sum(bool(f & 2) for f in synced)
    print(f'PAL burst {amplitude}, alternating={alternating}: {colour}/{len(synced)} synced fields with colour')
    assert len(synced)>=6 and (colour>=len(synced)-1 if expect_colour else colour==0)
    pixels = np.frombuffer(run.stdout, '<u4', 640*288, (len(flags)-1)*FIELD+HEADER.size).reshape(288,640)
    patch = pixels[60:230,100:530]
    difference = np.abs(((patch>>16)&255).astype(float)-(patch&255))
    assert np.median(difference)>10 if expect_colour else np.max(difference)==0


if __name__ == '__main__':
    for norm, hz in [(False,5500000),(False,6000000),(True,6500000)]:
        check(sys.argv[1],norm,hz)
    check(sys.argv[1],False,5500000,impulses=True)
    check_burst(sys.argv[1], .026, True, True)
    check_burst(sys.argv[1], 0, True, False)
    check_burst(sys.argv[1], .026, False, False)
    check_burst(sys.argv[1], .026, True, True, rate=12_000_000)
    check(sys.argv[1],False,5500000,detector="synchronous")
    check(sys.argv[1],True,6500000,detector="synchronous")
    check(sys.argv[1],False,5500000,detector="hybrid")
    check(sys.argv[1],True,6500000,detector="hybrid")

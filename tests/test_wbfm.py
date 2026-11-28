"""Exercise the real WBFM worker and stereo audio device using SDL's disk backend."""
from array import array
import cmath
import configparser
import math
import os
from pathlib import Path
import struct
import socket
import subprocess
import tempfile
import unittest

WORKER = Path(__file__).resolve().parents[1] / "build/linrad_dvb"


def broadcast(rate, fmt, stereo):
    # A 1 kHz left tone and an 8 kHz right tone repeat every millisecond.
    phase = 0.0
    period = bytearray()
    for n in range(rate // 1000):
        angle = math.tau * 1000 * n / rate
        left = .2 * math.sin(angle)
        right = .2 * math.sin(8 * angle)
        pilot = 19 * angle + 1.7
        mpx = (left + right) / 2
        if stereo:
            mpx += .1 * math.sin(pilot) + (left - right) / 2 * math.sin(2 * pilot)
        phase += math.tau * 75000 / rate * mpx
        iq = (math.cos(phase), math.sin(phase))
        if fmt == "s16":
            period.extend(struct.pack("<hh", *(round(x * 32000) for x in iq)))
        else:
            period.extend(round(127.5 + 125 * x) for x in iq)
    return period * 600


def tones(samples, frequency):
    osc = [cmath.exp(-1j * math.tau * n * frequency / 48000) for n in range(48)]
    return [2 * abs(sum(v * osc[n % 48] for n, v in enumerate(samples[ch::2]))) /
            (len(samples) // 2) for ch in range(2)]


class BroadcastRadioTests(unittest.TestCase):
    def test_stereo_pilot_reports(self):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as monitor:
            monitor.bind(("127.0.0.1", 0))
            monitor.setblocking(False)
            env = dict(os.environ, SDL_AUDIODRIVER="dummy",
                       LINRAD_DECODER_MONITOR_PORT=str(monitor.getsockname()[1]))
            states = [False, True, False]
            iq = b"".join(broadcast(240000, "s16", stereo) for stereo in states)
            subprocess.run([WORKER, "--decoder-worker=wbfm", "240000", "s16", "50"],
                           input=iq, env=env, check=True, timeout=10)
            transitions = []
            while True:
                try:
                    packet = monitor.recv(256)
                except BlockingIOError:
                    break
                magic, kind, stereo = struct.unpack("=III", packet)
                self.assertEqual((magic, kind), (0x4c444d31, 5))
                if not transitions or transitions[-1] != stereo:
                    transitions.append(stereo)
            self.assertEqual(transitions, states)

    def test_stereo_deemphasis_and_mono(self):
        cases = [(0, True, "s16", 960000), (50, True, "u8", 250000),
                 (75, True, "s16", 240000), (50, False, "s16", 240000)]
        with tempfile.TemporaryDirectory() as directory:
            for us, stereo, fmt, rate in cases:
                with self.subTest(us=us, stereo=stereo):
                    path = Path(directory, f"{us}-{fmt}-{rate}.raw")
                    env = dict(os.environ, SDL_AUDIODRIVER="disk", SDL_DISKAUDIOFILE=str(path))
                    iq = broadcast(rate, fmt, stereo)
                    if us == 75:
                        # Exercise the public file input, saved setting and EOF drain.
                        config = configparser.ConfigParser(interpolation=None)
                        config.read(WORKER.parents[1] / "linrad-dvb.example.ini")
                        recording = Path(directory, "radio.iq")
                        recording.write_bytes(iq)
                        config["paths"]["iq_file"] = str(WORKER.with_name("iq_file_to_stdout"))
                        config["file"].update(path=str(recording), input_format=fmt, format=fmt,
                                              sample_rate=str(rate), header_bytes="0",
                                              start_next_minute="false", filter_enabled="false")
                        config["wbfm"]["deemphasis_us"] = str(us)
                        ini = Path(directory, "radio.ini")
                        with ini.open("w") as output:
                            config.write(output)
                        command = [WORKER, "--run", "--status-port", "0", "--standard", "WBFM",
                                   "--source", "file", "--config", ini]
                        iq = None
                    else:
                        command = [WORKER, "--decoder-worker=wbfm", str(rate), fmt, str(us)]
                    # Match the disk backend's callback interval to a 48 kHz audio device.
                    env["SDL_DISKAUDIODELAY"] = "21"
                    subprocess.run(command, input=iq, env=env, check=True, capture_output=True,
                                   timeout=10)
                    audio = array("f")
                    audio.frombytes(path.read_bytes())
                    # Skip SDL startup silence and pilot acquisition.
                    first = next(i for i in range(0, len(audio), 2) if abs(audio[i]) > .02)
                    samples = audio[first + 9600:first + 28800]
                    self.assertEqual(len(samples), 19200)
                    low, high = tones(samples, 1000), tones(samples, 8000)
                    if stereo:
                        self.assertGreater(low[0], .15)
                        self.assertGreater(low[0], 25 * low[1])
                        self.assertGreater(high[1], 25 * high[0])
                        expected = {0: .20, 50: .077, 75: .054}[us]
                        self.assertAlmostEqual(high[1], expected, delta=.01)
                    else:
                        self.assertGreater(low[0], .08)
                        self.assertGreater(high[0], .03)
                        self.assertLess(max(abs(l-r) for l, r in
                                            zip(samples[::2], samples[1::2])), .002)


if __name__ == "__main__":
    unittest.main()

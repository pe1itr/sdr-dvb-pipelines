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
                magic, kind, stereo = struct.unpack_from("=III", packet)
                self.assertEqual((magic, kind), (0x4c444d31, 5))
                if not transitions or transitions[-1] != stereo:
                    transitions.append(stereo)
            self.assertEqual(transitions, states)

    def test_rds_tuning_boundary(self):
        def radio(pi):
            # Repeated 0B group with identical PI in A and C-prime.
            bits = []
            for data, offset in [(pi, 0xfc), (0x0800, 0x198), (pi, 0x350), (0x4458, 0x1b4)]:
                word = data << 10
                for k in range(25, 9, -1):
                    if word & (1 << k):
                        word ^= 0x5b9 << (k - 10)
                value = (data << 10) | (word ^ offset)
                bits.extend((value >> k) & 1 for k in range(25, -1, -1))
            output = array("h")
            phase, sign, previous = 0., 1, -1
            for n in range(120000):
                half = n * 2375 // 240000
                bit = half // 2
                if bit != previous and bits[bit % len(bits)]:
                    sign = -sign
                previous = bit
                phase += .1 * sign * (1 if half % 2 else -1) * math.sin(math.tau*57002*n/240000)
                output.extend((round(30000*math.cos(phase)), round(30000*math.sin(phase))))
            return output.tobytes()

        old, new = radio(0x8203), radio(0xCAFE)
        with tempfile.TemporaryDirectory() as directory, socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as sock:
            sock.bind(("127.0.0.1", 0))
            sock.setblocking(False)
            # The ack is visible before queued bytes from the previous tuning have drained.
            Path(directory, "tuned").write_text(f"1 88600000 {len(old)}\n")
            env = dict(os.environ, SDL_AUDIODRIVER="dummy",
                       LINRAD_DECODER_MONITOR_PORT=str(sock.getsockname()[1]))
            subprocess.run([WORKER,"--decoder-worker=wbfm","240000","s16","50",directory],
                           input=old+new, check=True, timeout=10, env=env)
            observed = {0:set(), 1:set()}
            while True:
                try:
                    packet = sock.recv(256)
                except BlockingIOError:
                    break
                magic, kind, stereo, generation, sequence, pi = struct.unpack_from("=IIIIIH",packet)
                self.assertEqual((magic,kind,stereo), (0x4c444d31,5,0))
                if pi:
                    observed[generation].add(pi)
            self.assertEqual(observed,{0:{0x8203},1:{0xCAFE}})

            # Both transmitters are present at the same RF frequency. The remote
            # signal briefly dominates the local one without a tuning command.
            local, distant = array("h"), array("h")
            local.frombytes(old)
            distant.frombytes(new)
            foreground = array("h",(round(.85*a+.12*b) for a,b in zip(local,distant))).tobytes()
            opening = array("h",(round(.12*a+.85*b) for a,b in zip(local,distant))).tobytes()
            subprocess.run([WORKER,"--decoder-worker=wbfm","240000","s16","50"],
                           input=foreground+opening+foreground, check=True, timeout=10, env=env)
            changes = []
            while True:
                try:
                    packet = sock.recv(256)
                except BlockingIOError:
                    break
                pi, = struct.unpack_from("=H",packet,20)
                if pi and (not changes or changes[-1]!=pi):
                    changes.append(pi)
            self.assertEqual(changes,[0x8203,0xCAFE,0x8203])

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

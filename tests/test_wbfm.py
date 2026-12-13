"""Exercise the real WBFM worker and stereo audio device using SDL's disk backend."""
from array import array
import cmath
import configparser
import math
import os
import random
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
    osc = [cmath.exp(-1j * math.tau * n * frequency / 48000) for n in range(480)]
    return [2 * abs(sum(v * osc[n % len(osc)] for n, v in enumerate(samples[ch::2]))) /
            (len(samples) // 2) for ch in range(2)]


class BroadcastRadioTests(unittest.TestCase):
    def test_splatter_killer_adjacent_fm(self):
        rate = 600000
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            config = configparser.ConfigParser(interpolation=None)
            config.read(WORKER.parents[1] / "linrad-dvb.example.ini")
            config["paths"]["iq_file"] = str(WORKER.with_name("iq_file_to_stdout"))
            recording = folder / "adjacent.iq"
            config["file"].update(path=str(recording), input_format="s16", format="s16",
                                  sample_rate=str(rate), header_bytes="0", start_next_minute="false",
                                  filter_enabled="true", filter_bandwidth="150000")
            config["wbfm"]["deemphasis_us"] = "0"
            for sides in [(), (-1,), (1,), (-1, 1)]:
                # Exactly periodic FM signals. Each neighbour is 19 dB above
                # the wanted station and has an independent modulation tone.
                period = bytearray()
                for n in range(rate // 1000):
                    angle = math.tau * 1000*n/rate
                    iq = .045 * cmath.exp(-22j * math.cos(angle))
                    for side in sides:
                        tone = 9 if side < 0 else 11
                        iq += .4 * cmath.exp(1j*(side*100*angle - 65/tone*math.cos(tone*angle)))
                    period.extend(struct.pack("<hh", round(30000*iq.real), round(30000*iq.imag)))
                recording.write_bytes(period * 450)
                quality = []
                for enabled in (False, True):
                    config["wbfm"]["splatter_killer"] = str(enabled).lower()
                    ini = folder / "radio.ini"
                    with ini.open("w") as stream:
                        config.write(stream)
                    pcm = folder / "audio.raw"
                    env = dict(os.environ, SDL_AUDIODRIVER="disk", SDL_DISKAUDIOFILE=str(pcm),
                               SDL_DISKAUDIODELAY="21")
                    subprocess.run([WORKER, "--run", "--status-port", "0", "--standard", "WBFM",
                                    "--source", "file", "--config", ini], env=env, check=True,
                                   capture_output=True, timeout=10)
                    audio = array("f")
                    audio.frombytes(pcm.read_bytes())
                    first = next(i for i in range(0, len(audio), 2) if abs(audio[i]) > .01)
                    segment = audio[first+9600:first+19200]
                    self.assertEqual(len(segment), 9600)
                    tone_power = tones(segment, 1000)[0]**2 / 2
                    total = sum(x*x for x in segment[::2]) / (len(segment)//2)
                    quality.append(10*math.log10(tone_power/max(1e-12, total-tone_power)))
                with self.subTest(sides=sides):
                    if sides:
                        self.assertGreater(quality[1], quality[0]+10, quality)
                        self.assertGreater(quality[1], 0, quality)
                    else:
                        self.assertGreater(min(quality), 35, quality)

    def test_live_detector_selection(self):
        # A 40 kHz composite tone is attenuated by the eight-sample FM1 window.
        rate = 240000
        iq = bytearray()
        for n in range(6):
            phase = .2 * math.sin(math.tau*n/6)
            iq.extend(struct.pack("<hh", round(30000*math.cos(phase)), round(30000*math.sin(phase))))
        burst = iq * 20480  # 30 input blocks, just over five telemetry intervals
        for worker in ("wbfm", "wbfm-oirt"):
            with self.subTest(worker=worker), tempfile.TemporaryDirectory() as tmp, socket.socket(
                    socket.AF_INET, socket.SOCK_DGRAM) as sock:
                sock.bind(("127.0.0.1", 0))
                sock.settimeout(4)
                control = Path(tmp, "detector")
                env = dict(os.environ, SDL_AUDIODRIVER="dummy", LINRAD_WBFM_DETECTOR=str(control),
                           LINRAD_DECODER_MONITOR_PORT=str(sock.getsockname()[1]))
                with subprocess.Popen([WORKER, "--decoder-worker="+worker, str(rate), "s16", "0", "--fm1"],
                                      stdin=subprocess.PIPE, env=env) as proc:
                    peaks = []
                    try:
                        for selection in (None, "fm0", "fm1"):
                            if selection:
                                control.write_text(selection)
                            proc.stdin.write(burst)
                            proc.stdin.flush()
                            # The last report in each burst is past the control polling delay.
                            for _ in range(5):
                                peak, = struct.unpack_from("=f", sock.recv(256), -16)
                            peaks.append(peak)
                    finally:
                        proc.stdin.close()
                    self.assertEqual(proc.wait(timeout=5), 0)
                self.assertGreater(peaks[1], 6)
                self.assertGreater(peaks[1], peaks[0]*1.3)
                self.assertAlmostEqual(peaks[0], peaks[2], delta=.05)

    def test_rtp_opus_packet_clock(self):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as receiver:
            receiver.bind(("127.0.0.1", 0))
            receiver.settimeout(1)
            env = dict(os.environ, SDL_AUDIODRIVER="dummy",
                       LINRAD_RTP_OUT=f"127.0.0.1:{receiver.getsockname()[1]}")
            subprocess.run([WORKER, "--decoder-worker=wbfm", "240000", "s16", "50"],
                           input=broadcast(240000, "s16", True), env=env, check=True, timeout=10)
            previous = None
            for _ in range(25):
                packet = receiver.recv(2048)
                version, pt, seq, timestamp, ssrc = struct.unpack_from("!BBHII", packet)
                self.assertEqual((version, pt), (128, 96 if previous else 224))
                self.assertGreater(len(packet), 12)
                if previous:
                    self.assertEqual((seq, timestamp, ssrc),
                                     ((previous[0]+1) % 65536, (previous[1]+960) % 2**32, previous[2]))
                previous = seq, timestamp, ssrc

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
            stereo_peaks = []
            while True:
                try:
                    packet = monitor.recv(256)
                except BlockingIOError:
                    break
                magic, kind, stereo = struct.unpack_from("=III", packet)
                self.assertEqual((magic, kind), (0x4c444d31, 5))
                if stereo:
                    stereo_peaks.append(struct.unpack_from("=ff", packet, -24))
                if not transitions or transitions[-1] != stereo:
                    transitions.append(stereo)
            self.assertEqual(transitions, states)
            # De-emphasis attenuates the 8 kHz right tone more than the 1 kHz left tone.
            self.assertTrue(any(.17 < l < .21 and .06 < r < .09 for l, r in stereo_peaks), stereo_peaks)

    def test_oirt_polar_stereo_with_radiotext(self):
        # Encode a complete 2A RadioText segment and end marker.
        bits = []
        for data, offset in [(0x8203, 0xfc), (0x2000, 0x198),
                             (0x4458, 0x168), (0x210d, 0x1b4)]:
            check = data << 10
            for k in range(25, 9, -1):
                if check & (1 << k):
                    check ^= 0x5b9 << (k - 10)
            block = (data << 10) | (check ^ offset)
            bits.extend((block >> k) & 1 for k in range(25, -1, -1))

        # L=100 Hz exercises the BS.450 shelf, R=8 kHz the upper sideband.
        rate = 240000
        iq = array("h")
        phase, sign, last_half = 0., 1, -1
        def shaped(hz):
            return (1 + .0064j*hz) / (5 + .0064j*hz)
        low, high = shaped(100), shaped(8000)
        for n in range(rate):
            t = math.tau*n/rate
            left, right = cmath.exp(100j*t), cmath.exp(8000j*t)
            carrier = math.cos(31250*t + 1.1)
            mpx = .1*(left.imag + right.imag)
            mpx += (.2 + .1*(low*left - high*right).imag)*carrier
            half = n*2375//rate
            if half != last_half and not half%2 and bits[(half//2)%len(bits)]:
                sign = -sign
            last_half = half
            mpx += .045*sign*(1 if half%2 else -1)*math.sin(57002*t)
            phase += math.tau*50000/rate*mpx
            iq.extend((round(30000*math.cos(phase)), round(30000*math.sin(phase))))

        with tempfile.TemporaryDirectory() as directory, socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            sock.bind(("127.0.0.1", 0))
            sock.setblocking(False)
            pcm = Path(directory, "oirt.raw")
            env = dict(os.environ, SDL_AUDIODRIVER="disk", SDL_DISKAUDIOFILE=str(pcm),
                       SDL_DISKAUDIODELAY="21", LINRAD_DECODER_MONITOR_PORT=str(sock.getsockname()[1]))
            subprocess.run([WORKER, "--decoder-worker=wbfm-oirt", str(rate), "s16", "0"],
                           input=iq.tobytes(), env=env, check=True, timeout=10)
            reports = []
            while True:
                try:
                    reports.append(sock.recv(256))
                except BlockingIOError:
                    break
            self.assertTrue(any(struct.unpack_from("=I", r, 8)[0] == 1 and
                                r[24] == 3 and r[33:36] == b"DX!" for r in reports))
            audio = array("f")
            audio.frombytes(pcm.read_bytes())
            first = next(i for i in range(0, len(audio), 2) if abs(audio[i]) > .02)
            samples = audio[first+19200:first+38400]
            self.assertEqual(len(samples), 19200)
            for hz, wanted in [(100, 0), (8000, 1)]:
                level = tones(samples, hz)
                self.assertGreater(level[wanted], .11)
                self.assertGreater(level[wanted], 20*level[1-wanted])

    def test_channel_strength_after_retune(self):
        with tempfile.TemporaryDirectory() as directory, socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            sock.bind(("127.0.0.1", 0))
            sock.setblocking(False)
            # A complex carrier with constant magnitude at a quarter of the input rate.
            def carrier(amplitude):
                return struct.pack("<8h", amplitude, 0, 0, amplitude, -amplitude, 0, 0, -amplitude) * 36000
            first, second = carrier(16384), carrier(4096)
            Path(directory, "tuned").write_text(f"1 88600000 {len(first)}\n")
            env = dict(os.environ, SDL_AUDIODRIVER="dummy", LINRAD_DECODER_MONITOR_PORT=str(sock.getsockname()[1]))
            subprocess.run([WORKER, "--decoder-worker=wbfm", "240000", "s16", "50", directory],
                           input=first+second, env=env, check=True, timeout=10)
            seen = set()
            while True:
                try:
                    packet = sock.recv(256)
                except BlockingIOError:
                    break
                generation, = struct.unpack_from("=I", packet, 12)
                level, = struct.unpack_from("=f", packet, len(packet)-8)
                self.assertAlmostEqual(level, [-6.02, -18.06][generation], delta=.1)
                seen.add(generation)
            self.assertEqual(seen, {0, 1})

    def test_mpx_deviation_and_rolling_power(self):
        def tone(deviation):
            phase = 0.
            period = bytearray()
            for sample in range(240):
                phase += math.tau * deviation/240000 * math.sin(math.tau*sample/240)
                period.extend(struct.pack("<hh", round(30000*math.cos(phase)), round(30000*math.sin(phase))))
            return period * 1000

        with tempfile.TemporaryFile() as iq, socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            iq.write(tone(82500))
            reference = tone(19000)
            for _ in range(61):
                iq.write(reference)
            iq.seek(0)
            sock.bind(("127.0.0.1", 0))
            sock.settimeout(5)
            env = dict(os.environ, SDL_AUDIODRIVER="disk", SDL_DISKAUDIOFILE=os.devnull,
                       SDL_DISKAUDIODELAY="1", LINRAD_DECODER_MONITOR_PORT=str(sock.getsockname()[1]))
            with subprocess.Popen([WORKER, "--decoder-worker=wbfm", "240000", "s16", "50"],
                                  stdin=iq, env=env) as worker:
                readings = []
                while worker.poll() is None:
                    try:
                        readings.append(struct.unpack_from("=ff", sock.recv(256), -16))
                    except socket.timeout:
                        break
                self.assertEqual(worker.wait(timeout=10), 0)
            self.assertAlmostEqual(readings[2][0], 82.5, delta=.3)
            self.assertAlmostEqual(readings[-2][0], 19., delta=.1)
            self.assertTrue(math.isnan(readings[2][1]))
            power = [db for _, db in readings if math.isfinite(db)]
            self.assertAlmostEqual(power[0], 10*math.log10(((82.5/19)**2+59)/60), delta=.05)
            self.assertAlmostEqual(power[-1], 0., delta=.05)

    def test_in_channel_snr(self):
        rng = random.Random(9581)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            sock.bind(("127.0.0.1", 0))
            sock.setblocking(False)
            env = dict(os.environ, SDL_AUDIODRIVER="dummy", LINRAD_DECODER_MONITOR_PORT=str(sock.getsockname()[1]))
            for target in (6, 18):
                # Rotate a constant-amplitude carrier and add independent Gaussian I/Q noise.
                sigma = 8000 / math.sqrt(2 * 10**(target/10))
                iq = array("h")
                for k in range(96000):
                    phase = math.tau*k/24
                    iq.extend(round(8000*x + rng.gauss(0, sigma)) for x in (math.cos(phase), math.sin(phase)))
                subprocess.run([WORKER, "--decoder-worker=wbfm", "240000", "s16", "50"],
                               input=iq.tobytes(), env=env, check=True, timeout=10)
                levels = []
                while True:
                    try:
                        levels.append(struct.unpack_from("=f", sock.recv(256)[-4:])[0])
                    except BlockingIOError:
                        break
                self.assertGreaterEqual(len(levels), 3)
                # The resampler removes part of the broadband input noise.
                for level in levels:
                    self.assertAlmostEqual(level, target, delta=1.5)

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

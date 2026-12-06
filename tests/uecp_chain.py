"""Loop datv-transmitter file IQ through linrad_dvb and compare UDP datagrams.

Run with python3 tests/uecp_chain.py /path/to/datv-transmitter
"""
import binascii
import configparser
import json
import os
import re
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time

import numpy as np

ROOT = Path(__file__).resolve().parents[1]


def packet(element):
    body = bytes([0, 0, 0, len(element)]) + element
    crc = binascii.crc_hqx(body, 65535) ^ 65535
    wire = bytearray([254])
    for byte in body + crc.to_bytes(2, 'big'):
        wire.extend([253, byte - 253] if byte >= 253 else [byte])
    return bytes(wire) + b'\xff'


def rt(text):
    return bytes([10, 0, 0, len(text)+1, 1]) + text


def port(kind=socket.SOCK_DGRAM):
    with socket.socket(socket.AF_INET, kind) as sock:
        sock.bind(('127.0.0.1', 0))
        return sock.getsockname()[1]


def wait_state(api, state):
    for _ in range(500):
        try:
            status = api.get()
            if status['state'] == state:
                return status
            assert status['state'] != 'error', status
        except ConnectionRefusedError:
            pass
        time.sleep(.025)
    raise RuntimeError(f'Timeout waiting for {state}')


def receive(folder, standard, path):
    config = configparser.ConfigParser(interpolation=None)
    config.read(ROOT / 'linrad-dvb.example.ini')
    config['paths']['iq_file'] = str(ROOT / 'build/iq_file_to_stdout')
    metadata = json.loads(Path(path + '.json').read_text())
    config['file'].update(path=path, input_format='cf32', format='s16',
                          sample_rate=str(metadata['sample_rate']), filter_enabled='false')
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.bind(('127.0.0.1', 0))
        config['renderer'].update(uecp_enabled='true', uecp_port=str(sock.getsockname()[1]))
        ini = folder / 'rx.ini'
        with ini.open('w') as stream:
            config.write(stream)
        env = dict(os.environ, SDL_AUDIODRIVER='dummy')
        pcm = folder/'stereo.raw'
        if standard == 'NICAM-728':
            env.update(SDL_AUDIODRIVER='disk', SDL_DISKAUDIOFILE=str(pcm), SDL_DISKAUDIODELAY='16')
        result = subprocess.run([ROOT/'build/linrad_dvb', '--run', '--status-port', '0',
                        '--standard', standard, '--source', 'file', '--config', ini],
                       env=env, check=True, timeout=30, stderr=subprocess.PIPE, text=True)
        print(result.stderr, end='')
        if standard == 'NICAM-728':
            audio = np.fromfile(pcm, dtype='=i2').reshape(-1, 2)
            # Average 100 ms spectra, tolerating startup silence and playout latency.
            disk_format = re.search(r'format=S16LE channels=2 freq=(\d+)', result.stderr)
            assert disk_format, result.stderr
            window = int(disk_format[1])//10
            windows = audio[:len(audio)//window*window].reshape(-1, window, 2)
            power = (abs(np.fft.rfft(windows, axis=1))**2).mean(axis=0)
            peaks = np.argmax(power[1:], axis=0) + 1
            # SDL playout gaps can shift a peak into the adjacent 10 Hz bin.
            assert np.all(abs(peaks - [100, 500]) <= 1), peaks * 10
            print(f'NICAM-728 stereo peaks: {peaks[0]*10} Hz left, {peaks[1]*10} Hz right', flush=True)
        sock.setblocking(False)
        received = []
        while True:
            try:
                received.append(sock.recv(1024))
            except BlockingIOError:
                return received


def run(transmitter, folder):
    sys.path.insert(0, str(transmitter/'tests'))
    from control_client import ControlClient
    http = port(socket.SOCK_STREAM)
    endpoint = ('127.0.0.1', port())
    api = ControlClient(http)
    tx = subprocess.Popen([transmitter/'build/datv-transmitter', '--port', str(http),
                           '--udp-bind', '127.0.0.1', '--udp-port', str(port()),
                           '--uecp-port', str(endpoint[1]), '--iq-bestand', folder,
                           '--duur', '6', '--control-state', folder/'state.json'], cwd=folder)
    try:
        wait_state(api, 'idle')
        rtp = port()
        assert api.configure(mode='wbfm', output='file', rtp_address='127.0.0.1', rtp_port=rtp)[0] == 200
        pi = bytes.fromhex('01 00 00 fd fe')
        ps = b'\x02\0\0STUDIO A'
        for mode, standard in [('wbfm', 'WBFM-CCIR'), ('wbfm', 'WBFM-OIRT'), ('nicam_728', 'NICAM-728')]:
            assert api.request('rds/', 'PATCH', dict(enabled=True, pi=0xfdfe))[0] == 200
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sender:
                sender.sendto(packet(ps + rt(b'One')), endpoint)
                for _ in range(100):
                    if api.get('rds/')['radiotext'] == 'One':
                        break
                    time.sleep(.01)
                assert api.get('rds/')['ps'] == 'STUDIO A'
                options = {'wbfm_standard': 'oirt' if standard == 'WBFM-OIRT' else 'ccir'}
                assert api.start(mode=mode, **options)[0] == 202
                wait_state(api, 'tx')
                if standard == 'NICAM-728':
                    # Start with silence; repeated payload patterns can mimic a frame sync word.
                    time.sleep(1.0)
                    subprocess.run(['ffmpeg', '-nostdin', '-loglevel', 'error', '-re', '-f', 'lavfi',
                                    '-i', 'aevalsrc=0.1*sin(2*PI*1000*t)|0.1*sin(2*PI*5000*t):s=48000',
                                    '-t', '2', '-c:a', 'libopus', '-b:a', '192k', '-f', 'rtp',
                                    f'rtp://127.0.0.1:{rtp}'], stdout=subprocess.DEVNULL, check=True)
                else:
                    time.sleep(2.5)
                sender.sendto(packet(rt(b'Two')), endpoint)
                if standard == 'NICAM-728':
                    time.sleep(1.0)
                    sender.sendto(packet(rt(b'\r')), endpoint)
                assert wait_state(api, 'idle')['capture_complete']
            received = receive(folder, standard, api.get()['recording'])
            expected = [packet(rt(b'One')), packet(rt(b'Two'))]
            if mode == 'wbfm':
                assert packet(pi) in received and packet(ps) in received, received
                assert len(received) == 4, received
                received = [x for x in received if x not in (packet(pi), packet(ps))]
            else:
                expected.append(packet(rt(b'\r')))
            assert received == expected, received
            print(f'{standard}: exact UECP output verified', flush=True)
    finally:
        tx.terminate()
        tx.wait(timeout=5)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        run(Path(sys.argv[1]).resolve(), Path(tmp))

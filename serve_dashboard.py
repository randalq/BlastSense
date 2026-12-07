"""Local dashboard server with a shared ESP32 reader and bench session capture."""
import argparse
import ipaddress
import json
import threading
import time
from datetime import datetime, timezone
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import blastsense as b


class MotionBridge:
    """Serialize access to the destructive firmware peak endpoint."""
    def __init__(self, address, interval=0.2):
        self.address = address
        self.interval = interval
        self.lock = threading.Lock()
        self.sample = None
        self.seq = 0
        self.updated = 0.0

    def read(self):
        with self.lock:
            now = time.monotonic()
            if self.sample is not None and now - self.updated < self.interval - 1e-9:
                return dict(self.sample)
            try:
                value, source = b.read_peak(self.address)
            except Exception:
                self.sample = None
                raise
            self.updated = time.monotonic()
            self.seq += 1
            self.sample = {'m': value, 'src': source, 'seq': self.seq,
                           'timestamp_s': self.updated}
            return dict(self.sample)


class BenchCapture:
    """Record standardized non-human bench sessions using one shared reader."""
    def __init__(self, bridge, directory, seconds=30):
        self.bridge = bridge
        self.directory = Path(directory)
        self.seconds = seconds
        self.lock = threading.Lock()
        self.sessions = []

    def capture(self, phase):
        if phase not in ('baseline', 'followup'):
            raise ValueError('Invalid session phase')
        if not self.lock.acquire(blocking=False):
            raise RuntimeError('A session is already being recorded')
        try:
            if phase == 'baseline' and self.sessions:
                raise ValueError('Baseline already recorded in this run')
            if phase == 'followup' and not self.sessions:
                raise ValueError('Baseline session required')
            order = len(self.sessions)
            sid = f'B{order}'
            first = self.bridge.read()
            previous = first['seq']
            start = time.monotonic()
            rows = []
            while time.monotonic() - start < self.seconds:
                time.sleep(self.bridge.interval)
                sample = self.bridge.read()
                if sample['src'] != 'mpu':
                    raise ValueError('Sensor-reported data required; capture discarded')
                if sample['seq'] == previous or sample['timestamp_s'] <= start:
                    continue
                previous = sample['seq']
                rows.append((sample['timestamp_s'] - start, sample['m'], sample['src']))
            records = b.make_rows(rows, sid, order, 'wifi_peak', 'BENCH-001', 'bench_motion')
            b.validate(records)
            results, readings = b.analyze_sessions(self.sessions + [records], 'B0')
            b.write_csv(self.directory / f'{sid}_day{order}.csv', b.FIELDS, records)
            b.write_csv(self.directory / 'analysis.csv', b.ANALYSIS_FIELDS, results)
            b.write_csv(self.directory / 'readings.csv', b.FIELDS, readings)
            self.sessions.append(records)
            return {'readings': readings, 'analysis': results, 'sessions': len(self.sessions), 'session_readings': self.sessions}
        finally:
            self.lock.release()


def handler(esp_ip, directory=None, seconds=30):
    bridge = MotionBridge(esp_ip)
    folder = directory or Path('local_data') / datetime.now(timezone.utc).strftime('bench_%Y%m%dT%H%M%S_%fZ')
    capture = BenchCapture(bridge, folder, seconds)

    class DashboardHandler(BaseHTTPRequestHandler):
        def reply(self, status, kind, body):
            self.send_response(status)
            self.send_header('Content-Type', kind)
            self.send_header('Cache-Control', 'no-store')
            self.send_header('X-Content-Type-Options', 'nosniff')
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def json_reply(self, status, data):
            self.reply(status, 'application/json', json.dumps(data, allow_nan=False).encode())

        def do_GET(self):
            if self.path in ('/', '/dashboard-2.html'):
                self.reply(200, 'text/html; charset=utf-8', Path(__file__).with_name('dashboard-2.html').read_bytes())
            elif self.path == '/live-data':
                try:
                    self.json_reply(200, bridge.read())
                except (OSError, ValueError, TypeError):
                    self.json_reply(502, {'error': 'Device unavailable'})
            elif self.path == '/capture-status':
                self.json_reply(200, {'sessions': len(capture.sessions), 'recording': capture.lock.locked()})
            else:
                self.reply(404, 'text/plain', b'Not found')

        def do_POST(self):
            if self.path != '/capture':
                self.json_reply(404, {'error': 'Not found'})
                return
            if self.headers.get('Origin') and self.headers['Origin'] != 'http://' + self.headers.get('Host', ''):
                self.json_reply(403, {'error': 'Origin not allowed'})
                return
            try:
                size = int(self.headers.get('Content-Length', '0'))
                if not 0 < size <= 1024 or self.headers.get_content_type() != 'application/json':
                    raise ValueError('Invalid request')
                request = json.loads(self.rfile.read(size))
                if not isinstance(request, dict):
                    raise ValueError('Invalid request')
                result = capture.capture(request.get('phase'))
                self.json_reply(200, result)
            except (OSError, ValueError, RuntimeError, TypeError) as exc:
                self.json_reply(409, {'error': str(exc)})

    return DashboardHandler


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--host', default='127.0.0.1')
    p.add_argument('--port', type=int, default=8000)
    p.add_argument('--esp-ip', default='192.168.4.1')
    a = p.parse_args()
    ip = ipaddress.IPv4Address(a.esp_ip)
    if not ip.is_private:
        p.error('A private ESP32 address is required')
    server = ThreadingHTTPServer((a.host, a.port), handler(str(ip)))
    print(f'BLASTSENSE dashboard: http://{a.host}:{a.port}')
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()


if __name__ == '__main__':
    main()

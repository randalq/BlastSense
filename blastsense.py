#!/usr/bin/env python3
"""BLASTSENSE motion-session demonstrator. Not a diagnostic tool."""
import argparse
import csv
import glob
import json
import math
import os
import random
import re
import statistics
import time
import urllib.error
import urllib.request
from pathlib import Path

SESS_DIR = Path('sessions')
LINE = re.compile(r'm=([0-9]+(?:\.[0-9]+)?)\s+(mpu|sim)\b')
FIELDS = ['timestamp_s', 'motion_ms2', 'source', 'session_id', 'day', 'acquisition', 'subject_id', 'task']
ANALYSIS_FIELDS = ['session_id', 'day', 'metric', 'baseline', 'current', 'deviation_index', 'alert_level', 'source', 'acquisition', 'subject_id', 'task', 'sample_count', 'duration_s']
BAND, WARN = 0.10, 0.25
REFERENCE_FLOOR = 0.01


def level(ratio):
    if ratio is None:
        return 'Not comparable'
    x = abs(ratio - 1)
    return 'Within demo band' if x <= BAND + 1e-12 else 'Moderate demo deviation' if x <= WARN + 1e-12 else 'Large demo deviation'


def valid_motion(value):
    n = float(value)
    if not math.isfinite(n) or n < 0:
        raise ValueError('Invalid motion value')
    return n


def write_csv(path, fields, rows):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open('w', newline='', encoding='utf-8') as f:
        writer = csv.DictWriter(f, fieldnames=fields, lineterminator='\n')
        writer.writeheader()
        writer.writerows(rows)


def make_rows(raw, session, day, acquisition, subject, task):
    return [dict(timestamp_s=round(t, 3), motion_ms2=valid_motion(m), source=src,
                 session_id=session, day=day, acquisition=acquisition, subject_id=subject, task=task)
            for t, m, src in raw]


def validate(rows):
    if len(rows) < 10:
        raise ValueError('Insufficient readings')
    metadata = ['source', 'session_id', 'day', 'acquisition', 'subject_id', 'task']
    if any(len({r[k] for r in rows}) != 1 for k in metadata):
        raise ValueError('Mixed session metadata or sensor source')
    if rows[0]['source'] not in ('mpu', 'sim') or rows[0]['acquisition'] not in ('wifi_peak', 'usb_serial', 'synthetic'):
        raise ValueError('Invalid acquisition or source')
    if any(not str(rows[0][k]).strip() for k in metadata) or not re.fullmatch(r'[A-Za-z0-9_-]+', str(rows[0]['subject_id'])) or not re.fullmatch(r'[A-Za-z0-9_-]+', str(rows[0]['session_id'])) or not re.fullmatch(r'[A-Za-z0-9_-]+', str(rows[0]['task'])):
        raise ValueError('Invalid session identifiers')
    try:
        day = int(rows[0]['day'])
        if day < 0 or float(rows[0]['day']) != day:
            raise ValueError('Invalid session time index')
    except (ValueError, TypeError):
        raise ValueError('Invalid session time index') from None
    if rows[0]['acquisition'] == 'synthetic' and rows[0]['source'] != 'sim':
        raise ValueError('Synthetic records cannot be sensor records')
    ts = [float(r['timestamp_s']) for r in rows]
    if any(not math.isfinite(t) or t < 0 for t in ts):
        raise ValueError('Invalid timestamps')
    dt = [b-a for a, b in zip(ts, ts[1:])]
    if any(d <= 0 for d in dt) or max(dt) > 3 * statistics.median(dt):
        raise ValueError('Duplicate timestamps or interrupted sampling')
    if ts[-1] - ts[0] < 8:
        raise ValueError('Session duration is too short')
    values = [valid_motion(r['motion_ms2']) for r in rows]
    return values, ts[-1]-ts[0], statistics.median(dt)


def features(v):
    """Descriptive motion features, not validated clinical scores."""
    return {'motion_rms': math.sqrt(sum(x*x for x in v)/len(v)),
            'motion_variability': statistics.pstdev(v),
            'motion_p95': sorted(v)[max(0, math.ceil(.95*len(v))-1)]}


def read_session(path):
    with Path(path).open(newline='', encoding='utf-8-sig') as f:
        r = csv.DictReader(f)
        if not set(FIELDS).issubset(r.fieldnames or []):
            raise ValueError(f'Incompatible session file: {path}')
        return list(r)


_PEAK_PATH = {}


def read_peak(ip):
    """Read one interval peak from the helmet.

    Firmware v18 serves /bridge, a peak counter reserved for this program, so the
    helmet's own page (/data) and dashboard (/live) keep their readings. Older
    firmware (v14, v17) only has /data, which is used as a fallback.
    """
    paths = [_PEAK_PATH[ip]] if ip in _PEAK_PATH else ['/bridge', '/data']
    last = None
    for path in paths:
        try:
            with urllib.request.urlopen(f'http://{ip}{path}', timeout=2) as response:
                d = json.load(response)
        except urllib.error.HTTPError as exc:
            last = exc
            if exc.code == 404 and path == '/bridge':
                continue
            raise
        except ValueError as exc:
            last = exc
            if path == '/bridge':
                continue
            raise
        if not isinstance(d, dict) or d.get('src') not in ('mpu', 'sim') or isinstance(d.get('m'), bool) or not isinstance(d.get('m'), (int,float)):
            raise ValueError('Invalid device response')
        _PEAK_PATH[ip] = path
        return valid_motion(d['m']), d['src']
    raise last


def record(a):
    if a.day < 0 or a.seconds < 10:
        raise ValueError('Non-negative day and at least ten seconds required')
    if not all(re.fullmatch(r'[A-Za-z0-9_-]+', x) for x in (a.session, a.subject, a.task)):
        raise ValueError('Identifiers must contain only letters, numbers, hyphens or underscores')
    path = Path(a.sessions) / f'{a.session}_day{a.day}.csv'
    if path.exists():
        raise ValueError('Session already exists; use a new session ID')
    raw = []
    if a.wifi:
        # Each read resets the device peak. Start a fresh polling interval.
        read_peak(a.wifi)
        start = time.monotonic()
        while time.monotonic()-start < a.seconds:
            time.sleep(.2)
            m, src = read_peak(a.wifi)
            raw.append((time.monotonic()-start, m, src))
        mode = 'wifi_peak'
    else:
        try:
            import serial
        except ImportError as exc:
            raise RuntimeError('USB mode requires pyserial') from exc
        with serial.Serial(a.port, 115200, timeout=1) as ser:
            time.sleep(2)
            ser.reset_input_buffer()
            start = time.monotonic()
            while time.monotonic()-start < a.seconds:
                match = LINE.search(ser.readline().decode(errors='ignore'))
                if match:
                    raw.append((time.monotonic()-start, float(match.group(1)), match.group(2)))
        mode = 'usb_serial'
    rows = make_rows(raw, a.session, a.day, mode, a.subject, a.task)
    validate(rows)
    write_csv(path, FIELDS, rows)
    print(f'Saved {len(rows)} readings: {path}')


def analyze_sessions(sessions, baseline='S0'):
    if not sessions:
        raise ValueError('No session files')
    checked = []
    ids = set()
    for rows in sessions:
        v, duration, period = validate(rows)
        meta = rows[0]
        if meta['session_id'] in ids:
            raise ValueError('Duplicate session ID')
        ids.add(meta['session_id'])
        checked.append((meta, rows, features(v), duration, period))
    checked.sort(key=lambda s: int(s[0]['day']))
    refs = [s for s in checked if s[0]['session_id'] == baseline and int(s[0]['day']) == 0]
    if len(refs) != 1:
        raise ValueError('Explicit day-zero baseline session required')
    ref = refs[0]
    if any(int(s[0]['day']) == 0 and s is not ref for s in checked):
        raise ValueError('Only one day-zero baseline is supported')
    out = []
    for meta, rows, f, duration, period in checked:
        if any(meta[k] != ref[0][k] for k in ('source','acquisition','subject_id','task')):
            raise ValueError('Baseline and follow-up must share subject, task, source and acquisition mode')
        if abs(duration/ref[3]-1) > .20 or abs(period/ref[4]-1) > .20:
            raise ValueError('Baseline and follow-up duration or sampling interval differ')
        for key, b in ref[2].items():
            ratio = f[key]/b if b >= REFERENCE_FLOOR else None
            out.append(dict(session_id=meta['session_id'], day=int(meta['day']), metric=key,
                baseline=round(b,6), current=round(f[key],6), deviation_index='' if ratio is None else round(ratio,6),
                alert_level=level(ratio), source=meta['source'], acquisition=meta['acquisition'],
                subject_id=meta['subject_id'], task=meta['task'], sample_count=len(rows), duration_s=round(duration,3)))
    return out, checked[-1][1]


def analyze(a):
    paths = sorted(glob.glob(str(Path(a.sessions)/'*_day*.csv')))
    output, readings = analyze_sessions([read_session(p) for p in paths], a.baseline)
    directory = Path(a.output)
    write_csv(directory/'analysis.csv', ANALYSIS_FIELDS, output)
    write_csv(directory/'readings.csv', FIELDS, readings)
    print(f'Wrote {len(output)} feature results and {len(readings)} readings to {directory}')


def demo(a):
    folder = Path(a.sessions)
    if folder.exists() and any(folder.glob('*.csv')):
        raise ValueError('Demo directory already contains sessions; use a fresh directory')
    rng = random.Random(3)
    # A scripted trend for UI demonstration; not measured recovery.
    for sid, day, scale in [('S0',0,1.),('S1',1,1.35),('S2',3,1.20),('S3',7,1.08),('S4',14,1.02),('S5',28,1.01)]:
        raw = [(i*.2, round(abs(.3+.2*math.sin(i*.4)+rng.random()*.2)*scale, 3),'sim') for i in range(150)]
        rows = make_rows(raw,sid,day,'synthetic','SIM-001','bench_motion_demo')
        write_csv(folder/f'{sid}_day{day}.csv', FIELDS, rows)
    print('Synthetic sessions created')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='cmd', required=True)
    r = sub.add_parser('record')
    r.add_argument('--port',default='COM3'); r.add_argument('--wifi'); r.add_argument('--session',required=True)
    r.add_argument('--day',type=int,required=True); r.add_argument('--seconds',type=int,default=30)
    r.add_argument('--subject',default='BENCH-001'); r.add_argument('--task',default='bench_motion')
    r.add_argument('--sessions',default='sessions'); r.set_defaults(fn=record)
    z=sub.add_parser('analyze'); z.add_argument('--baseline',default='S0'); z.add_argument('--sessions',default='sessions')
    z.add_argument('--output',default='local_data/output'); z.set_defaults(fn=analyze)
    d=sub.add_parser('demo'); d.add_argument('--sessions',default='demo_sessions'); d.set_defaults(fn=demo)
    args=parser.parse_args()
    try:
        args.fn(args)
    except (ValueError, RuntimeError, OSError) as exc:
        parser.exit(1, f'Error: {exc}\n')


if __name__ == '__main__':
    main()

import csv
import math
import tempfile
import threading
import unittest
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from unittest.mock import patch
import urllib.request
import json

import blastsense as b
import serve_dashboard as s


def session(sid, day, factor=1, source='sim', acquisition='synthetic', subject='SIM-001'):
    return b.make_rows([(i*.2, factor*(.2 if i%2 else .6), source) for i in range(150)], sid, day, acquisition, subject, 'bench_motion_demo')


class AnalysisTests(unittest.TestCase):
    def test_feature_values(self):
        f=b.features([.2,.6]); self.assertAlmostEqual(f['motion_rms'],math.sqrt(.2)); self.assertAlmostEqual(f['motion_variability'],.2); self.assertAlmostEqual(f['motion_p95'],.6)
    def test_ratio_and_threshold(self):
        out,_=b.analyze_sessions([session('S0',0),session('S1',1,1.2)])
        self.assertTrue(all(r['deviation_index']==1.2 for r in out[3:])); self.assertEqual(b.level(.9),'Within demo band');self.assertEqual(b.level(1.25),'Moderate demo deviation')
    def test_reject_mixed_source(self):
        with self.assertRaises(ValueError): b.analyze_sessions([session('S0',0),session('S1',1,source='mpu',acquisition='wifi_peak')])
    def test_reject_different_subject(self):
        with self.assertRaises(ValueError): b.analyze_sessions([session('S0',0),session('S1',1,subject='SIM-002')])
    def test_missing_baseline(self):
        with self.assertRaises(ValueError): b.analyze_sessions([session('S1',1)])
    def test_invalid_reading(self):
        rows=session('S0',0); rows[0]['motion_ms2']=float('nan')
        with self.assertRaises(ValueError): b.validate(rows)
    def test_mixed_capture(self):
        rows=session('S0',0); rows[-1]['source']='mpu'
        with self.assertRaises(ValueError): b.validate(rows)
    def test_duplicate_timestamp(self):
        rows=session('S0',0); rows[3]['timestamp_s']=rows[2]['timestamp_s']
        with self.assertRaises(ValueError): b.validate(rows)
    def test_low_reference(self):
        out,_=b.analyze_sessions([session('S0',0,0),session('S1',1)])
        self.assertTrue(all(r['deviation_index']=='' for r in out))
    def test_generated_exports_match(self):
        p=Path(__file__).parent; files=sorted((p/'demo_sessions').glob('*.csv')); results,rows=b.analyze_sessions([b.read_session(f) for f in files]); self.assertEqual(len(results),18)
        with tempfile.TemporaryDirectory() as tmp:
            a,r=Path(tmp)/'analysis.csv',Path(tmp)/'readings.csv'; b.write_csv(a,b.ANALYSIS_FIELDS,results);b.write_csv(r,b.FIELDS,rows);self.assertEqual(a.read_bytes(),(p/'analysis.csv').read_bytes());self.assertEqual(r.read_bytes(),(p/'readings.csv').read_bytes())

class MockESP(BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200);self.send_header('Content-Type','application/json');self.end_headers();self.wfile.write(b'{"m": 0.82, "src": "mpu"}')
    def log_message(self,*args): pass

class IntegrationTests(unittest.TestCase):
    def test_mock_device_http(self):
        dev=HTTPServer(('127.0.0.1',0),MockESP); t=threading.Thread(target=dev.serve_forever,daemon=True);t.start()
        try:
            self.assertEqual(b.read_peak('127.0.0.1:'+str(dev.server_port)),(.82,'mpu'))
        finally: dev.shutdown();dev.server_close();t.join()
    def test_local_proxy(self):
        with patch.object(b,'read_peak',return_value=(.82,'mpu')):
            dev=HTTPServer(('127.0.0.1',0),s.handler('192.168.4.1')); t=threading.Thread(target=dev.serve_forever,daemon=True);t.start()
            try:
                url='http://127.0.0.1:'+str(dev.server_port)
                with urllib.request.urlopen(url+'/live-data') as f:
                    result=json.load(f);self.assertEqual(result['m'],.82);self.assertEqual(result['src'],'mpu');self.assertEqual(result['seq'],1)
                with urllib.request.urlopen(url+'/') as f:self.assertIn(b'BLASTSENSE Monitoring Dashboard',f.read())
            finally: dev.shutdown();dev.server_close();t.join()

class BridgeTests(unittest.TestCase):
    def test_shared_peak_cache(self):
        with patch.object(b, 'read_peak', return_value=(.75,'mpu')) as read:
            bridge=s.MotionBridge('192.168.4.1', interval=2)
            a=bridge.read(); c=bridge.read()
            self.assertEqual(a,c); self.assertEqual(read.call_count,1)

    def test_new_sample_after_interval(self):
        with patch.object(b,'read_peak',side_effect=[(.75,'mpu'),(.90,'mpu')]):
            bridge=s.MotionBridge('192.168.4.1', interval=0)
            a=bridge.read(); c=bridge.read()
            self.assertEqual(c['seq'],a['seq']+1);self.assertEqual(c['m'],.9)

    def test_reject_capture_without_baseline(self):
        with tempfile.TemporaryDirectory() as tmp:
            capture=s.BenchCapture(s.MotionBridge('192.168.4.1'),tmp)
            with self.assertRaisesRegex(ValueError,'Baseline'): capture.capture('followup')

    def test_capture_baseline_followup_and_export(self):
        class Clock:
            value=0.
            def monotonic(self): return self.value
            def sleep(self,t): self.value+=t
        clock=Clock();phase=[1.]
        def read(address):
            return (phase[0]*(.2 if int(clock.value*5+.01)%2 else .6),'mpu')
        with tempfile.TemporaryDirectory() as tmp, patch.object(s.time,'monotonic',clock.monotonic), patch.object(s.time,'sleep',clock.sleep), patch.object(b,'read_peak',side_effect=read):
            capture=s.BenchCapture(s.MotionBridge('192.168.4.1'),tmp,seconds=10)
            first=capture.capture('baseline');self.assertEqual(first['sessions'],1)
            phase[0]=1.2;clock.value+=1
            second=capture.capture('followup');self.assertEqual(second['sessions'],2)
            self.assertEqual(len(second['analysis']),6)
            self.assertTrue(all(r['source']=='mpu' for r in second['analysis']))
            self.assertTrue((Path(tmp)/'analysis.csv').exists())

    def test_simulated_firmware_capture_refused(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(b,'read_peak',return_value=(.8,'sim')):
            capture=s.BenchCapture(s.MotionBridge('192.168.4.1'),tmp,seconds=10)
            with self.assertRaisesRegex(ValueError,'Sensor-reported'): capture.capture('baseline')
            self.assertEqual(capture.sessions,[])
            self.assertFalse((Path(tmp)/'analysis.csv').exists())

class InterfaceTests(unittest.TestCase):
    def test_invalid_device_payload(self):
        from unittest.mock import MagicMock
        import io
        with patch.object(b.urllib.request,'urlopen',return_value=io.StringIO('[]')):
            with self.assertRaises(ValueError): b.read_peak('192.168.4.1')

    def test_capture_http_response(self):
        sample={'readings':[], 'analysis':[], 'sessions':1}
        with tempfile.TemporaryDirectory() as tmp, patch.object(s.BenchCapture,'capture',return_value=sample) as capture:
            dev=s.ThreadingHTTPServer(('127.0.0.1',0),s.handler('192.168.4.1',tmp));t=threading.Thread(target=dev.serve_forever,daemon=True);t.start()
            try:
                req=urllib.request.Request(f'http://127.0.0.1:{dev.server_port}/capture',data=b'{"phase":"baseline"}',headers={'Content-Type':'application/json'},method='POST')
                with urllib.request.urlopen(req) as f:self.assertEqual(json.load(f),sample)
                capture.assert_called_once_with('baseline')
            finally:dev.shutdown();dev.server_close();t.join()

class Bridge404(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path=='/bridge':
            self.send_response(404);self.end_headers();self.wfile.write(b'Not found');return
        self.send_response(200);self.send_header('Content-Type','application/json');self.end_headers();self.wfile.write(b'{"m": 0.5, "src": "mpu"}')
    def log_message(self,*args): pass

class FirmwareCompatTests(unittest.TestCase):
    def test_older_firmware_falls_back_to_data(self):
        dev=HTTPServer(('127.0.0.1',0),Bridge404); t=threading.Thread(target=dev.serve_forever,daemon=True);t.start()
        try:
            self.assertEqual(b.read_peak('127.0.0.1:'+str(dev.server_port)),(.5,'mpu'))
        finally: dev.shutdown();dev.server_close();t.join()

if __name__=='__main__': unittest.main()

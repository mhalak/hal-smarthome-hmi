"""Synthetic NVS records; no real device data or SDK dependency in CI."""
import sys
from pathlib import Path
import unittest
from zlib import crc32

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tools'))
from live_device_backup import decode_partition, decode_record
from live_mqtt_provision import config_rows, export_yaml

GOOD = dict(wifi_ssid='Example WiFi', wifi_pass='example-password',
            mqtt_uri='mqtts://broker.example:8883', mqtt_user='reader',
            mqtt_pass='example-secret', t_energy='example/energy', hb_ms=30000)
CONNECTION = {k: v for k, v in GOOD.items() if k != 't_energy'}
COMMON = [('hb_ms',7), ('wifi_ssid',33), ('wifi_pass',64), ('mqtt_uri',128),
          ('mqtt_user',64), ('mqtt_pass',64), ('mqtt_cid',33)]


def record(config=GOOD):
    """The current V3 (HLC3) record: one energy update topic."""
    return b'HLC3' + b''.join(str(config.get(k,'')).encode().ljust(n,b'\0') for k,n in COMMON + [('t_energy',96)])


# Older records with one topic per signal (V1: heartbeat and power; V2: plus the phases).
LEGACY = dict(t_hb='example/hb', t0='example/pv', t1='example/grid', t2='example/house',
              t3='example/l1_current', t4='example/l2_current', t5='example/l3_current',
              t6='example/l1_power', t7='example/l2_power', t8='example/l3_power')


def record_legacy(version, config=CONNECTION):
    keys = ('t_hb','t0','t1','t2') + (('t3','t4','t5','t6','t7','t8') if version == 2 else ())
    config = {**LEGACY, **config}
    return (b'HLC1' if version == 1 else b'HLC2') + b''.join(
        str(config.get(k,'')).encode().ljust(n,b'\0') for k,n in COMMON + [(k,96) for k in keys])


def entry(ns, typ, key, data, span=1, chunk=255):
    h = bytes([ns,typ,span,chunk]) + b'\xff'*4 + key.encode().ljust(16,b'\0') + data
    return h[:4] + crc32(h[:4]+h[8:],0xffffffff).to_bytes(4,'little') + h[8:]


def payload(ns, typ, key, value, chunk=255):
    span = 1 + (len(value)+31)//32
    return entry(ns,typ,key,len(value).to_bytes(2,'little')+b'\xff'*2+
                 crc32(value,0xffffffff).to_bytes(4,'little'),span,chunk) + value.ljust((span-1)*32,b'\xff')


def namespace():
    return entry(0,1,'comm',b'\x01'+b'\xff'*7)


def index(value, count=1, start=0, key="live_config"):
    return entry(1,0x48,key,len(value).to_bytes(4,'little')+bytes([count,start])+b'\xff'*2)


def partition(*pages):
    result = bytearray()
    for seq, entries in enumerate(pages):
        data = b''.join(entries)
        h = b'\xfc\xff\xff\xff'+seq.to_bytes(4,'little')+b'\xfe'+b'\xff'*19
        h += crc32(h[4:],0xffffffff).to_bytes(4,'little')
        bitmap = bytearray(b'\xff'*32)
        for i in range(len(data)//32):
            bitmap[i//4] &= ~(1 << ((i%4)*2))
        result.extend(h+bitmap+data+b'\xff'*(4096-64-len(data)))
    return bytes(result).ljust(0x6000,b'\xff')


class DeviceBackupTest(unittest.TestCase):
    def test_record_and_multi_page(self):
        blob = record()
        self.assertEqual(config_rows(decode_record(blob)), config_rows(GOOD))
        image = partition([namespace(),payload(1,0x42,'live_config',blob[:400],0)],
                          [payload(1,0x42,'live_config',blob[400:],1),index(blob,2)])
        cfg = decode_partition(image)
        self.assertEqual(config_rows(cfg), config_rows(GOOD))
        self.assertNotIn(GOOD['mqtt_pass'], export_yaml(cfg))
        self.assertIn(GOOD['mqtt_pass'], export_yaml(cfg, True))

    def test_record_sizes(self):
        self.assertEqual((len(record()), len(record_legacy(1)), len(record_legacy(2))), (493, 781, 1357))

    def test_legacy_records_keep_connection_settings_only(self):
        # Their per-signal topics no longer exist: the energy topic must be entered once.
        for version in (1, 2):
            blob = record_legacy(version)
            decoded = decode_record(blob)
            self.assertEqual(config_rows(decoded), config_rows(CONNECTION))
            self.assertFalse(set(decoded) & set(LEGACY) or 't_energy' in decoded)
            image = partition([namespace(),payload(1,0x42,'live_config',blob[:700],0)],
                              [payload(1,0x42,'live_config',blob[700:],1),index(blob,2)])
            self.assertEqual(config_rows(decode_partition(image)), config_rows(CONNECTION))
            for bad in (blob[:-1], blob + b'\0', b'HLC3' + blob[4:], record()[:4] + blob[4:]):
                with self.assertRaises(ValueError):
                    decode_record(bad)
            bad = bytearray(blob); bad[-1] = 1                       # topic padding still checked
            with self.assertRaises(ValueError):
                decode_record(bytes(bad))
        # Legacy NVS strings with per-signal topics load as connection settings too.
        legacy = [payload(1,0x21,k,str(v).encode()+b'\0')
                  for k,v in {**config_rows(CONNECTION), **LEGACY}.items()]
        self.assertEqual(config_rows(decode_partition(partition([namespace(),*legacy]))), config_rows(CONNECTION))

    def test_legacy_and_record_precedence(self):
        legacy = [payload(1,0x21,k,str(v).encode()+b'\0') for k,v in config_rows(GOOD).items()]
        self.assertEqual(config_rows(decode_partition(partition([namespace(),*legacy]))), config_rows(GOOD))
        blob=record({**GOOD,'wifi_ssid':'New WiFi'})
        self.assertEqual(decode_partition(partition([namespace(),*legacy,payload(1,0x42,'live_config',blob,128),index(blob,start=128)]))['wifi_ssid'],'New WiFi')
        corrupt=record()[:4]+b'X'*(len(record())-4)
        with self.assertRaises(ValueError):
            decode_partition(partition([namespace(),*legacy,payload(1,0x42,'live_config',corrupt,0),index(corrupt)]))

    def test_staged_settings_are_not_exported(self):
        blob = record()
        staged = record(dict(wifi_ssid='Pending WiFi', wifi_pass='pending-secret', hb_ms=30000))
        pending = [payload(1,0x42,'live_pending',staged,0), index(staged,key='live_pending')]
        current = [payload(1,0x42,'live_config',blob,0), index(blob)]
        image = partition([namespace(), *pending, *current])
        self.assertEqual(config_rows(decode_partition(image)), config_rows(GOOD))
        with self.assertRaises(ValueError):
            decode_partition(partition([namespace(), *pending]))
        with self.assertRaises(ValueError):
            decode_partition(partition([namespace(), pending[0], *current]))

    def test_fail_closed(self):
        blob=record()
        good=partition([namespace(),payload(1,0x42,'live_config',blob,0),index(blob)])
        bad=bytearray(good); bad[64+32+32+10]^=1
        for image in (good[:-1],bytes(bad),partition([namespace(),index(blob)]),
                      partition([namespace(),payload(1,0x42,'live_config',blob,0)]),
                      partition([namespace(),payload(1,0x42,'live_config',blob,0),index(blob),index(blob)]),
                      b'\xff'*0x6000):
            with self.subTest(length=len(image)), self.assertRaises(ValueError):
                decode_partition(image)
        for invalid in (blob[:-1],b'HLC2'+blob[4:],blob[:-1]+b'X'):
            with self.assertRaises(ValueError): decode_record(invalid)

    def test_erased_old_blob_and_cli(self):
        import subprocess
        import tempfile
        from live_mqtt_provision import load_config
        old = record({**GOOD, 'wifi_ssid':'Old WiFi'})
        current = record()
        old_entries = payload(1,0x42,'live_config',old,0)+index(old)
        image = bytearray(partition([namespace(),old_entries,
                                     payload(1,0x42,'live_config',current,128),index(current,start=128)]))
        for i in range(1,1+len(old_entries)//32):
            image[32+i//4] &= ~(3 << ((i%4)*2))
        self.assertEqual(config_rows(decode_partition(image)), config_rows(GOOD))
        with tempfile.TemporaryDirectory() as temp:
            src, dest = Path(temp)/'comm.bin', Path(temp)/'backup.yaml'
            src.write_bytes(image)
            cmd = [sys.executable, str(Path(__file__).resolve().parents[3]/'tools/live_device_backup.py'),str(src),str(dest)]
            r = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(r.returncode,0,r.stderr)
            self.assertNotIn(GOOD['mqtt_pass'], dest.read_text()+r.stdout+r.stderr)
            self.assertNotEqual(subprocess.run(cmd, capture_output=True).returncode,0)
            dest.unlink()
            self.assertEqual(subprocess.run(cmd+['--include-secrets'],capture_output=True).returncode,0)
            self.assertEqual(config_rows(load_config(dest)),config_rows(GOOD))
            dest.unlink()
            src.write_bytes(b'\xff'*0x6000)
            r=subprocess.run(cmd,capture_output=True,text=True)
            self.assertNotEqual(r.returncode,0)
            self.assertFalse(dest.exists())

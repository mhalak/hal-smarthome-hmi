"""Prepare a private, versioned configuration import frame or send it to an explicitly armed HMI."""
import argparse
from pathlib import Path
from zlib import crc32

from live_device_backup import FIELDS, decode_record
from live_mqtt_provision import config_rows, load_config, private_path, write_private


def encode_import(config):
    rows = config_rows(config)
    record = b'HLC3' + b''.join(rows.get(key, '').encode('ascii').ljust(width, b'\0')
                               for key, width in FIELDS)
    decode_record(record)
    frame = b'HIM1' + record
    return frame + crc32(frame).to_bytes(4, 'little')


def send_import(device, frame):
    import serial
    port = serial.Serial(port=None, baudrate=115200, write_timeout=3)
    port.dtr = port.rts = False
    port.port = device
    try:
        port.open()
        if port.write(frame) != len(frame):
            raise OSError("Incomplete USB transfer")
    finally:
        port.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('config', type=Path, help='Private complete versioned YAML or legacy JSON')
    parser.add_argument('--port', help='Native USB Serial/JTAG port for an armed device (requires pyserial)')
    parser.add_argument('output', nargs='?', type=Path, help='New private binary import frame (contains credentials)')
    args = parser.parse_args()
    if bool(args.port) == bool(args.output):
        parser.error('Choose exactly one output file or --port')
    try:
        src = private_path(args.config)
        if args.port:
            send_import(args.port, encode_import(load_config(src)))
            print('Frame sent. Verify the panel preview before applying.')
            return
        dest = private_path(args.output)
        if dest.suffix.lower() != '.bin':
            raise ValueError('Expected binary output')
        write_private(dest, encode_import(load_config(src)))
        print('Private import frame prepared; not sent or applied.')
    except (ValueError, OSError, ImportError):
        parser.exit(1, 'Import failed. Check private paths, configuration and optional pyserial port.\n')


if __name__ == '__main__':
    main()

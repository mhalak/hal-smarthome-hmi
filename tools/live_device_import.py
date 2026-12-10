"""Prepare a private, versioned configuration import frame (no USB or flash I/O)."""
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('config', type=Path, help='Private complete versioned YAML or legacy JSON')
    parser.add_argument('output', type=Path, help='New private binary import frame (contains credentials)')
    args = parser.parse_args()
    try:
        src, dest = private_path(args.config), private_path(args.output)
        if dest.suffix.lower() != '.bin':
            raise ValueError('Expected binary output')
        write_private(dest, encode_import(load_config(src)))
        print('Private import frame prepared; not sent or applied.')
    except (ValueError, OSError, UnicodeError):
        parser.exit(1, 'Import preparation failed; check complete configuration and private paths.\n')


if __name__ == '__main__':
    main()

"""Export a private YAML backup from a stable, unencrypted comm_cfg USB readback.

This is a conservative reader, not an NVS recovery tool. Ambiguous or interrupted
writes, damaged pages, unknown records and encrypted partitions fail closed.
"""
import argparse
from pathlib import Path
from zlib import crc32

from live_mqtt_provision import (LEGACY_TOPICS, OPTIONAL, PARTITION_SIZE, config_rows,
                                 export_yaml, private_path, write_private)

COMMON = (('hb_ms', 7), ('wifi_ssid', 33), ('wifi_pass', 64),
          ('mqtt_uri', 128), ('mqtt_user', 64), ('mqtt_pass', 64), ('mqtt_cid', 33))
FIELDS = COMMON + (('t_energy', 96),)          # V3 (HLC3): one energy update topic (#104)
# Older records held one topic per signal; they are read for their connection settings only.
LEGACY_FIELDS = {b'HLC1': COMMON + tuple((k, 96) for k in LEGACY_TOPICS[:4]),
                 b'HLC2': COMMON + tuple((k, 96) for k in LEGACY_TOPICS)}
RECORD_FIELDS = {b'HLC3': FIELDS, **LEGACY_FIELDS}
RECORD_SIZE = {tag: 4 + sum(width for _, width in fields) for tag, fields in RECORD_FIELDS.items()}
PAGE_SIZE = 4096
ENTRY_SIZE = 32


def require(condition):
    if not condition:
        raise ValueError('Unsupported, ambiguous or damaged configuration')


def uint(data):
    return int.from_bytes(data, 'little')


def checksum(data):
    return crc32(data, 0xffffffff)


def unpack_record(data):
    require(RECORD_SIZE.get(bytes(data[:4])) == len(data))
    position = 4
    config = {}
    for key, width in RECORD_FIELDS[bytes(data[:4])]:
        raw = data[position:position+width]
        position += width
        value, terminator, rest = raw.partition(b'\0')
        require(terminator and not any(rest))
        if key in LEGACY_TOPICS:
            continue
        if key == 'hb_ms' or key not in OPTIONAL or value:
            config[key] = value.decode('ascii')
    return config


def decode_record(data):
    config = unpack_record(data)
    config_rows(config)
    return config


def read_blob(chunks, indexes, blobs):
    if blobs:
        require(len(blobs) == 1 and not indexes and not chunks)
        return blobs[0]
    require(len(indexes) == 1)
    index = indexes[0]
    count, start = index[4:6]
    require(count > 0 and start in (0,128) and start+count <= start+127)
    require(set(chunks) == set(range(start,start+count)))
    data = b''.join(chunks[i] for i in range(start,start+count))
    require(len(data) == uint(index[:4]))
    return data


def written_entries(image):
    """ESP-IDF NVS page header, bitmap, entry and payload CRCs (v1/v2)."""
    require(len(image) == PARTITION_SIZE)
    sequences = set()
    active = 0
    for pos in range(0, len(image), PAGE_SIZE):
        page = image[pos:pos+PAGE_SIZE]
        if page == b'\xff' * PAGE_SIZE:
            continue
        state, seq = uint(page[:4]), uint(page[4:8])
        require(state in (0xfffffffe, 0xfffffffc) and page[8] in (0xff, 0xfe))
        active += state == 0xfffffffe
        require(active <= 1 and seq not in sequences and checksum(page[4:28]) == uint(page[28:32]))
        sequences.add(seq)
        bitmap = page[32:64]
        states = [(bitmap[i//4] >> ((i%4)*2)) & 3 for i in range(126)]
        require(1 not in states)
        i = 0
        while i < 126:
            raw = page[64+32*i:64+32*(i+1)]
            if states[i] != 2:
                # Empty slots must really be erased; otherwise an interrupted write
                # could hide a newer record. Erased slots may contain old secrets.
                require(states[i] == 0 or raw == b'\xff'*ENTRY_SIZE)
                i += 1
                continue
            ns, typ, span, chunk = raw[:4]
            require(1 <= span <= 126-i and all(s == 2 for s in states[i:i+span]))
            require(checksum(raw[:4]+raw[8:]) == uint(raw[4:8]))
            key, nul, padding = raw[8:24].partition(b'\0')
            require(key and nul and not any(padding))
            key = key.decode('ascii')
            if typ in (0x21, 0x41, 0x42):
                size = uint(raw[24:26])
                require(size > 0 and span == 1+(size+31)//32)
                data = page[64+32*(i+1):64+32*(i+1)+size]
                require(checksum(data) == uint(raw[28:32]))
            else:
                require(span == 1)
                data = raw[24:32]
            yield ns, typ, key, chunk, data
            i += span


def decode_partition(image):
    entries = list(written_entries(image))
    namespaces = [(key, data[0]) for ns, typ, key, chunk, data in entries
                  if ns == 0 and typ == 1 and chunk == 255]
    require(len(namespaces) == 1 and namespaces[0][0] == 'comm' and 1 <= namespaces[0][1] <= 254)
    comm = namespaces[0][1]
    legacy = {}
    records = {}
    for ns, typ, key, chunk, data in entries:
        if ns == 0:
            require(typ == 1 and key == 'comm' and chunk == 255)
            continue
        require(ns == comm)
        if key in ('live_config', 'live_pending'):
            chunks, indexes, blobs = records.setdefault(key, ({}, [], []))
            if typ == 0x42:
                require(chunk not in chunks)
                chunks[chunk] = data
            elif typ == 0x48:
                require(chunk == 255)
                indexes.append(data)
            elif typ == 0x41:
                require(chunk == 255)
                blobs.append(data)
            else:
                require(False)
        else:
            require(typ == 0x21 and chunk == 255 and key not in legacy and
                    key in {k for k, _ in FIELDS} | set(LEGACY_TOPICS) | {'transport'})
            require(data.endswith(b'\0') and b'\0' not in data[:-1])
            legacy[key] = data[:-1].decode('ascii')
    if 'live_pending' in records:
        # Validate its framing without including unactivated credentials.
        unpack_record(read_blob(*records['live_pending']))
    if 'live_config' in records:
        return decode_record(read_blob(*records['live_config']))
    require(legacy.pop('transport', None) == 'mqtt')
    config_rows(legacy)
    return legacy


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('partition', type=Path, help='Private 0x6000-byte comm_cfg readback')
    parser.add_argument('output', type=Path, help='New private YAML file')
    parser.add_argument('--include-secrets', action='store_true')
    args = parser.parse_args()
    try:
        src, dest = private_path(args.partition), private_path(args.output)
        require(dest.suffix.lower() in ('.yaml','.yml'))
        with src.open('rb') as f:
            image = f.read(PARTITION_SIZE+1)
        config = decode_partition(image)
        write_private(dest, export_yaml(config, args.include_secrets).encode('utf-8'))
        print('Private device YAML backup generated (not flashed).')
    except (ValueError, OSError, UnicodeError):
        parser.exit(1, 'Backup failed; check the private paths and stable comm_cfg readback.\n')


if __name__ == '__main__':
    main()

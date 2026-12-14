#!/usr/bin/env python3
"""Identify a matching local PE/PDB and index public UI symbols (no code export)."""
import argparse
import json
import struct
import uuid
from pathlib import Path


def unpack(fmt, data, offset=0):
    return struct.unpack_from('<' + fmt, data, offset)


def pdb_streams(data):
    if not data.startswith(b'Microsoft C/C++ MSF 7.00'):
        raise ValueError('Expected an MSF 7.0 PDB')
    block, _, count, directory_bytes, _, map_block = unpack('6I', data, 32)
    if block not in (512, 1024, 2048, 4096, 8192) or count * block > len(data):
        raise ValueError('Invalid MSF block table')
    def read_blocks(ids, size):
        if any(i >= count for i in ids):
            raise ValueError('MSF block index out of bounds')
        return b''.join(data[i * block:(i + 1) * block] for i in ids)[:size]
    n = (directory_bytes + block - 1) // block
    ids = unpack(f'{n}I', data, map_block * block)
    directory = read_blocks(ids, directory_bytes)
    streams, = unpack('I', directory)
    sizes = unpack(f'{streams}I', directory, 4)
    cursor = 4 + 4 * streams
    result = []
    for size in sizes:
        if size == 0xffffffff:
            result.append(None)
            continue
        n = (size + block - 1) // block
        ids = unpack(f'{n}I', directory, cursor)
        cursor += n * 4
        result.append(read_blocks(ids, size))
    return result


def pe_debug(data):
    if data[:2] != b'MZ':
        raise ValueError('Expected a PE executable')
    pe, = unpack('I', data, 0x3c)
    if data[pe:pe + 4] != b'PE\0\0':
        raise ValueError('Invalid PE signature')
    n, = unpack('H', data, pe + 6)
    size, = unpack('H', data, pe + 20)
    opt = pe + 24
    magic, = unpack('H', data, opt)
    dirs = opt + (112 if magic == 0x20b else 96)
    sections = [unpack('IIII', data, opt + size + 40*i + 8) for i in range(n)]
    def raw(rva):
        for virtual_size, va, raw_size, offset in sections:
            if va <= rva < va + min(raw_size, max(virtual_size, raw_size)):
                return offset + rva - va
        raise ValueError('Debug RVA not backed by a section')
    rva, length = unpack('II', data, dirs + 6 * 8)
    for offset in range(raw(rva), raw(rva) + length, 28):
        kind, length, _, ptr = unpack('IIII', data, offset + 12)
        if kind == 2 and data[ptr:ptr + 4] == b'RSDS' and length >= 24:
            return uuid.UUID(bytes_le=data[ptr+4:ptr+20]), unpack('I', data, ptr+20)[0], sections
    raise ValueError('No CodeView RSDS entry')


def inspect(exe, pdb, limit):
    guid, age, sections = pe_debug(exe.read_bytes())
    streams = pdb_streams(pdb.read_bytes())
    pdb_guid = uuid.UUID(bytes_le=streams[1][12:28])
    pdb_age, = unpack('I', streams[1], 8)
    if (guid, age) != (pdb_guid, pdb_age):
        raise ValueError('PE and PDB GUID/age do not match')
    index, = unpack('H', streams[3], 20)
    symbols = streams[index]
    names = ('UIControl', 'UIComponent', 'UIAnimation', 'UIPropertyBag',
             'UiExpression', 'UIRender', 'UIControlFactory', 'Font')
    counts = dict.fromkeys(names, 0)
    examples = []
    total = 0
    cursor = 0
    while cursor + 4 <= len(symbols):
        length, kind = unpack('HH', symbols, cursor)
        end = cursor + 2 + length
        if length < 2 or end > len(symbols):
            raise ValueError('Malformed CodeView record')
        if kind == 0x110e and length >= 12:
            total += 1
            _, offset, segment = unpack('IIH', symbols, cursor+4)
            name = symbols[cursor+14:end].split(b'\0', 1)[0].decode('utf-8', 'replace')
            matching = [key for key in names if key.lower() in name.lower()]
            for key in matching:
                counts[key] += 1
            if matching and len(examples) < limit and 0 < segment <= len(sections):
                examples.append({'symbol': name, 'rva': hex(sections[segment-1][1]+offset)})
        cursor = end
    return {'matching': True, 'guid': str(guid), 'age': age, 'public_symbols': total,
            'substring_matches': counts, 'examples': examples}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('exe', type=Path)
    parser.add_argument('pdb', type=Path)
    parser.add_argument('--examples', type=int, default=0)
    args = parser.parse_args()
    print(json.dumps(inspect(args.exe, args.pdb, max(0, args.examples)), indent=2))


if __name__ == '__main__':
    main()

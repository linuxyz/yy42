"""Inspect PE file/section sizes and direct DLL imports, without third-party packages."""
from pathlib import Path
import argparse
import hashlib
import json
import struct


def inspect(path):
    path = Path(path).resolve()
    data = path.read_bytes()
    if data[:2] != b'MZ':
        raise ValueError(f'Not PE: {path}')
    pe = struct.unpack_from('<I', data, 0x3c)[0]
    if data[pe:pe+4] != b'PE\0\0':
        raise ValueError(f'Bad PE signature: {path}')
    machine, count, _, symbols, symbol_count, optional_size, _ = struct.unpack_from('<HHIIIHH', data, pe+4)
    optional = pe+24
    magic = struct.unpack_from('<H', data, optional)[0]
    if magic not in (0x10b, 0x20b):
        raise ValueError(f'Unsupported optional header: {magic}')
    strings = symbols+symbol_count*18 if symbols else 0
    string_size = struct.unpack_from('<I', data, strings)[0] if strings and strings+4 <= len(data) else 0
    sections = []
    for i in range(count):
        at = optional+optional_size+i*40
        name = data[at:at+8].split(b'\0')[0].decode('ascii')
        if name.startswith('/') and strings:
            offset = strings+int(name[1:])
            name = data[offset:data.index(b'\0', offset)].decode('ascii')
        virtual_size, address, raw_size, raw_offset = struct.unpack_from('<IIII', data, at+8)
        sections.append({'name': name, 'virtual_size': virtual_size, 'rva': address,
                         'disk_bytes': raw_size, 'file_offset': raw_offset})

    def rva_offset(rva):
        for section in sections:
            if section['rva'] <= rva < section['rva']+max(section['virtual_size'], section['disk_bytes']):
                return section['file_offset']+rva-section['rva']
        raise ValueError(f'Unmapped RVA: {rva}')

    directories = optional+(112 if magic == 0x20b else 96)
    imports_rva, _ = struct.unpack_from('<II', data, directories+8)
    imports = []
    if imports_rva:
        offset = rva_offset(imports_rva)
        while any(data[offset:offset+20]):
            name_rva = struct.unpack_from('<I', data, offset+12)[0]
            name_at = rva_offset(name_rva)
            imports.append(data[name_at:data.index(b'\0', name_at)].decode('ascii'))
            offset += 20
    stack_format, stack_at = ('<QQ', optional+72) if magic == 0x20b else ('<II', optional+72)
    reserve, commit = struct.unpack_from(stack_format, data, stack_at)
    debug = sum(section['disk_bytes'] for section in sections if section['name'].startswith('.debug'))
    return {'path': str(path), 'sha256': hashlib.sha256(data).hexdigest(), 'bytes': len(data),
            'machine': hex(machine), 'debug_bytes': debug,
            'coff_symbols': symbol_count, 'coff_symbol_bytes': symbol_count*18,
            'coff_string_bytes': string_size, 'stack_reserve': reserve, 'stack_commit': commit,
            'image_virtual_bytes': struct.unpack_from('<I', data, optional+56)[0],
            'imports': imports, 'sections': sections}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('paths', nargs='+', type=Path)
    parser.add_argument('--report', type=Path)
    args = parser.parse_args()
    result = [inspect(path) for path in args.paths]
    for item in result:
        print(f"{Path(item['path']).name}: {item['bytes']:,} bytes; "
              f"DWARF {item['debug_bytes']:,}; imports: {', '.join(item['imports'])}")
    if args.report:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(result, indent=2), encoding='utf-8')


if __name__ == '__main__':
    main()

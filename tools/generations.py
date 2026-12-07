"""Archive a named, immutable compiler generation with its sources and runtime."""
from pathlib import Path
import argparse
import hashlib
import json
import re
import shutil
import zipfile

ROOT = Path(__file__).resolve().parents[1]


def source_files():
    for folder in ('g0', 'cmake', 'g1', 'lib', 'tools', 'tests', 'examples', 'editors', 'third_party', 'docs'):
        for path in sorted((ROOT / folder).rglob('*')):
            if path.is_file() and '__pycache__' not in path.parts:
                yield path
    for name in ('README.md', 'NFR-Y0.md', 'NFR-Y1.md', 'AGENT-y1.md', 'CMakeLists.txt', '.clang-format'):
        path=ROOT/name
        if path.is_file():yield path


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def write_metadata(binary):
    hashes = {path.relative_to(ROOT).as_posix(): sha256(path) for path in source_files()}
    data = {'generation': 'g0', 'language': 'y1', 'implementation': 'C11', 'kind': 'interpreter',
            'binary': binary.name, 'binary_sha256': sha256(binary), 'sources': hashes}
    compiler=binary.with_name('y1-g0c'+binary.suffix)
    if compiler.is_file():
        data['compiler']={'binary':compiler.name,'sha256':sha256(compiler),'backend':'C11'}
        data['native_sdk']={path.name:sha256(path) for path in sorted(binary.parent.glob('liby1_*.a'))}
    (binary.parent / 'generation.json').write_text(json.dumps(data, indent=2), encoding='utf-8')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('name', help='Unique snapshot name, e.g. g0-repl-r1')
    source_group = parser.add_mutually_exclusive_group(required=True)
    source_group.add_argument('--binary', type=Path)
    source_group.add_argument('--directory', type=Path, help='Stage directory, including a Y1 entry and pinned host')
    args = parser.parse_args()
    if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_.-]*', args.name):
        parser.error('Snapshot name must contain only letters, digits, underscore, dot or hyphen')
    binary = args.binary.resolve(strict=True) if args.binary else None
    directory = args.directory.resolve(strict=True) if args.directory else None
    if directory and (not directory.is_dir() or any((directory/name).exists() for name in ('source.zip', 'manifest.json'))):
        parser.error('Stage directory must be a directory without reserved source.zip/manifest.json names')
    target = ROOT / 'build' / 'generations' / args.name
    if target.exists():
        parser.error(f'Snapshot already exists and will not be overwritten: {target}')
    target.mkdir(parents=True)
    with zipfile.ZipFile(target / 'source.zip', 'w', zipfile.ZIP_DEFLATED) as archive:
        for path in source_files():
            archive.write(path, path.relative_to(ROOT).as_posix())
    if directory:
        for path in directory.iterdir():
            if path.is_dir():
                shutil.copytree(path, target / path.name)
            else:
                shutil.copy2(path, target / path.name)
    else:
        shutil.copy2(binary, target / binary.name)
        for path in binary.parent.glob('*.dll'):
            shutil.copy2(path, target / path.name)
        if (binary.parent / 'lib').is_dir():
            shutil.copytree(binary.parent / 'lib', target / 'lib')
        if (binary.parent / 'generation.json').is_file():
            shutil.copy2(binary.parent / 'generation.json', target / 'build-generation.json')
    hashes = {path.relative_to(target).as_posix(): sha256(path)
              for path in sorted(target.rglob('*')) if path.is_file()}
    (target / 'manifest.json').write_text(json.dumps(hashes, indent=2), encoding='utf-8')
    print(target)


if __name__ == '__main__':
    main()

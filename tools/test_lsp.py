"""Exercise the C11 language server over its stdio protocol."""
import argparse
import json
import os
from pathlib import Path
import queue
import re
import subprocess
import threading
import uuid

ROOT = Path(__file__).resolve().parents[1]


def read_messages(stream, inbox):
    try:
        while line := stream.readline():
            headers = {}
            while line != b'\r\n':
                key, value = line.rstrip(b'\r\n').split(b':', 1)
                headers[key.lower()] = value
                line = stream.readline()
            inbox.put(json.loads(stream.read(int(headers[b'content-length']))))
    except Exception as error:
        inbox.put(error)


def main():
    suffix = '.exe' if os.name == 'nt' else ''
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--server', type=Path, default=ROOT / 'build/g0' / ('y1-lsp' + suffix))
    args = parser.parse_args()
    server = args.server.resolve()
    cli = server.with_name('y1-g0' + suffix)
    work = ROOT / 'build/tests' / ('lsp-' + uuid.uuid4().hex[:10]) / '源码 space'
    work.mkdir(parents=True)
    entry = work / 'app.y1'
    dependency = work / 'config.y1'
    unsaved = work / 'generated.y0'
    broken = work / '错误 in module.y1'
    text = ('// coding: utf-8\r\nimport ./config as cfg;\r\n'
            'fn mutate(i32[*] items) {}\r\nstr pad = "😀"; mutate(cfg.items);\r\n'
            'out("the language server must not run this");\r\n')
    disk = b'i32[*] items = [1];\n'
    readonly = 'const i32[*] items = [1];\n'
    entry.write_bytes(text.encode())
    dependency.write_bytes(disk)

    child = subprocess.Popen([server, '--stdio'], stdin=subprocess.PIPE,
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    inbox = queue.Queue()
    threading.Thread(target=read_messages, args=(child.stdout, inbox), daemon=True).start()

    def send(method, params=None, request=None):
        message = {'jsonrpc': '2.0', 'method': method}
        if params is not None:
            message['params'] = params
        if request is not None:
            message['id'] = request
        payload = json.dumps(message, ensure_ascii=False).encode('utf-8')
        child.stdin.write(f'Content-Length: {len(payload)}\r\n\r\n'.encode() + payload)
        child.stdin.flush()

    def receive(criteria):
        while True:
            try:
                item = inbox.get(timeout=20)
            except queue.Empty as error:
                raise AssertionError('timed out waiting for LSP response') from error
            if isinstance(item, Exception):
                raise item
            if criteria(item):
                return item

    def diagnostics(path, version):
        notification = receive(lambda item: item.get('method') == 'textDocument/publishDiagnostics'
                               and item['params']['uri'] == path.as_uri()
                               and item['params'].get('version') == version)
        return notification['params']['diagnostics']

    def opened(path, content, version=1):
        send('textDocument/didOpen', {'textDocument': {
            'uri': path.as_uri(), 'text': content, 'version': version,
            'languageId': path.suffix[1:]}})

    def changed(path, version, content):
        send('textDocument/didChange', {'textDocument': {'uri': path.as_uri(), 'version': version},
                                       'contentChanges': [{'text': content}]})

    try:
        send('initialize', {'capabilities': {}}, request=1)
        reply = receive(lambda item: item.get('id') == 1)
        assert reply['result']['capabilities']['positionEncoding'] == 'utf-16'
        assert reply['result']['capabilities']['textDocumentSync']['change'] == 1
        send('initialized', {})
        opened(entry, text)
        assert diagnostics(entry, 1) == []

        opened(dependency, readonly)
        failed = diagnostics(entry, 1)
        assert len(failed) == 1 and failed[0]['code'] == 'E0122', failed
        assert failed[0]['severity'] == 1 and dependency.read_bytes() == disk

        # Compare against the same snapshot passed through the ordinary checker.
        dependency.write_bytes(readonly.encode())
        try:
            command = subprocess.run([cli, '--check', entry], capture_output=True,
                                     encoding='utf-8', timeout=20)
        finally:
            dependency.write_bytes(disk)
        assert command.returncode == 1, command.stderr
        match = re.search(r':(\d+):(\d+): error: \[E0122\]', command.stderr)
        assert match, command.stderr
        line, column = map(int, match.groups())
        start = len(text.splitlines()[line - 1][:column - 1].encode('utf-16-le')) // 2
        assert start > column - 1, 'exercise a supplementary Unicode character before the error'
        span = failed[0]['range']
        assert span['start'] == {'line': line - 1, 'character': start}, span
        assert span['end']['character'] > start, span

        changed(dependency, 2, disk.decode())
        assert diagnostics(entry, 1) == []

        warning = ('fn grow(const i32[] seen, i32[*] values) { values.append(1); out(seen.len); }\n'
                   'i32[*] items; grow(items, items);\n')
        changed(entry, 2, warning)
        items = diagnostics(entry, 2)
        assert len(items) == 1 and items[0]['code'] == 'W0110' and items[0]['severity'] == 2, items

        changed(entry, 3, 'import ./generated;\n')
        assert diagnostics(entry, 3)[0]['code'] == 'E1101'
        opened(unsaved, 'i32 value=42;\n')
        assert diagnostics(entry, 3) == [] and not unsaved.exists()
        send('textDocument/didClose', {'textDocument': {'uri': unsaved.as_uri()}})
        assert diagnostics(entry, 3)[0]['code'] == 'E1101'

        broken.write_bytes(b'fn bad(i32 arg { }\n')
        changed(entry, 4, '// coding: utf-8\nimport "./错误 in module" as imported;\n')
        imported = diagnostics(broken, None)
        assert len(imported) == 1 and imported[0]['code'] == 'E0001', imported
        opened(broken, 'i32 value=42;\n')
        assert diagnostics(broken, 1) == []
        send('textDocument/didClose', {'textDocument': {'uri': entry.as_uri()}})
        assert diagnostics(entry, None) == []

        send('textDocument/hover', {}, request='unsupported')
        assert receive(lambda item: item.get('id') == 'unsupported')['error']['code'] == -32601
        send('shutdown', request=2)
        assert receive(lambda item: item.get('id') == 2)['result'] is None
        send('exit')
        assert child.wait(timeout=20) == 0
        assert not child.stderr.read()
    finally:
        if child.poll() is None:
            child.kill()
            child.wait(timeout=10)
        child.stdin.close()
        child.stdout.close()
        child.stderr.close()
    print('LSP diagnostics, unsaved imports, UTF-16 ranges and shutdown passed')


if __name__ == '__main__':
    main()

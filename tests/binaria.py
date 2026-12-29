"""Compare synthetic binary files through the public MCP stdio entry point."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

exe = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    a, b = root / 'a.bin', root / 'b.bin'

    def call(name, error=False, **args):
        req = dict(id=1, jsonrpc='2.0', method='tools/call',
                   params=dict(name=name, arguments=args))
        raw = subprocess.check_output([exe], cwd=root, timeout=10,
                                      input=(json.dumps(req) + '\n').encode())
        result = json.loads(raw)['result']
        assert bool(result.get('isError')) == error
        if not error:
            return json.loads(result['content'][0]['text'])

    def compare(left, right, **opts):
        a.write_bytes(left)
        b.write_bytes(right)
        result = call('compare_files', pathA=a.name, pathB=b.name, **opts)
        limit = int(opts.get('maxBytes', opts.get('limit', 1048576)))
        size = max(len(left), len(right))
        n = min(size, limit)
        differences = [i for i in range(n) if left[i:i+1] != right[i:i+1]]
        assert result == dict(sizeA=len(left), sizeB=len(right), scannedBytes=n,
                              diffBytes=len(differences), complete=n == size,
                              firstDiffOffset=differences[0] if differences else -1,
                              identical=n == size and left == right), result

    for cap in [0, 1, 4, 5, 6]:
        compare(b'abc\0x', b'abc\0y', maxBytes=cap)
    compare(b'', b'', maxBytes=0)
    compare(b'', b'abc', maxBytes=2)
    compare(b'abc', b'ab', maxBytes=2)
    compare(b'abcdef', b'ax', limit='4')
    compare(b'abc', b'abc', maxBytes=1)
    compare(b'abc', b'abc')
    prefix = bytes(range(256)) * 256
    compare(prefix + b'01', prefix + b'23')
    prefix *= 16
    compare(prefix + b'x', prefix + b'y')
    compare(prefix + b'x', prefix + b'y', maxBytes=len(prefix) + 1)
    a.write_bytes(b'abc\0abc')
    assert call('find_strings', path=a.name, substring='abc', maxResults=0) == []
    assert call('find_strings', path=a.name, substring='abc', limit='1') == [
        dict(offset=0, text='abc')]
    assert len(call('find_strings', path=a.name, substring='abc')) == 2
    for invalid in ['missing.bin', '.']:
        call('compare_files', error=True, pathA=a.name, pathB=invalid, maxBytes=0)
print('Binaria MCP comparison, exact counts and result limits OK')

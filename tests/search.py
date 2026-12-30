"""Exercise the public MCP protocol using only disposable synthetic files."""
import json
from contextlib import contextmanager
from pathlib import Path
import subprocess
import sys
import tempfile

exe = Path(sys.argv[1]).resolve()


@contextmanager
def server(index):
    with subprocess.Popen([exe, '--index-file', index], cwd=index.parent,
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc:
        def call(name, error=False, **args):
            req = dict(jsonrpc='2.0', id=1, method='tools/call',
                       params=dict(name=name, arguments=args))
            proc.stdin.write((json.dumps(req, ensure_ascii=False) + '\n').encode())
            proc.stdin.flush()
            result = json.loads(proc.stdout.readline().decode())['result']
            assert result.get('isError', False) == error, name
            return result['content'][0]['text']

        try:
            yield call
        finally:
            proc.stdin.close()
            assert proc.wait(timeout=10) == 0


with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    a, b = root / "中文 A's", root / "中文 A's2"
    a.mkdir()
    b.mkdir()
    index = a / 'search-index.json'
    doc = a / '内容.txt'
    doc.write_text('alpha alpha ' + '中文' * 60, encoding='utf8')
    (a / 'second.md').write_text('keepmarkdown')
    (b / 'other.txt').write_text('isolated')
    with server(index) as call:
        call('index_dir', error=True)
        call('index_dir', dir=str(b))
        call('index_dir', dir=str(a))
        before = json.loads(call('search', q='alpha'))
        assert len(before) == 1 and len(before[0]['snippet'].encode()) == 159
        call('index_dir', dir=str(a))
        assert json.loads(call('search', q='alpha')) == before
        assert call('stats').startswith('Documents: 3,')
        assert json.loads(call('search', q='中文'))[0]['title'] == doc.name
    original = index.read_bytes()
    assert json.loads(original)['index']['alpha'][0]['f'] == 2
    doc.write_text('beta')
    with server(index) as call:
        assert json.loads(call('search', q='alpha')) == before
        assert call('stats').startswith('Documents: 3,')
        conflict = index.with_suffix('.json.tmp')
        conflict.write_text('blocked')
        call('index_dir', dir=str(a), error=True)
        assert index.read_bytes() == original and conflict.read_text() == 'blocked'
        assert json.loads(call('search', q='alpha')) == before
        conflict.unlink()
        call('index_dir', dir=str(a), exts='.txt')
        assert call('search', q='alpha').startswith('No matches')
        assert len(json.loads(call('search', q='beta'))) == 1
        doc.unlink()
        call('index_dir', dir=str(a), exts='.txt')
        assert call('search', q='beta').startswith('No matches')
    with server(index) as call:
        assert call('stats').startswith('Documents: 2,')
        for term in ['isolated', 'keepmarkdown']:
            assert len(json.loads(call('search', q=term))) == 1
        doc.write_bytes(b'\xff')
        old = index.read_bytes()
        call('index_dir', dir=str(a), error=True)
        assert index.read_bytes() == old
        doc.unlink()
        index.write_bytes(b'external change')
        call('index_dir', dir=str(b), error=True)
        assert index.read_bytes() == b'external change'
    for bad in [b'{', b'{}', b'{"docs":{},"index":{"xx":[{"f":1,"id":"missing"}]}}',
                original.replace(b'"f":2', b'"f":0'), b'[' * 10000]:
        index.write_bytes(bad)
        with server(index) as call:
            call('stats', error=True)
            call('forget_dir', dir=str(b), error=True)
            call('search', q='alpha', error=True)
            call('index_dir', dir=str(b), error=True)
            assert index.read_bytes() == bad
    legacy = b'{"docs":{"a.txt":{"id":"a.txt","path":"a.txt","snippet":"old","title":"a.txt"}},"index":{"old":[{"f":1,"id":"a.txt"}]}}'
    index.write_bytes(legacy)
    with server(index) as call:
        assert json.loads(call('search', q='old'))[0]['snippet'] == 'old'
        call('index_dir', dir=str(b), error=True)
        call('forget_dir', dir=str(b), error=True)
        assert index.read_bytes() == legacy
print('Search MCP refresh, isolation, UTF-8, restart and rollback OK')

with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    parent = root / '笔记 A'
    child = parent / 'child'
    neighbor = root / '笔记 A2'
    child.mkdir(parents=True)
    neighbor.mkdir()
    index = root / 'search-index.json'
    files = {parent / 'a.txt': 'parentword shared', parent / 'b.md': 'markdown',
             child / 'c.txt': 'childword shared', neighbor / 'other.txt': 'otherword shared shared'}
    for path, text in files.items():
        path.write_text(text)
    with server(index) as call:
        call('index_dir', dir=str(root))
        saved = index.read_bytes()
        doc = Path(json.loads(call('search', q='parentword'))[0]['path'])
        target = doc.parent
        call('forget_dir', error=True)
        for path in ['', '.', 'child', target.anchor, str(target / '..'), 'a\0b']:
            call('forget_dir', dir=path, error=True)
        call('forget_dir', dir=str(target), exts='.txt', error=True)
        conflict = index.with_suffix('.json.tmp')
        conflict.write_text('keep')
        for path in [doc, target.with_name('笔记 a'), target / 'absent']:
            assert call('forget_dir', dir=str(path)).startswith('Removed 0 ')
        call('forget_dir', dir=str(target), error=True)
        assert call('stats').startswith('Documents: 4,')
        assert index.read_bytes() == saved and conflict.read_text() == 'keep'
        conflict.unlink()
        if sys.platform != 'win32':
            alias = root / 'alias'
            alias.symlink_to(parent, target_is_directory=True)
            assert call('forget_dir', dir=str(alias)).startswith('Removed 0 ')
        assert call('forget_dir', dir=str(target / 'child')).startswith('Removed 1 ')
        assert call('search', q='childword').startswith('No matches')
        assert len(json.loads(call('search', q='parentword'))) == 1
        assert all(p.read_text() == text for p, text in files.items())
        call('index_dir', dir=str(child))
        parent.rename(root / 'moved')
        assert call('forget_dir', dir=str(target) + '/./').startswith('Removed 3 ')
        assert call('forget_dir', dir=str(target)).startswith('Removed 0 ')
    with server(index) as call:
        assert call('stats').startswith('Documents: 1,')
        for word in ['childword', 'parentword', 'markdown']:
            assert call('search', q=word).startswith('No matches')
        retained = json.loads(call('search', q='shared'))
        assert len(retained) == 1 and retained[0]['title'] == 'other.txt'
        assert json.loads(index.read_bytes())['index']['shared'] == [
            dict(id=retained[0]['path'], f=2)]
        index.write_bytes(saved)
        call('forget_dir', dir=str(neighbor), error=True)
        assert index.read_bytes() == saved and call('stats').startswith('Documents: 1,')
print('Search MCP forget_dir scope, persistence, no-op and rollback OK')

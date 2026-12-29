const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { execFileSync, spawnSync } = require('node:child_process');

const root = path.resolve(__dirname, '..');
const tmp = fs.mkdtempSync(path.join(root, "工具 O'Brien "));
const names = ['pocket-search', 'pocket-binaria', 'pocket-convert'];
const read = file => fs.readFileSync(path.join(tmp, file), 'utf8');
const generate = () => spawnSync(process.execPath, ['.\\generate-bundle.cjs', '.'],
  { cwd: tmp, encoding: 'utf8', timeout: 15000 });

const assets = ['package.json', 'docs/DETAIL.md', 'icon.svg', 'locale/zh-CN.json'];
try {
  for (const file of [...assets.map(f => 'bundle/' + f), 'bundle/cordis.patch.yml', 'generate-bundle.cjs', ...names.map(n => n + '.exe'),
    ...fs.readdirSync(root).filter(f => f.endsWith('.dll'))]) {
    const dest = path.join(tmp, file);
    fs.mkdirSync(path.dirname(dest), { recursive: true });
    fs.copyFileSync(path.join(root, file), dest);
  }
  const template = read('bundle/cordis.patch.yml');
  const result = generate();
  assert.equal(result.status, 0, result.stderr);
  const expected = template.replace(/@@([^@]+)@@/g, (_, file) =>
    path.join(tmp, file).replaceAll("'", "''"));
  const patch = 'bundle.local/cordis.patch.yml';
  assert.equal(read(patch), expected);
  assert.ok(expected.includes("args: ['--index-file', '" +
    path.join(tmp, 'search-index.json').replaceAll("'", "''") + "']"));
  for (const file of assets) {
    assert.equal(read('bundle.local/' + file), read('bundle/' + file));
  }

  const index = path.join(tmp, 'search-index.json');
  assert.ok(!fs.existsSync(index));
  for (const name of names) {
    const exe = path.join(tmp, name + '.exe');
    assert.ok(expected.includes("command: '" + exe.replaceAll("'", "''") + "'"));
    const output = execFileSync(exe, name === 'pocket-search' ? ['--index-file', index] : [], {
      cwd: tmp, env: { SystemRoot: process.env.SystemRoot, PATH: path.join(process.env.SystemRoot, 'System32') },
      input: '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{}}\n',
      encoding: 'utf8', timeout: 15000,
    });
    assert.equal(JSON.parse(output).result.serverInfo.name, name);
    console.log(name, 'initialize OK');
  }

  fs.writeFileSync(index, 'synthetic');
  fs.appendFileSync(path.join(tmp, patch), '\n# keep');
  const again = generate();
  assert.equal(again.status, 1);
  assert.match(again.stderr, /already exists/);
  assert.equal(read(patch), expected + '\n# keep');
  assert.equal(read('search-index.json'), 'synthetic');
  assert.equal(read('bundle/cordis.patch.yml'), template);
  console.log('Bundle paths, files and overwrite protection OK');
} finally {
  fs.rmSync(tmp, { recursive: true, force: true });
}

const fs = require('node:fs');
const path = require('node:path');

function generate(bin, indexDir = bin) {
  const output = path.join(__dirname, 'bundle.local');
  const source = path.join(__dirname, 'bundle');
  const files = new Map();
  for (const name of ['pocket-search.exe', 'pocket-binaria.exe', 'pocket-convert.exe']) {
    const file = path.resolve(bin, name);
    if (!fs.statSync(file, { throwIfNoEntry: false })?.isFile()) {
      throw Error('Missing executable: ' + name);
    }
    files.set(name, file);
  }

  const dir = path.resolve(indexDir);
  fs.accessSync(dir, fs.constants.W_OK);
  if (!fs.statSync(dir).isDirectory()) throw Error('Invalid index directory');
  const index = path.join(dir, 'search-index.json');
  const existing = fs.lstatSync(index, { throwIfNoEntry: false });
  if (existing) {
    if (!existing.isFile()) throw Error('Invalid index file');
    fs.accessSync(index, fs.constants.W_OK);
  }
  files.set('search-index.json', index);

  const patch = 'cordis.patch.yml';
  const template = fs.readFileSync(path.join(source, patch), 'utf8');
  const yaml = template.replace(/'@@([^']+)@@'/g, (_, name) => {
    const file = files.get(name);
    if (!file || /[\x00-\x1f\x7f-\x9f\u2028\u2029]|\$\{/.test(file)) {
      throw Error('Invalid template or unsupported path');
    }
    files.delete(name);
    return "'" + file.replaceAll("'", "''") + "'";
  });
  if (files.size) throw Error('Incomplete template');

  // Reserve a fresh directory before writing anything.
  fs.mkdirSync(output);
  for (const name of ['package.json', 'icon.svg', 'docs/DETAIL.md', 'locale/zh-CN.json']) {
    const dest = path.join(output, name);
    fs.mkdirSync(path.dirname(dest), { recursive: true });
    fs.copyFileSync(path.join(source, name), dest, fs.constants.COPYFILE_EXCL);
  }
  fs.writeFileSync(path.join(output, patch), yaml, { flag: 'wx' });
  console.log('Created bundle.local beside generate-bundle.cjs');
}

try {
  const args = process.argv.slice(2);
  if (!args.length || args.length > 2 || args.some(arg => !arg.trim())) {
    throw Error('Usage: node generate-bundle.cjs <bin-dir> [index-dir]');
  }
  generate(...args);
} catch (err) {
  console.error(err.code === 'EEXIST' ? 'bundle.local already exists' :
    err.code ? 'Check directories and permissions: ' + err.code : err.message);
  process.exitCode = 1;
}

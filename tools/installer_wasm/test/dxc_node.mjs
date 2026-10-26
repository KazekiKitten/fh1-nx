// Compiles each <stem>.hlsl of a folder with dxc.wasm and counts the SPIR-V that differs from the PC build's
// <stem>.spv (Node).
//   node dxc_node.mjs <out/installer_wasm> <hlsl folder> <spirv folder> [limit]
import fs from 'node:fs';
import path from 'node:path';
import { pathToFileURL } from 'node:url';

const [wasmDir, hlslDir, spirvDir, limit] = process.argv.slice(2);
const { default: create } = await import(pathToFileURL(path.join(wasmDir, 'dxc.mjs')));
const errors = [];
const m = await create({ print: () => {}, printErr: (t) => errors.push(t) });
m.FS.mkdirTree('/w');
let same = 0, diff = 0, failed = 0, missing = 0;
const names = fs.readdirSync(hlslDir).filter((n) => n.endsWith('.hlsl')).sort().slice(0, Number(limit) || undefined);
const started = Date.now();
for (const name of names) {
  const stem = name.slice(0, -5);
  m.FS.writeFile('/w/in.hlsl', fs.readFileSync(path.join(hlslDir, name)));
  const rc = m.ccall('compile', 'number', ['string', 'string', 'number'], ['/w/in.hlsl', '/w/out.spv', stem.startsWith('ps_') ? 1 : 0]);
  const want = path.join(spirvDir, `${stem}.spv`);
  if (rc) {
    failed++;
    if (fs.existsSync(want)) console.log(`failed but expected: ${stem}`);
    continue;
  }
  if (!fs.existsSync(want)) { missing++; continue; }
  if (Buffer.compare(Buffer.from(m.FS.readFile('/w/out.spv')), fs.readFileSync(want)) === 0) same++;
  else if (diff++ < 3) console.log(`differs: ${stem}`);
}
console.log(`${names.length} shaders: ${same} same, ${diff} differ, ${failed} failed, ${missing} not on the PC, ` +
  `${((Date.now() - started) / 1000).toFixed(1)} s`);

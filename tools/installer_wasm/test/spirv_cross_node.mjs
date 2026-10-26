// Runs spirv_cross.wasm on each <stem>.spv of a folder as tools/deko3d_shaders.py runs SPIRV-Cross, and counts the
// outputs that differ from that tool's <stem>.vk.glsl (Node).
//   node spirv_cross_node.mjs <out/installer_wasm> <spirv folder> <vk folder> [limit]
import fs from 'node:fs';
import path from 'node:path';
import { pathToFileURL } from 'node:url';

const [wasmDir, spirvDir, vkDir, limit] = process.argv.slice(2);
const { default: create } = await import(pathToFileURL(path.join(wasmDir, 'spirv_cross.mjs')));
const errors = [];
const m = await create({ print: () => {}, printErr: (t) => errors.push(t) });
let same = 0, diff = 0, failed = 0;
const names = fs.readdirSync(spirvDir).filter((n) => n.endsWith('.spv')).sort().slice(0, Number(limit) || undefined);
const started = Date.now();
for (const name of names) {
  const stem = name.slice(0, -4);
  m.FS.writeFile('/in.spv', fs.readFileSync(path.join(spirvDir, name)));
  const rc = m.callMain(['/in.spv', '--version', '460', '--vulkan-semantics', '--relax-nan-checks', '--output', '/out.glsl']);
  if (rc) {
    failed++;
    continue;
  }
  const mine = m.FS.readFile('/out.glsl');
  const theirs = fs.readFileSync(path.join(vkDir, `${stem}.vk.glsl`));
  if (Buffer.compare(Buffer.from(mine), theirs) === 0) same++;
  else if (diff++ < 3) console.log(`differs: ${stem}`);
}
console.log(`${names.length} shaders: ${same} same, ${diff} differ, ${failed} failed, ${((Date.now() - started) / 1000).toFixed(1)} s`);
if (errors.length) console.log(errors.slice(0, 5).join('\n'));

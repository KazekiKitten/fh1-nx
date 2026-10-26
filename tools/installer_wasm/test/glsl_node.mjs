// Runs fh1_glsl_web.py under Pyodide on each <stem>.vk.glsl of a folder and counts the results that differ from the
// PC build's GLSL (Node).
//   node glsl_node.mjs <pyodide folder> <vk folder> <expected glsl folder> [limit]
import fs from 'node:fs';
import path from 'node:path';
import { pathToFileURL } from 'node:url';

const [pyDir, vkDir, wantDir, limit] = process.argv.slice(2);
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '../../..');
const { loadPyodide } = await import(pathToFileURL(path.join(pyDir, 'pyodide.mjs')));
const py = await loadPyodide({ indexURL: pyDir + '/' });
for (const name of ['deko3d_glsl.py', 'deko3d_glsl_opt.py']) {
  py.FS.writeFile(`/home/pyodide/${name}`, fs.readFileSync(path.join(root, 'tools', name)));
}
py.FS.writeFile('/home/pyodide/fh1_glsl_web.py', fs.readFileSync(path.join(root, 'tools/installer_wasm/fh1_glsl_web.py')));
const glsl = py.pyimport('fh1_glsl_web').glsl;
let same = 0, diff = 0, none = 0;
const names = fs.readdirSync(vkDir).filter((n) => n.endsWith('.vk.glsl')).sort().slice(0, Number(limit) || undefined);
const started = Date.now();
for (const name of names) {
  const stem = name.slice(0, -8);
  const out = glsl(stem, fs.readFileSync(path.join(vkDir, name), 'utf8'));
  const want = path.join(wantDir, `${stem}.glsl`);
  if (out === undefined || out === null) {
    none++;
    if (fs.existsSync(want)) console.log(`rejected but expected: ${stem}`);
  } else if (fs.existsSync(want) && out === fs.readFileSync(want, 'utf8')) same++;
  else if (diff++ < 3) console.log(`differs: ${stem}`);
}
console.log(`${names.length} shaders: ${same} same, ${diff} differ, ${none} rejected, ${((Date.now() - started) / 1000).toFixed(1)} s`);

// Runs hlsl.wasm on a folder of container files and writes its output folder (Node; for comparing with XenosRecomp).
//   node hlsl_node.mjs <out/installer_wasm> <containers folder> <shader_common.h> <output folder>
import fs from 'node:fs';
import path from 'node:path';
import { pathToFileURL } from 'node:url';

const [wasmDir, input, common, output] = process.argv.slice(2);
const { default: create } = await import(pathToFileURL(path.join(wasmDir, 'hlsl.mjs')));
const m = await create({ print: (t) => console.log(t), printErr: (t) => console.error(t) });
m.FS.mkdirTree('/in');
for (const name of fs.readdirSync(input).sort()) {
  m.FS.writeFile(`/in/${name}`, fs.readFileSync(path.join(input, name)));
}
m.FS.writeFile('/common.h', fs.readFileSync(common));
const started = Date.now();
const rc = m.callMain(['/in', '/out', '/common.h']);
console.log(`rc ${rc}, ${((Date.now() - started) / 1000).toFixed(1)} s`);
// The output folder and its c/ (the containers).
const copy = (from, to) => {
  fs.mkdirSync(to, { recursive: true });
  for (const name of m.FS.readdir(from)) {
    if (name === '.' || name === '..') continue;
    if (m.FS.isDir(m.FS.stat(`${from}/${name}`).mode)) copy(`${from}/${name}`, path.join(to, name));
    else fs.writeFileSync(path.join(to, name), m.FS.readFile(`${from}/${name}`));
  }
};
copy('/out', output);

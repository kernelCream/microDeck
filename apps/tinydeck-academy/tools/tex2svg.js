// TeX -> SVG for mkacademy.py, offline with MathJax 3 (npm install mathjax-full@3.2.2).
// Reads one JSON object per line on stdin: {"id": N, "tex": "...", "display": true|false} or {"id": N, "mml": "<math>...</math>", ...}
// Writes one per line on stdout:          {"id": N, "svg": "<svg ...>"}   or {"id": N, "error": "..."}
//   NODE_PATH=<dir with node_modules> node tools/tex2svg.js
const {mathjax} = require('mathjax-full/js/mathjax.js');
const {TeX} = require('mathjax-full/js/input/tex.js');
const {AllPackages} = require('mathjax-full/js/input/tex/AllPackages.js');
const {SVG} = require('mathjax-full/js/output/svg.js');
const {MathML} = require('mathjax-full/js/input/mathml.js');
const {liteAdaptor} = require('mathjax-full/js/adaptors/liteAdaptor.js');
const {RegisterHTMLHandler} = require('mathjax-full/js/handlers/html.js');
const readline = require('readline');

const adaptor = liteAdaptor();
RegisterHTMLHandler(adaptor);
const tex = new TeX({packages: AllPackages, formatError: (jax, err) => { throw err; }});
const svg = new SVG({fontCache: 'none'});
const doc = mathjax.document('', {InputJax: tex, OutputJax: svg});
const mdoc = mathjax.document('', {InputJax: new MathML(), OutputJax: new SVG({fontCache: 'none'})});

const rl = readline.createInterface({input: process.stdin, terminal: false});
rl.on('line', (line) => {
    let job;
    try { job = JSON.parse(line); } catch (e) { return; }
    let out;
    try {
        let node;
        if (job.mml) {
            let m = job.mml.replace(/^<math\b/, job.display ? '<math display="block"' : '<math');
            node = mdoc.convert(m, {display: !!job.display, em: 16, ex: 8, containerWidth: 1000});
        } else node = doc.convert(job.tex, {display: !!job.display, em: 16, ex: 8, containerWidth: 1000});
        out = {id: job.id, svg: adaptor.innerHTML(node)};
    } catch (e) {
        out = {id: job.id, error: String(e && e.message || e).slice(0, 200)};
    }
    process.stdout.write(JSON.stringify(out) + '\n');
});

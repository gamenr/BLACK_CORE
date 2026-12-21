// Run from the project root:  node tests/i18n_check.js
// Catches the bugs found in review: keys missing in one language, Thai text inside the EN block,
// duplicate keys inside one block (the later one silently wins), and keys the UI uses but nobody defined.
const fs = require("fs");
global.window = {}; require("../web/i18n.js");
const en = window.I18N.en, th = window.I18N.th, src = fs.readFileSync("web/i18n.js", "utf8");
let bad = 0; const fail = m => { console.log("FAIL:", m); bad++; };
const miss = (a, b) => Object.keys(a).filter(k => !(k in b));
miss(en, th).forEach(k => fail("missing in TH: " + k)); miss(th, en).forEach(k => fail("missing in EN: " + k));
const thai = /[\u0E00-\u0E7F]/; Object.keys(en).filter(k => thai.test(en[k])).forEach(k => fail("Thai text in EN block: " + k));
const ia = src.indexOf("en: {"), ib = src.indexOf("th: {"), ic = src.indexOf("}};", ib);
for (const [n, blk] of [["EN", src.slice(ia, ib)], ["TH", src.slice(ib, ic)]]) {
  const keys = [...blk.matchAll(/"([A-Za-z0-9_.]+)":/g)].map(m => m[1]);
  [...new Set(keys.filter((k, i) => keys.indexOf(k) !== i))].forEach(k => fail(`duplicate key in ${n} block: ${k}`));
}
const used = new Set();
for (const f of ["web/app.js", "web/launcher.js", "web/index.html", "web/launcher.html"]) {
  const t = fs.readFileSync(f, "utf8");
  for (const m of t.matchAll(/\bT\("([A-Za-z0-9_.]+)"/g)) used.add(m[1]);
  for (const m of t.matchAll(/data-i18n(?:-title)?="([A-Za-z0-9_.]+)"/g)) used.add(m[1]);
}
[...used].filter(k => !k.endsWith(".") && !(k in en)).forEach(k => fail("used but undefined: " + k));
console.log(bad ? `i18n check FAILED (${bad})` : `i18n check passed (${Object.keys(en).length} keys, ${used.size} referenced)`); process.exit(bad ? 1 : 0);

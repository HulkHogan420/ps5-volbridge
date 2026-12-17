#!/usr/bin/env node
// SPDX-License-Identifier: GPL-3.0-or-later
// Check that the actual web assets combine and parse as expected.
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const root = path.resolve(__dirname, '..', '..');
const web = path.join(root, 'web');
const html = fs.readFileSync(path.join(web, 'index.html'), 'utf8');
const css = fs.readFileSync(path.join(web, 'app.css'), 'utf8');
const js = fs.readFileSync(path.join(web, 'app.js'), 'utf8');
if (!html.includes('/*__APP_CSS__*/')) {
  console.error('CSS placeholder missing from web/index.html');
  process.exit(1);
}
if (!html.includes('//__APP_JS__')) {
  console.error('JS placeholder missing from web/index.html');
  process.exit(1);
}
let page = html.replace('/*__APP_CSS__*/', css).replace('//__APP_JS__', js);
if (!page.includes('__BUTTONS__')) {
  console.error('__BUTTONS__ placeholder missing');
  process.exit(1);
}
page = page.replace('__BUTTONS__', '[]');
const scripts = [...page.matchAll(/<script>([\s\S]*?)<\/script>/g)];
if (scripts.length !== 1) {
  console.error(`expected 1 script block, found ${scripts.length}`);
  process.exit(1);
}
try {
  new vm.Script(scripts[0][1]);
} catch (e) {
  console.error('settings page JavaScript syntax error:', e.message);
  process.exit(1);
}
console.log('settings page JavaScript syntax OK');

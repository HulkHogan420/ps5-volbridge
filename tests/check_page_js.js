#!/usr/bin/env node
// SPDX-License-Identifier: GPL-3.0-or-later
// Check that the embedded settings page JavaScript parses.
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const root = path.resolve(__dirname, '..');
const sourcePath = path.join(
  root, 'upstream/source/fps_monitor/source/settings_server.cpp');
const src = fs.readFileSync(sourcePath, 'utf8');
const match = src.match(/R"PS5VOLPAGE\(([\s\S]*?)\)PS5VOLPAGE"/);
if (!match) {
  console.error('settings page literal not found');
  process.exit(1);
}
let html = match[1];
if (!html.includes('__BUTTONS__')) {
  console.error('__BUTTONS__ placeholder missing');
  process.exit(1);
}
html = html.replace('__BUTTONS__', '[]');
const scripts = [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)];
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

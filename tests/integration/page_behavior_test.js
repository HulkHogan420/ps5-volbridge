#!/usr/bin/env node
// SPDX-License-Identifier: GPL-3.0-or-later
// Browserless behavior test for the embedded settings page JavaScript.
const assert = require('assert');
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const root = path.resolve(__dirname, '..', '..');
const web = path.join(root, 'web');
const htmlTemplate = fs.readFileSync(path.join(web, 'index.html'), 'utf8');
const css = fs.readFileSync(path.join(web, 'app.css'), 'utf8');
const js = fs.readFileSync(path.join(web, 'app.js'), 'utf8');
let html = htmlTemplate
  .replace('/*__APP_CSS__*/', css)
  .replace('//__APP_JS__', js)
  .replace('__BUTTONS__', '[]');
const scripts = [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)];
if (scripts.length !== 1) throw new Error('expected one script block');

class FakeElement {
  constructor(id) {
    this.id = id;
    this.value = '';
    this._textContent = '';
    this._innerHTML = '';
    this.hidden = false;
    this.className = '';
    this.disabled = false;
    this.checked = false;
    this.listeners = {};
    this.children = [];
    this.classList = {
      add: () => {},
      remove: () => {},
    };
  }
  get textContent() { return this._textContent; }
  set textContent(value) {
    this._textContent = String(value == null ? '' : value);
    this._innerHTML = '';
    this.children = [];
  }
  get innerHTML() { return this._innerHTML; }
  set innerHTML(value) {
    this._innerHTML = String(value == null ? '' : value);
    this._textContent = '';
  }
  addEventListener(type, fn) {
    (this.listeners[type] = this.listeners[type] || []).push(fn);
  }
  dispatch(type, extra) {
    const ev = Object.assign({ preventDefault() {} }, extra || {});
    for (const fn of this.listeners[type] || []) fn(ev);
  }
  appendChild(child) { this.children.push(child); }
  focus() { this.focused = true; }
}

async function flush() {
  for (let i = 0; i < 8; i++) await Promise.resolve();
  await new Promise((resolve) => setImmediate(resolve));
}

async function main() {
  const elements = new Map();
  const document = {
    hidden: false,
    listeners: {},
    addEventListener(type, fn) {
      (this.listeners[type] = this.listeners[type] || []).push(fn);
    },
    dispatch(type) {
      for (const fn of this.listeners[type] || []) fn({});
    },
    getElementById(id) {
      if (!elements.has(id)) elements.set(id, new FakeElement(id));
      return elements.get(id);
    },
    createElement(tag) { return new FakeElement(tag); },
  };

  const state = {
    pin: '',
    config: {
      version: '1.6.0',
      output: 'wiim',
      wiim_ip: '192.168.1.50',
      wiim_scheme: 'https',
      applied_wiim_ip: '192.168.1.50',
      applied_wiim_scheme: 'https',
      volume_step: 1,
      applied_volume_step: 1,
      control_modifier: 'r3',
      control_axis: 'right_y',
      pin_set: false,
      synced: true,
      volume: 25,
      mute: false,
      age_ms: 1000,
      watcher_online: true,
      watcher_pid: 58,
      shell_pid: 58,
      inject_failures: 0,
      inject_gave_up: false,
      tile_on: true,
      tile_busy: false,
      tile_error: '',
      last_event: 68,
      last_event_age_ms: 2000,
      last_error: '',
      last_error_age_ms: -1,
    },
    calls: [],
    configGetCalls: 0,
    configError: '',
    discoverError: '',
    discoverResult: [],
    learnError: '',
    holdConfig: false,
    heldConfig: [],
    holdLearn: false,
    heldLearn: [],
    learnStarts: 0,
    learnPayload: { current_mask: 0, chord_mask: 0, completed_seq: 0 },
    outputs: [
      {
        id: 'wiim',
        name: 'WiiM',
        builtin: true,
        supports_mute: true,
        supports_discovery: true,
        volume_min: 0,
        volume_max: 100,
      },
      {
        id: 'vizio',
        name: 'Vizio SmartCast',
        builtin: true,
        supports_mute: true,
        supports_discovery: false,
        volume_min: 0,
        volume_max: 100,
        supports_pairing: true,
        credential_keys: ['auth_token'],
        auth_set: [],
      },
    ],
    outputProfiles: {},
    outputAuth: {},
    lastPair: null,
    outputTestError: '',
    intervalCallbacks: [],
    timeouts: [],
  };

  function response(status, data) {
    return {
      status,
      ok: status >= 200 && status < 300,
      json: () => Promise.resolve(data),
    };
  }

  async function fetchStub(url, options) {
    const opts = options || {};
    const headers = opts.headers || {};
    state.calls.push({ url, options: opts, headers });
    if (url === '/api/config' && (!opts.method || opts.method === 'GET')) {
      state.configGetCalls += 1;
      if (state.configError)
        return response(500, { ok: false, error: state.configError });
      if (state.pin && headers['X-PS5Vol-Pin'] !== state.pin)
        return response(401, { ok: false, error: 'PIN required' });
      const payload = Object.assign({}, state.config, {
        pin_set: !!state.pin,
      });
      if (state.holdConfig) {
        return new Promise((resolve) => {
          state.heldConfig.push(() => resolve(response(200, payload)));
        });
      }
      return response(200, payload);
    }
    if (url === '/api/config' && opts.method === 'POST') {
      if (state.pin && headers['X-PS5Vol-Pin'] !== state.pin)
        return response(401, { ok: false, error: 'PIN required' });
      const form = new URLSearchParams(opts.body || '');
      state.config.wiim_ip = form.get('wiim_ip') || state.config.wiim_ip;
      state.config.wiim_scheme = form.get('wiim_scheme') || state.config.wiim_scheme;
      state.config.volume_step = Number(form.get('volume_step')) || 1;
      state.config.control_modifier = form.get('control_modifier') || 'r3';
      state.config.control_axis = form.get('control_axis') || 'right_y';
      state.config.output = form.get('output') || state.config.output || 'wiim';
      const newPin = form.get('new_pin') || '';
      const clearPin = form.get('clear_pin') || '';
      if (clearPin) state.pin = '';
      else if (newPin) state.pin = newPin;
      return response(200, { ok: true });
    }
    if (url === '/api/volume') {
      if (state.pin && headers['X-PS5Vol-Pin'] !== state.pin)
        return response(401, { ok: false, error: 'PIN required' });
      return response(200, { ok: true });
    }
    if (url === '/api/outputs' && (!opts.method || opts.method === 'GET')) {
      if (state.pin && headers['X-PS5Vol-Pin'] !== state.pin)
        return response(401, { ok: false, error: 'PIN required' });
      return response(200, {
        active: state.config.output || 'wiim',
        outputs: state.outputs,
      });
    }
    if (url === '/api/outputs/test' && opts.method === 'POST') {
      if (state.pin && headers['X-PS5Vol-Pin'] !== state.pin)
        return response(401, { ok: false, error: 'PIN required' });
      if (state.outputTestError)
        return response(502, { ok: false, error: state.outputTestError });
      return response(200, { ok: true, volume: 42, mute: 1 });
    }
    if (url === '/api/outputs/vizio/auth' && opts.method === 'POST') {
      if (state.pin && headers['X-PS5Vol-Pin'] !== state.pin)
        return response(401, { ok: false, error: 'PIN required' });
      state.outputAuth = JSON.parse(opts.body || '{}');
      const vizio = state.outputs.find((o) => o.id === 'vizio');
      if (vizio) vizio.auth_set = Object.keys(state.outputAuth);
      return response(200, { ok: true });
    }
    if (url === '/api/outputs/vizio/pair' && opts.method === 'POST') {
      if (state.pin && headers['X-PS5Vol-Pin'] !== state.pin)
        return response(401, { ok: false, error: 'PIN required' });
      const body = JSON.parse(opts.body || '{}');
      state.lastPair = body;
      if (!body.pin)
        return response(200, { ok: true, need_pin: true, message: 'Enter PIN shown on TV' });
      const vizio = state.outputs.find((o) => o.id === 'vizio');
      if (vizio) vizio.auth_set = ['auth_token'];
      return response(200, { ok: true, need_pin: false, message: 'Paired.' });
    }
    if (url.indexOf('/api/outputs/custom:') === 0 && opts.method === 'POST') {
      if (state.pin && headers['X-PS5Vol-Pin'] !== state.pin)
        return response(401, { ok: false, error: 'PIN required' });
      const profile = JSON.parse(opts.body || '{}');
      const id = 'custom:' + profile.id;
      state.outputProfiles[id] = profile;
      const existing = state.outputs.findIndex((o) => o.id === id);
      const descriptor = {
        id,
        name: profile.name || profile.id,
        builtin: false,
        supports_mute: true,
        supports_discovery: false,
        volume_min: 0,
        volume_max: 100,
      };
      if (existing >= 0) state.outputs[existing] = descriptor;
      else state.outputs.push(descriptor);
      return response(200, { ok: true, id });
    }
    if (url.indexOf('/api/outputs/') === 0 &&
        (!opts.method || opts.method === 'GET')) {
      if (state.pin && headers['X-PS5Vol-Pin'] !== state.pin)
        return response(401, { ok: false, error: 'PIN required' });
      const id = decodeURIComponent(url.slice('/api/outputs/'.length));
      const profile = state.outputProfiles[id];
      if (!profile) return response(404, { ok: false, error: 'not found' });
      return response(200, {
        output: state.outputs.find((o) => o.id === id),
        raw: JSON.stringify(profile, null, 2),
      });
    }
    if (url.indexOf('/api/outputs/') === 0 && opts.method === 'DELETE') {
      if (state.pin && headers['X-PS5Vol-Pin'] !== state.pin)
        return response(401, { ok: false, error: 'PIN required' });
      const id = decodeURIComponent(url.slice('/api/outputs/'.length));
      if (state.config.output === id)
        return response(409, { ok: false, error: 'output is active' });
      delete state.outputProfiles[id];
      state.outputs = state.outputs.filter((o) => o.id !== id);
      return response(200, { ok: true });
    }
    if (url === '/api/discover') {
      if (state.discoverError)
        return response(500, { ok: false, error: state.discoverError });
      return response(200, state.discoverResult);
    }
    if (url === '/api/logs') return response(200, { host: '', watcher: '', crash: '' });
    if (url === '/api/learn' || url === '/api/learn?start=1') {
      if (state.learnError)
        return response(500, { ok: false, error: state.learnError });
      if (url === '/api/learn?start=1') state.learnStarts += 1;
      const payload = Object.assign({}, state.learnPayload);
      if (state.holdLearn) {
        return new Promise((resolve) => {
          state.heldLearn.push((next) => resolve(response(200, next || payload)));
        });
      }
      return response(200, payload);
    }
    return response(404, { ok: false, error: 'not found' });
  }

  const context = vm.createContext({
    document,
    fetch: fetchStub,
    URLSearchParams,
    setInterval(fn) {
      state.intervalCallbacks.push(fn);
      return state.intervalCallbacks.length;
    },
    clearInterval() {},
    setTimeout(fn) {
      state.timeouts.push(fn);
      return state.timeouts.length;
    },
    clearTimeout() {},
    console,
  });
  vm.runInContext(scripts[0][1], context);
  await flush();

  const el = (id) => document.getElementById(id);
  assert.strictEqual(el('form').hidden, false);
  assert.strictEqual(el('pin_card').hidden, true);
  assert.strictEqual(el('version').textContent, '1.6.0');
  assert(el('status').innerHTML.includes('Connected'));
  assert.strictEqual(el('pin_state').textContent, 'PIN protection: Off');
  assert(el('runtime_status').textContent.includes('Watcher: online'));
  assert(el('runtime_status').textContent.includes('Tile: installed'));
  assert(el('last_event_text').textContent.includes('volume up'));
  assert(el('last_event_age').textContent.includes('s ago'));
  assert.strictEqual(el('last_error_text').textContent, 'none');
  assert.strictEqual(el('wiim_scheme').value, 'https');

  // Hidden pages pause polling; becoming visible refreshes once.
  const hiddenGets = state.configGetCalls;
  document.hidden = true;
  state.intervalCallbacks[0]();
  await flush();
  assert.strictEqual(state.configGetCalls, hiddenGets);
  document.hidden = false;
  document.dispatch('visibilitychange');
  await flush();
  assert.strictEqual(state.configGetCalls, hiddenGets + 1);

  // Overlapping polls are suppressed while a config request is in flight.
  state.holdConfig = true;
  const heldGets = state.configGetCalls;
  state.intervalCallbacks[0]();
  state.intervalCallbacks[0]();
  await flush();
  assert.strictEqual(state.configGetCalls, heldGets + 1);
  assert.strictEqual(state.heldConfig.length, 1);
  state.holdConfig = false;
  state.heldConfig.shift()();
  await flush();
  assert.strictEqual(state.heldConfig.length, 0);
  state.intervalCallbacks[0]();
  await flush();
  assert.strictEqual(state.configGetCalls, heldGets + 2);

  // The status card reflects the worker's applied endpoint, not just the
  // saved config value.
  state.config.applied_wiim_ip = '192.168.1.51';
  state.intervalCallbacks[0]();
  await flush();
  assert(el('status').innerHTML.includes('Applying new settings'));
  state.config.applied_wiim_ip = '192.168.1.50';
  state.intervalCallbacks[0]();
  await flush();
  assert(el('status').innerHTML.includes('Connected'));

  // A stale config response started before Save must not overwrite the form.
  state.holdConfig = true;
  const staleGets = state.configGetCalls;
  state.intervalCallbacks[0]();
  await flush();
  assert.strictEqual(state.heldConfig.length, 1);
  el('wiim_ip').value = '192.168.1.56';
  el('wiim_scheme').value = 'https';
  el('volume_step').value = '1';
  el('control_modifier').value = 'r3';
  el('control_axis').value = 'right_y';
  el('form').dispatch('submit');
  await flush();
  assert.strictEqual(state.config.wiim_ip, '192.168.1.56');
  state.holdConfig = false;
  state.heldConfig.shift()();
  await flush();
  assert.strictEqual(el('wiim_ip').value, '192.168.1.56');
  state.intervalCallbacks[0]();
  await flush();
  assert.strictEqual(el('wiim_ip').value, '192.168.1.56');
  assert(state.configGetCalls >= staleGets + 2);

  // Save with scheme + controls.
  el('wiim_ip').value = '192.168.1.55';
  el('wiim_scheme').value = 'http';
  el('volume_step').value = '2';
  el('control_modifier').value = 'l1+r1';
  el('control_axis').value = 'dpad';
  const postsBefore = state.calls.filter((c) => c.url === '/api/config' && c.options.method === 'POST').length;
  el('form').dispatch('submit');
  await flush();
  const posts = state.calls.filter((c) => c.url === '/api/config' && c.options.method === 'POST');
  assert.strictEqual(posts.length, postsBefore + 1);
  assert(posts[posts.length - 1].options.body.includes('wiim_scheme=http'));
  assert(posts[posts.length - 1].options.body.includes('control_modifier=l1%2Br1'));
  assert.strictEqual(state.config.wiim_scheme, 'http');

  // D-pad conflict is rejected client-side without another POST.
  el('control_modifier').value = 'up';
  el('control_axis').value = 'dpad';
  const postsNow = state.calls.filter((c) => c.url === '/api/config' && c.options.method === 'POST').length;
  el('form').dispatch('submit');
  await flush();
  assert(el('msg').textContent.includes('D-pad up/down'));
  assert.strictEqual(
    state.calls.filter((c) => c.url === '/api/config' && c.options.method === 'POST').length,
    postsNow);

  // Quick volume button.
  const volCallsBefore = state.calls.filter((c) => c.url === '/api/volume').length;
  el('vol_up_btn').dispatch('click');
  await flush();
  const volCalls = state.calls.filter((c) => c.url === '/api/volume');
  assert.strictEqual(volCalls.length, volCallsBefore + 1);
  assert(volCalls[volCalls.length - 1].options.body.includes('action=up'));

  // Locked page -> unlock flow.
  state.pin = 'secret1';
  state.config.pin_set = true;
  el('control_modifier').value = 'r3';
  el('control_axis').value = 'right_y';
  state.intervalCallbacks[0]();
  await flush();
  assert.strictEqual(el('form').hidden, true);
  assert.strictEqual(el('pin_card').hidden, false);

  el('pin_input').value = 'wrong';
  el('pin_btn').dispatch('click');
  await flush();
  assert.strictEqual(el('pin_msg').textContent, 'Incorrect PIN.');

  el('pin_input').value = 'secret1';
  el('pin_btn').dispatch('click');
  await flush();
  assert.strictEqual(el('form').hidden, false);
  assert.strictEqual(el('pin_card').hidden, true);
  assert.strictEqual(el('pin_state').textContent, 'PIN protection: On');

  // Watcher offline: bind capture refuses to start.
  state.config.watcher_online = false;
  state.intervalCallbacks[0]();
  await flush();
  el('modifier_btn').dispatch('click');
  assert(el('learn_msg').textContent.includes('Watcher is not online yet'));

  // Test connection waits for the worker's applied IP and scheme, not just
  // the saved config values.
  state.config.watcher_online = true;
  state.config.wiim_ip = '192.168.1.55';
  state.config.wiim_scheme = 'http';
  state.config.applied_wiim_ip = '192.168.1.50';
  state.config.applied_wiim_scheme = 'https';
  el('wiim_ip').value = '192.168.1.55';
  el('wiim_scheme').value = 'http';
  el('volume_step').value = '1';
  el('control_modifier').value = 'r3';
  el('control_axis').value = 'right_y';
  el('test_btn').dispatch('click');
  await flush();
  assert(state.timeouts.length > 0);
  state.timeouts.pop()();
  await flush();
  assert(!el('msg').textContent.includes('Connected to'));
  state.config.applied_wiim_ip = '192.168.1.55';
  state.config.applied_wiim_scheme = 'http';
  state.timeouts.pop()();
  await flush();
  assert(el('msg').textContent.includes('Connected to 192.168.1.55'));

  // Locking and unlocking must restore Connected even when IP/volume/mute
  // look unchanged to the age-only status card update.
  state.pin = 'newpin';
  state.intervalCallbacks[0]();
  await flush();
  assert.strictEqual(el('form').hidden, true);
  assert(el('status').innerHTML.includes('Settings locked.'));
  el('pin_input').value = 'newpin';
  el('pin_btn').dispatch('click');
  await flush();
  assert.strictEqual(el('form').hidden, false);
  assert(el('status').innerHTML.includes('Connected'));

  // Cancelling and restarting capture must ignore an old in-flight poll.
  const learnCbsBefore = state.intervalCallbacks.length;
  const learnStartsBefore = state.learnStarts;
  el('modifier_btn').dispatch('click');
  await flush();
  assert.strictEqual(state.intervalCallbacks.length, learnCbsBefore + 1);
  assert.strictEqual(state.learnStarts, learnStartsBefore + 1);
  const oldLearnCb =
    state.intervalCallbacks[state.intervalCallbacks.length - 1];
  state.holdLearn = true;
  oldLearnCb();
  await flush();
  assert.strictEqual(state.heldLearn.length, 1);
  el('modifier_btn').dispatch('click'); // cancel old capture
  state.holdLearn = false;
  el('modifier_btn').dispatch('click'); // start new capture
  await flush();
  assert.strictEqual(state.intervalCallbacks.length, learnCbsBefore + 2);
  assert.strictEqual(state.learnStarts, learnStartsBefore + 2);
  const modBefore = el('control_modifier').value;
  state.heldLearn.shift()(
    { current_mask: 0, chord_mask: 1 << 10, completed_seq: 99 });
  await flush();
  assert(!el('learn_msg').textContent.includes('Captured'));
  assert.strictEqual(el('control_modifier').value, modBefore);
  el('modifier_btn').dispatch('click'); // cancel new capture

  // HTTP 500 JSON error details are surfaced on the status card and a later
  // successful poll restores the connected status.
  state.configError = 'config.ini is too large';
  state.intervalCallbacks[0]();
  await flush();
  assert(el('status').textContent.includes(
    'Settings service unavailable: config.ini is too large'));
  state.configError = '';
  state.intervalCallbacks[0]();
  await flush();
  assert(el('status').innerHTML.includes('Connected'));

  // Discovery and capture startup surface server JSON error details.
  state.discoverError = 'config.ini is too large';
  el('discover_btn').dispatch('click');
  await flush();
  assert(el('discover_msg').textContent.includes('config.ini is too large'));
  state.discoverError = '';
  el('discover_btn').dispatch('click');
  await flush();
  assert(el('discover_msg').textContent.includes('No matching output'));
  state.discoverResult = [{
    ip: '192.168.1.50',
    name: 'Living Room',
    model: 'WiiM Amp',
    manufacturer: 'Linkplay',
    matches: [{ id: 'wiim', name: 'WiiM / Linkplay', builtin: true }],
  }];
  el('discover_btn').dispatch('click');
  await flush();
  assert(el('discover_msg').textContent.includes('Found 1 device'));
  assert(el('discover_list').children.length === 1);
  assert(el('discover_list').children[0].textContent.includes('WiiM / Linkplay'));
  el('discover_list').children[0].dispatch('click');
  assert.strictEqual(el('wiim_ip').value, '192.168.1.50');
  assert.strictEqual(el('output_select').value, 'wiim');
  assert(el('discover_msg').textContent.includes('and output WiiM / Linkplay'));
  state.discoverResult = [];
  state.learnError = 'config.ini is too large';
  el('modifier_btn').dispatch('click');
  await flush();
  assert(el('learn_msg').textContent.includes(
    'Could not start capture: config.ini is too large'));
  state.learnError = '';

  // If config becomes unreadable while locked, diagnostics/logs stay visible;
  // after repair the card returns to the locked message and can unlock.
  state.pin = 'lock2';
  state.intervalCallbacks[0]();
  await flush();
  assert.strictEqual(el('form').hidden, true);
  assert.strictEqual(el('diagnostics_card').hidden, true);
  assert(el('status').innerHTML.includes('Settings locked.'));
  state.configError = 'config.ini is too large';
  state.intervalCallbacks[0]();
  await flush();
  assert(el('status').textContent.includes('config.ini is too large'));
  assert.strictEqual(el('diagnostics_card').hidden, false);
  state.configError = '';
  state.intervalCallbacks[0]();
  await flush();
  assert(el('status').innerHTML.includes('Settings locked.'));
  assert.strictEqual(el('diagnostics_card').hidden, true);
  el('pin_input').value = 'lock2';
  el('pin_btn').dispatch('click');
  await flush();
  assert.strictEqual(el('form').hidden, false);
  assert(el('status').innerHTML.includes('Connected'));

  // Custom output profile editor: create, test, save, select and activate.
  await flush();
  assert.strictEqual(el('output_select').value, 'wiim');
  el('wiim_ip').value = '192.168.1.50';
  el('volume_step').value = '1';
  el('new_output_btn').dispatch('click');
  assert.strictEqual(el('output_editor').hidden, false);
  el('output_id').value = 'living-room-amp';
  el('output_name').value = 'Living Room Amp';
  el('output_disc_manufacturer').value = 'Example Audio Inc., Test Labs';
  el('output_disc_model').value = 'Amp 100';
  el('output_test_btn').dispatch('click');
  await flush();
  assert(el('output_msg').textContent.includes('Status OK: volume 42/100'));
  el('output_save_btn').dispatch('click');
  await flush();
  assert(state.outputProfiles['custom:living-room-amp']);
  assert.deepStrictEqual(
    state.outputProfiles['custom:living-room-amp'].discovery,
    { manufacturer: ['Example Audio Inc.', 'Test Labs'], model: ['Amp 100'] });
  assert(state.outputs.some((o) => o.id === 'custom:living-room-amp'));
  assert(el('output_select').value === 'wiim');
  el('output_select').value = 'custom:living-room-amp';
  el('output_select').dispatch('change');
  el('form').dispatch('submit');
  await flush();
  assert.strictEqual(state.config.output, 'custom:living-room-amp');
  const outputPosts = state.calls.filter(
    (c) => c.url === '/api/config' && c.options.method === 'POST');
  assert(outputPosts[outputPosts.length - 1].options.body.includes(
    'output=custom%3Aliving-room-amp'));

  function outputRow(id) {
    for (const row of el('outputs_list').children) {
      const meta = row.children[0] && row.children[0].children[1];
      if (meta && meta.textContent.includes(id)) return row;
    }
    return null;
  }

  // Edit reloads the stored profile and locks the ID field.
  const customRow = outputRow('custom:living-room-amp');
  assert(customRow);
  customRow.children[1].dispatch('click');
  await flush();
  assert.strictEqual(el('output_id').value, 'living-room-amp');
  assert.strictEqual(el('output_id').disabled, true);
  assert.strictEqual(el('output_name').value, 'Living Room Amp');
  el('output_cancel_btn').dispatch('click');
  assert.strictEqual(el('output_editor').hidden, true);

  // Deleting requires switching away from the active custom output first.
  el('output_select').value = 'wiim';
  el('output_select').dispatch('change');
  el('form').dispatch('submit');
  await flush();
  assert.strictEqual(state.config.output, 'wiim');
  const customRowAfter = outputRow('custom:living-room-amp');
  assert(customRowAfter);
  customRowAfter.children[2].dispatch('click');
  await flush();
  assert(!state.outputProfiles['custom:living-room-amp']);
  assert(!state.outputs.some((o) => o.id === 'custom:living-room-amp'));
  assert.strictEqual(outputRow('custom:living-room-amp'), null);
  assert(el('output_msg').textContent.includes('Deleted custom output.'));

  // Non-WiiM outputs use their own default/profile scheme; the legacy
  // wiim_scheme value must not leave the status card stuck on "Applying".
  state.config.output = 'musiccast';
  state.config.wiim_ip = '192.168.1.52';
  state.config.applied_wiim_ip = '192.168.1.52';
  state.config.wiim_scheme = 'https';
  state.config.applied_wiim_scheme = 'http';
  state.config.synced = true;
  state.intervalCallbacks[0]();
  await flush();
  assert(el('status').innerHTML.includes('Connected'));
  assert(!el('status').innerHTML.includes('Applying new settings'));
  state.config.output = 'wiim';
  state.config.wiim_ip = '192.168.1.50';
  state.config.applied_wiim_ip = '192.168.1.50';
  state.config.wiim_scheme = 'https';
  state.config.applied_wiim_scheme = 'https';
  state.intervalCallbacks[0]();
  await flush();

  // Built-in output setup: save credentials and pairing PIN flow.
  assert.strictEqual(el('output_setup').hidden, true);
  const vizioRow = outputRow('vizio');
  assert(vizioRow && vizioRow.children.length === 2);
  vizioRow.children[1].dispatch('click');
  assert.strictEqual(el('output_setup').hidden, false);
  const fields = el('output_setup_fields').children;
  const tokenInput = fields.find((c) => c.id === 'output_setup_field_auth_token');
  assert(tokenInput);
  tokenInput.value = 'vizio-secret';
  el('output_setup_save_btn').dispatch('click');
  await flush();
  assert.strictEqual(state.outputAuth.auth_token, 'vizio-secret');
  el('output_pair_btn').dispatch('click');
  await flush();
  assert(state.lastPair && state.lastPair.ip === '192.168.1.50');
  assert(el('output_setup_msg').textContent.includes('Enter PIN'));
  el('output_pair_pin').value = '1234';
  el('output_pair_btn').dispatch('click');
  await flush();
  assert.strictEqual(state.lastPair.pin, '1234');
  assert(el('output_setup_msg').textContent.includes('Paired.'));
  el('output_setup_cancel_btn').dispatch('click');
  assert.strictEqual(el('output_setup').hidden, true);

  console.log('settings page behavior tests passed');
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});

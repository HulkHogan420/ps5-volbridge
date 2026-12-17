(function () {
  var ipEl = document.getElementById('wiim_ip');
  var schemeEl = document.getElementById('wiim_scheme');
  var stepEl = document.getElementById('volume_step');
  var modEl = document.getElementById('control_modifier');
  var modBtn = document.getElementById('modifier_btn');
  var learnMsg = document.getElementById('learn_msg');
  var axisEl = document.getElementById('control_axis');
  var statusEl = document.getElementById('status');
  var msgEl = document.getElementById('msg');
  var form = document.getElementById('form');
  var saveBtn = document.getElementById('save');
  var discoverBtn = document.getElementById('discover_btn');
  var discoverMsg = document.getElementById('discover_msg');
  var discoverList = document.getElementById('discover_list');
  var testBtn = document.getElementById('test_btn');
  var versionEl = document.getElementById('version');
  var logsBtn = document.getElementById('logs_btn');
  var logsRefreshBtn = document.getElementById('logs_refresh_btn');
  var logsEl = document.getElementById('logs');
  var pinCard = document.getElementById('pin_card');
  var pinInput = document.getElementById('pin_input');
  var pinBtn = document.getElementById('pin_btn');
  var pinMsg = document.getElementById('pin_msg');
  var diagnosticsCard = document.getElementById('diagnostics_card');
  var runtimeEl = document.getElementById('runtime_status');
  var lastEventTextEl = document.getElementById('last_event_text');
  var lastEventAgeEl = document.getElementById('last_event_age');
  var lastErrorTextEl = document.getElementById('last_error_text');
  var lastErrorAgeEl = document.getElementById('last_error_age');
  var pinStateEl = document.getElementById('pin_state');
  var volDownBtn = document.getElementById('vol_down_btn');
  var volUpBtn = document.getElementById('vol_up_btn');
  var muteBtn = document.getElementById('mute_btn');
  var newPinEl = document.getElementById('new_pin');
  var clearPinEl = document.getElementById('clear_pin');
  var outputSelect = document.getElementById('output_select');
  var outputsCard = document.getElementById('outputs_card');
  var outputsListEl = document.getElementById('outputs_list');
  var outputMsgEl = document.getElementById('output_msg');
  var newOutputBtn = document.getElementById('new_output_btn');
  var outputEditor = document.getElementById('output_editor');
  var outputEditorTitle = document.getElementById('output_editor_title');
  var outputIdEl = document.getElementById('output_id');
  var outputNameEl = document.getElementById('output_name');
  var outputSchemeEl = document.getElementById('output_scheme');
  var outputPortEl = document.getElementById('output_port');
  var outputBasePathEl = document.getElementById('output_base_path');
  var outputVolumeMinEl = document.getElementById('output_volume_min');
  var outputVolumeMaxEl = document.getElementById('output_volume_max');
  var outputUnmuteEl = document.getElementById('output_unmute_on_volume');
  var outputStatusPathEl = document.getElementById('output_status_path');
  var outputStatusParserEl = document.getElementById('output_status_parser');
  var outputVolumeExprEl = document.getElementById('output_volume_expr');
  var outputMuteExprEl = document.getElementById('output_mute_expr');
  var outputCommandMethodEl = document.getElementById('output_command_method');
  var outputVolumePathEl = document.getElementById('output_volume_path');
  var outputVolumeBodyEl = document.getElementById('output_volume_body');
  var outputMuteOnPathEl = document.getElementById('output_mute_on_path');
  var outputMuteOnBodyEl = document.getElementById('output_mute_on_body');
  var outputMuteOffPathEl = document.getElementById('output_mute_off_path');
  var outputMuteOffBodyEl = document.getElementById('output_mute_off_body');
  var outputDiscManufacturerEl = document.getElementById('output_disc_manufacturer');
  var outputDiscModelEl = document.getElementById('output_disc_model');
  var outputDiscNameEl = document.getElementById('output_disc_name');
  var outputAdvancedEl = document.getElementById('output_advanced');
  var outputUseRawEl = document.getElementById('output_use_raw');
  var outputJsonEl = document.getElementById('output_json');
  var outputTestBtn = document.getElementById('output_test_btn');
  var outputSaveBtn = document.getElementById('output_save_btn');
  var outputCancelBtn = document.getElementById('output_cancel_btn');
  var outputSetup = document.getElementById('output_setup');
  var outputSetupTitle = document.getElementById('output_setup_title');
  var outputSetupFields = document.getElementById('output_setup_fields');
  var outputPairPinLabel = document.getElementById('output_pair_pin_label');
  var outputPairPinEl = document.getElementById('output_pair_pin');
  var outputPairBtn = document.getElementById('output_pair_btn');
  var outputSetupSaveBtn = document.getElementById('output_setup_save_btn');
  var outputSetupCancelBtn = document.getElementById('output_setup_cancel_btn');
  var outputSetupMsg = document.getElementById('output_setup_msg');
  var logsVisible = false;
  var sessionPin = '';
  var pinCardShown = false;
  var watcherOnline = false;
  var dirty = false;
  var listening = false;
  var learnBaseline = -1;
  var learnDeadline = 0;
  var learnTimer = null;
  var loadInFlight = false;
  var forceLoadPending = false;
  var learnPollInFlight = false;
  var stateEpoch = 0;
  var learnSession = 0;
  var lastStatusKey = '';
  var lastStatusAge = '';
  var statusAgeEl = null;
  var configBusy = false;
  var discovering = false;
  var outputs = [];
  var outputsLoaded = false;
  var outputsLoadInFlight = false;
  var outputsLoadPending = false;
  var lastOutputListSig = '';
  var desiredOutput = 'wiim';
  var editingOutputId = '';
  var editorLoadSeq = 0;
  var outputOpInFlight = false;
  var setupOutputId = '';
  var setupFieldInputs = [];
  var unlocking = false;
  var unlockSeq = 0;
  var LEARN_HINT = 'Click the button, then press any controller button or chord (up to 4) and release to bind it.';

  function apiFetch(url, opts) {
    var options = opts || {};
    var headers = {};
    if (options.headers) {
      for (var key in options.headers) {
        if (Object.prototype.hasOwnProperty.call(options.headers, key)) {
          headers[key] = options.headers[key];
        }
      }
    }
    if (sessionPin) headers['X-PS5Vol-Pin'] = sessionPin;
    options.headers = headers;
    return fetch(url, options);
  }

  var BUTTONS = __BUTTONS__;

  function maskParts(mask) {
    var parts = [];
    for (var i = 0; i < BUTTONS.length; i++) {
      if (mask & BUTTONS[i].bit) parts.push(BUTTONS[i]);
    }
    return parts;
  }

  function maskToLabel(mask) {
    var parts = maskParts(mask);
    var out = [];
    for (var i = 0; i < parts.length; i++) out.push(parts[i].label);
    return out.join(' + ');
  }

  function maskToIds(mask) {
    var parts = maskParts(mask);
    var out = [];
    for (var i = 0; i < parts.length; i++) out.push(parts[i].id);
    return out.join('+');
  }

  function idsToLabel(ids) {
    if (!ids) return 'R3';
    var wanted = ids.split('+');
    var out = [];
    for (var i = 0; i < wanted.length; i++) {
      var label = wanted[i];
      for (var j = 0; j < BUTTONS.length; j++) {
        if (BUTTONS[j].id === wanted[i]) { label = BUTTONS[j].label; break; }
      }
      out.push(label);
    }
    return out.join(' + ');
  }

  function setModifierValue(ids) {
    modEl.value = ids || 'r3';
    if (!listening) modBtn.textContent = idsToLabel(modEl.value);
  }

  function setText(el, text) {
    if (el && el.textContent !== text) el.textContent = text;
  }

  function setHtml(el, html) {
    if (el && el.innerHTML !== html) el.innerHTML = html;
  }

  function setOutputMsg(text, cls) {
    setText(outputMsgEl, text || '');
    var clsName = 'msg' + (cls ? ' ' + cls : '');
    if (outputMsgEl && outputMsgEl.className !== clsName)
      outputMsgEl.className = clsName;
  }

  function setSetupMsg(text, cls) {
    setText(outputSetupMsg, text || '');
    var clsName = 'msg' + (cls ? ' ' + cls : '');
    if (outputSetupMsg && outputSetupMsg.className !== clsName)
      outputSetupMsg.className = clsName;
  }

  function resetStatusCache() {
    lastStatusKey = '';
    lastStatusAge = '';
    statusAgeEl = null;
  }

  function showMsg(text, cls) {
    setText(msgEl, text || '');
    var clsName = 'msg' + (cls ? ' ' + cls : '');
    if (msgEl.className !== clsName) msgEl.className = clsName;
  }

  function apiJsonError(r) {
    return r.json().catch(function () { return {}; }).then(function (j) {
      if (!j || typeof j !== 'object') j = {};
      throw new Error(j.error || ('HTTP ' + r.status));
    });
  }

  function apiOkJson(r) {
    return r.json().catch(function () { return { ok: false, error: 'HTTP ' + r.status }; }).then(function (j) {
      if (!j || typeof j !== 'object') j = {};
      if (!r.ok || !j.ok) throw new Error(j.error || ('HTTP ' + r.status));
      return j;
    });
  }

  function escapeHtml(value) {
    return String(value == null ? '' : value).replace(/[&<>"']/g, function (c) {
      if (c === '&') return '&amp;';
      if (c === '<') return '&lt;';
      if (c === '>') return '&gt;';
      if (c === '"') return '&quot;';
      return '&#39;';
    });
  }

  function setConfigBusy(busy) {
    configBusy = busy;
    ipEl.disabled = busy;
    schemeEl.disabled = busy;
    stepEl.disabled = busy;
    axisEl.disabled = busy;
    modBtn.disabled = busy;
    newPinEl.disabled = busy;
    clearPinEl.disabled = busy;
    discoverBtn.disabled = busy || discovering;
    saveBtn.disabled = busy;
    testBtn.disabled = busy;
    if (outputSelect) outputSelect.disabled = busy;
  }

  function renderStatus(j) {
    var savedIp = j.wiim_ip || '';
    var appliedIp =
      typeof j.applied_wiim_ip === 'string' ? j.applied_wiim_ip : savedIp;
    var savedScheme = j.wiim_scheme === 'http' ? 'http' : 'https';
    var appliedScheme =
      j.applied_wiim_scheme === 'http' ? 'http' :
      (j.applied_wiim_scheme === 'https' ? 'https' : savedScheme);
    var configured = !!(savedIp && savedIp.length);
    var schemeApplies = !j.output || j.output === 'wiim';
    var applying = configured &&
      (appliedIp !== savedIp ||
       (schemeApplies && appliedScheme !== savedScheme));
    var ok = !!(j.synced && configured && !applying);
    var clsName = 'card status ' + (ok ? 'ok' : (configured ? 'warn' : 'off'));
    if (statusEl.className !== clsName) statusEl.className = clsName;
    if (!configured) {
      resetStatusCache();
      setHtml(statusEl, '<strong>Not configured.</strong><br><span>Enter the device IP address below and save.</span>');
      return;
    }
    if (applying) {
      resetStatusCache();
      setHtml(statusEl, '<strong>Applying new settings...</strong><br><span>Waiting for ' + escapeHtml(savedIp) + ' to connect.</span>');
      return;
    }
    if (!ok) {
      resetStatusCache();
      setHtml(statusEl, '<strong>Not reachable yet</strong><br><span>Trying ' + escapeHtml(appliedIp) + '. Check the IP, network and that the device is powered on.</span>');
      return;
    }
    var age = (typeof j.age_ms === 'number' && j.age_ms >= 0) ? Math.round(j.age_ms / 1000) : '?';
    var hasVolume = typeof j.volume === 'number' && j.volume >= 0;
    var mute = j.mute ? 'muted' : 'unmuted';
    var volumeText = hasVolume ? ('Volume ' + j.volume + ' / 100') : 'Volume unavailable';
    var muteText = hasVolume ? (' &middot; ' + mute) : '';
    var statusKey = savedIp + '|' + j.volume + '|' + mute;
    if (statusKey !== lastStatusKey) {
      lastStatusKey = statusKey;
      lastStatusAge = String(age);
      setHtml(statusEl, '<strong>Connected</strong> to ' + escapeHtml(savedIp) +
        '<br><span>' + volumeText + muteText + ' &middot; synced <span id="sync_age">' + age + 's</span> ago</span>');
      statusAgeEl = document.getElementById('sync_age');
    } else if (String(age) !== lastStatusAge) {
      lastStatusAge = String(age);
      if (statusAgeEl) setText(statusAgeEl, age + 's');
    }
  }

  function showPinGate(locked) {
    form.hidden = locked;
    diagnosticsCard.hidden = locked;
    if (outputsCard) outputsCard.hidden = locked;
    if (outputSetup && locked) outputSetup.hidden = true;
    if (locked) {
      pinCard.hidden = false;
      statusEl.className = 'card status off';
      resetStatusCache();
      setHtml(statusEl, '<strong>Settings locked.</strong><br><span>Enter the settings PIN to continue.</span>');
      if (!pinCardShown) {
        pinCardShown = true;
        pinInput.focus();
      }
    } else {
      pinCard.hidden = true;
      pinCardShown = false;
    }
  }

  function unlockSettings() {
    if (unlocking) return;
    var pin = pinInput.value;
    if (!pin) {
      pinMsg.textContent = 'Enter the PIN.';
      return;
    }
    unlocking = true;
    var seq = ++unlockSeq;
    pinBtn.disabled = true;
    pinInput.disabled = true;
    pinMsg.textContent = '';
    var previous = sessionPin;
    sessionPin = pin;
    ++stateEpoch;
    apiFetch('/api/config', { cache: 'no-store' }).then(function (r) {
      if (seq !== unlockSeq) return null;
      if (!r.ok) {
        if (r.status === 401) throw new Error('Incorrect PIN.');
        return apiJsonError(r);
      }
      return r.json();
    }).then(function (j) {
      if (seq !== unlockSeq || !j) return;
      pinInput.value = '';
      pinMsg.textContent = '';
      showPinGate(false);
      load(true);
    }).catch(function (e) {
      if (seq !== unlockSeq) return;
      sessionPin = previous;
      pinMsg.textContent = e.message;
    }).finally(function () {
      if (seq !== unlockSeq) return;
      unlocking = false;
      pinBtn.disabled = false;
      pinInput.disabled = false;
    });
  }

  function eventLabel(code) {
    if (code === 85) return 'volume down';
    if (code === 68) return 'volume up';
    if (code === 77) return 'mute';
    return '';
  }

  function ageText(ms) {
    if (typeof ms !== 'number' || ms < 0) return '';
    return ' (' + Math.round(ms / 1000) + 's ago)';
  }

  function renderRuntime(j) {
    watcherOnline = !!j.watcher_online;
    var watcherText = watcherOnline ? 'online' : 'offline';
    if (!watcherOnline && j.inject_gave_up) watcherText += ' (injection stopped)';
    else if (!watcherOnline && j.inject_failures > 0)
      watcherText += ' (inject failures: ' + j.inject_failures + ')';
    var tileText = j.tile_busy ? (j.tile_on ? 'adding' : 'removing')
                               : (j.tile_on ? 'installed' : 'not installed');
    if (j.tile_error) tileText += ' - ' + j.tile_error;
    setText(runtimeEl, 'Watcher: ' + watcherText + ' \u00b7 Tile: ' + tileText);

    var ev = eventLabel(j.last_event);
    setText(lastEventTextEl, ev || 'none');
    setText(lastEventAgeEl, ev ? ageText(j.last_event_age_ms) : '');
    setText(lastErrorTextEl, j.last_error || 'none');
    setText(lastErrorAgeEl, j.last_error ? ageText(j.last_error_age_ms) : '');
  }

  function outputById(id) {
    for (var i = 0; i < outputs.length; i++) {
      if (outputs[i].id === id) return outputs[i];
    }
    return null;
  }

  function syncOutputSelection() {
    if (!outputSelect || !outputsLoaded) return;
    if (dirty) return;
    var want = desiredOutput || 'wiim';
    if (outputById(want)) outputSelect.value = want;
    else if (outputs.length && !outputSelect.value) outputSelect.value = outputs[0].id;
  }

  function renderOutputOptions() {
    if (!outputSelect) return;
    var current = outputSelect.value;
    var want = (!dirty && desiredOutput) ? desiredOutput
      : (current || desiredOutput || 'wiim');
    outputSelect.textContent = '';
    for (var i = 0; i < outputs.length; i++) {
      var o = outputs[i];
      var opt = document.createElement('option');
      opt.value = o.id;
      opt.textContent = o.name + (o.builtin ? ' (built-in)' : '') +
        (o.id !== o.name ? ' - ' + o.id : '');
      outputSelect.appendChild(opt);
    }
    if (outputById(want)) outputSelect.value = want;
    else if (outputs.length) outputSelect.value = outputs[0].id;
  }

  function renderOutputList() {
    if (!outputsListEl) return;
    var activeId = (!dirty && desiredOutput) ? desiredOutput
      : (outputSelect.value || desiredOutput || 'wiim');
    var sig = activeId + '|';
    for (var s = 0; s < outputs.length; s++) {
      var so = outputs[s];
      sig += (so.id || '') + '\x1f' + (so.name || '') + '\x1f' +
        (so.builtin ? '1' : '0') + '\x1f' +
        (so.supports_pairing ? '1' : '0') + '\x1f' +
        (Array.isArray(so.credential_keys) ? so.credential_keys.join(',') : '') +
        '\x1f' +
        (Array.isArray(so.auth_set) ? so.auth_set.join(',') : '') + '\x1e';
    }
    if (sig === lastOutputListSig) return;
    lastOutputListSig = sig;
    outputsListEl.textContent = '';
    for (var i = 0; i < outputs.length; i++) {
      (function (o) {
        var row = document.createElement('div');
        row.className = 'output-row';
        var info = document.createElement('div');
        info.className = 'output-info';
        var name = document.createElement('div');
        name.className = 'output-name';
        name.textContent = o.name || o.id;
        var meta = document.createElement('div');
        meta.className = 'output-meta';
        meta.textContent = o.id + (o.builtin ? ' - built-in' : ' - custom') +
          (o.id === activeId ? ' - active' : '');
        info.appendChild(name);
        info.appendChild(meta);
        row.appendChild(info);
        if (!o.builtin) {
          var editBtn = document.createElement('button');
          editBtn.type = 'button';
          editBtn.className = 'secondary-btn';
          editBtn.textContent = 'Edit';
          editBtn.addEventListener('click', function () { openOutputEditorFor(o.id); });
          var delBtn = document.createElement('button');
          delBtn.type = 'button';
          delBtn.className = 'secondary-btn danger-btn';
          delBtn.textContent = 'Delete';
          delBtn.addEventListener('click', function () { deleteOutputProfile(o.id); });
          row.appendChild(editBtn);
          row.appendChild(delBtn);
        }
        var keys = Array.isArray(o.credential_keys) ? o.credential_keys : [];
        if (o.builtin && (keys.length || o.supports_pairing)) {
          var setupBtn = document.createElement('button');
          setupBtn.type = 'button';
          setupBtn.className = 'secondary-btn';
          setupBtn.textContent = 'Setup';
          setupBtn.addEventListener('click', function () { openOutputSetup(o); });
          row.appendChild(setupBtn);
        }
        outputsListEl.appendChild(row);
      })(outputs[i]);
    }
  }

  function loadOutputs(force) {
    if (outputsLoadInFlight) {
      if (force) outputsLoadPending = true;
      return;
    }
    if (outputsLoaded && !force) return;
    outputsLoadInFlight = true;
    apiFetch('/api/outputs', { cache: 'no-store' }).then(function (r) {
      if (r.status === 401 || r.status === 429) return null;
      if (!r.ok) return apiJsonError(r);
      return r.json();
    }).then(function (j) {
      if (!j) return;
      outputs = Array.isArray(j.outputs) ? j.outputs : [];
      outputsLoaded = true;
      if (j.active && !dirty) desiredOutput = j.active;
      renderOutputOptions();
      renderOutputList();
    }).catch(function (e) {
      if (pinCard.hidden) setOutputMsg('Could not load outputs: ' + e.message, 'bad');
    }).finally(function () {
      outputsLoadInFlight = false;
      if (outputsLoadPending) {
        outputsLoadPending = false;
        loadOutputs(true);
      }
    });
  }

  function profileNeedsRaw(p) {
    if (!p || typeof p !== 'object') return true;
    if (p.description) return true;
    var st = p.status || {};
    var volume = p.volume || {};
    if (volume.mode && volume.mode !== 'absolute') return true;
    var volParser = st.volume || {};
    var muteParser = st.mute || {};
    if (volParser.scale !== undefined || muteParser.scale !== undefined)
      return true;
    if (st.mute && ((st.mute.type || '') !== (volParser.type || '')))
      return true;
    if (st.method && st.method !== 'GET') return true;
    if (st.headers || st.body) return true;
    var cmds = p.commands || {};
    var keys = ['volume_up', 'volume_down', 'mute_on', 'mute_off', 'mute_toggle'];
    for (var k in cmds) {
      if (!Object.prototype.hasOwnProperty.call(cmds, k)) continue;
      if (keys.indexOf(k) < 0) return true;
      var arr = cmds[k];
      if (!Array.isArray(arr) || arr.length !== 1) return true;
      var step = arr[0] || {};
      if (step.headers || step.method === 'PUT' || step.method === 'GET') {
        if (k === 'mute_on' || k === 'mute_off') return true;
      }
      if (step.headers) return true;
    }
    if (cmds.mute_toggle) return true;
    var up = cmds.volume_up && cmds.volume_up[0];
    var down = cmds.volume_down && cmds.volume_down[0];
    var baseMethod = (up && up.method) || 'GET';
    if (cmds.mute_on && cmds.mute_off) {
      var mon = cmds.mute_on[0] || {};
      var moff = cmds.mute_off[0] || {};
      if ((mon.method || 'GET') !== (moff.method || 'GET')) return true;
      if ((mon.method || 'GET') !== baseMethod ||
          (moff.method || 'GET') !== baseMethod)
        return true;
    }
    if (up && down) {
      if ((up.method || 'GET') !== (down.method || 'GET') ||
          (up.path || '') !== (down.path || '') ||
          (up.body || '') !== (down.body || ''))
        return true;
    }
    if (p.base && p.base.path) {
      // Form supports base path; keep in form mode.
    }
    return false;
  }

  function firstCommandStep(cmds, key) {
    var arr = cmds && cmds[key];
    return Array.isArray(arr) && arr.length ? (arr[0] || {}) : {};
  }

  function populateOutputForm(p, raw) {
    p = p && typeof p === 'object' ? p : {};
    outputIdEl.value = p.id || '';
    outputNameEl.value = p.name || '';
    outputSchemeEl.value = (p.base && p.base.scheme === 'https') ? 'https' : 'http';
    outputPortEl.value = String((p.base && typeof p.base.port === 'number') ? p.base.port : 0);
    outputBasePathEl.value = (p.base && p.base.path) || '';
    outputVolumeMinEl.value = String((p.volume && typeof p.volume.min === 'number') ? p.volume.min : 0);
    outputVolumeMaxEl.value = String((p.volume && typeof p.volume.max === 'number') ? p.volume.max : 100);
    outputUnmuteEl.checked = !p.volume || p.volume.unmute_on_volume !== false;
    var st = p.status || {};
    outputStatusPathEl.value = st.path || '';
    var volParser = st.volume || {};
    outputStatusParserEl.value = volParser.type === 'regex' ? 'regex' : 'json';
    outputVolumeExprEl.value = volParser.type === 'regex'
      ? (volParser.pattern || '') : (volParser.path || '');
    var muteParser = st.mute || {};
    outputMuteExprEl.value = muteParser.type === 'regex'
      ? (muteParser.pattern || '') : (muteParser.path || '');
    var cmds = p.commands || {};
    var up = firstCommandStep(cmds, 'volume_up');
    var upMethod = up.method || 'GET';
    outputCommandMethodEl.value = upMethod === 'GET' || upMethod === 'PUT'
      ? upMethod : 'POST';
    outputVolumePathEl.value = up.path || '';
    outputVolumeBodyEl.value = up.body || '';
    var mon = firstCommandStep(cmds, 'mute_on');
    var moff = firstCommandStep(cmds, 'mute_off');
    outputMuteOnPathEl.value = mon.path || '';
    outputMuteOnBodyEl.value = mon.body || '';
    outputMuteOffPathEl.value = moff.path || '';
    outputMuteOffBodyEl.value = moff.body || '';
    var disc = p.discovery || {};
    outputDiscManufacturerEl.value = Array.isArray(disc.manufacturer) ? disc.manufacturer.join(', ') : '';
    outputDiscModelEl.value = Array.isArray(disc.model) ? disc.model.join(', ') : '';
    outputDiscNameEl.value = Array.isArray(disc.name) ? disc.name.join(', ') : '';
    outputJsonEl.value = raw || JSON.stringify(p, null, 2);
    outputUseRawEl.checked = profileNeedsRaw(p);
    outputAdvancedEl.open = outputUseRawEl.checked;
    outputEditor.hidden = false;
    outputTestBtn.disabled = false;
    outputSaveBtn.disabled = false;
  }

  function openNewOutputEditor() {
    if (outputOpInFlight) return;
    ++editorLoadSeq;
    closeOutputSetup();
    editingOutputId = '';
    outputIdEl.disabled = false;
    outputEditorTitle.textContent = 'New custom HTTP output';
    populateOutputForm({
      schema: 1,
      id: '',
      name: '',
      base: { scheme: 'http', port: 0, path: '' },
      volume: { min: 0, max: 100, unmute_on_volume: true },
      status: {
        method: 'GET',
        path: '/api/status',
        volume: { type: 'json', path: 'volume' },
        mute: { type: 'json', path: 'muted' }
      },
      commands: {
        volume_up: [{ method: 'POST', path: '/api/volume', body: '{"volume":{target}}' }],
        volume_down: [{ method: 'POST', path: '/api/volume', body: '{"volume":{target}}' }],
        mute_on: [{ method: 'POST', path: '/api/mute', body: '{"muted":true}' }],
        mute_off: [{ method: 'POST', path: '/api/mute', body: '{"muted":false}' }]
      }
    }, '');
    outputUseRawEl.checked = false;
    outputAdvancedEl.open = false;
    setOutputMsg('');
    outputIdEl.focus();
  }

  function openOutputEditorFor(id) {
    if (outputOpInFlight) return;
    var seq = ++editorLoadSeq;
    closeOutputSetup();
    apiFetch('/api/outputs/' + encodeURIComponent(id), { cache: 'no-store' }).then(function (r) {
      if (!r.ok) return apiJsonError(r);
      return r.json();
    }).then(function (j) {
      if (seq !== editorLoadSeq) return;
      if (!j || typeof j.raw !== 'string') {
        setOutputMsg('Could not read profile JSON.', 'bad');
        return;
      }
      var p;
      try {
        p = JSON.parse(j.raw);
      } catch (e) {
        setOutputMsg('Stored profile JSON is invalid: ' + e.message, 'bad');
        return;
      }
      editingOutputId = id;
      outputIdEl.disabled = true;
      outputEditorTitle.textContent = 'Edit custom output';
      populateOutputForm(p, j.raw);
      setOutputMsg('');
    }).catch(function (e) {
      if (seq !== editorLoadSeq) return;
      setOutputMsg('Could not load profile: ' + e.message, 'bad');
    });
  }

  function closeOutputEditor() {
    ++editorLoadSeq;
    editingOutputId = '';
    outputIdEl.disabled = false;
    outputEditor.hidden = true;
    outputUseRawEl.checked = false;
    setOutputMsg('');
  }

  function buildProfileFromForm() {
    var id = outputIdEl.value.trim();
    var name = outputNameEl.value.trim();
    if (!/^[A-Za-z0-9_.-]{1,48}$/.test(id))
      throw new Error('Profile ID must be 1-48 characters of letters, digits, dot, dash or underscore.');
    if (!name) throw new Error('Enter a display name.');
    var portText = outputPortEl.value.trim() || '0';
    if (!/^\d+$/.test(portText) || +portText > 65535)
      throw new Error('Port must be an integer from 0 to 65535.');
    var minText = outputVolumeMinEl.value.trim();
    var maxText = outputVolumeMaxEl.value.trim();
    if (!/^-?\d+$/.test(minText) || !/^-?\d+$/.test(maxText))
      throw new Error('Volume min/max must be integers.');
    var vmin = +minText;
    var vmax = +maxText;
    if (vmax <= vmin) throw new Error('Volume max must be greater than volume min.');
    var basePath = outputBasePathEl.value.trim();
    if (basePath && !/^\/\S*$/.test(basePath))
      throw new Error('Base path must start with / and contain no spaces.');
    var statusPath = outputStatusPathEl.value.trim();
    if (!/^\/\S*$/.test(statusPath))
      throw new Error('Status path must start with / and contain no spaces.');
    var parserType = outputStatusParserEl.value === 'regex' ? 'regex' : 'json';
    var volumeExpr = outputVolumeExprEl.value.trim();
    if (!volumeExpr) throw new Error('Enter the status volume field or regex.');
    var status = { method: 'GET', path: statusPath };
    status.volume = parserType === 'regex'
      ? { type: 'regex', pattern: volumeExpr }
      : { type: 'json', path: volumeExpr };
    var muteExpr = outputMuteExprEl.value.trim();
    if (muteExpr) {
      status.mute = parserType === 'regex'
        ? { type: 'regex', pattern: muteExpr }
        : { type: 'json', path: muteExpr };
    }
    var method = outputCommandMethodEl.value;
    if (method !== 'GET' && method !== 'POST' && method !== 'PUT') method = 'POST';
    var volPath = outputVolumePathEl.value.trim();
    if (!/^\/\S*$/.test(volPath))
      throw new Error('Volume command path must start with / and contain no spaces.');
    var volBody = outputVolumeBodyEl.value;
    function makeStep(path, body) {
      var step = { method: method, path: path };
      if (body) step.body = body;
      return step;
    }
    var commands = {
      volume_up: [makeStep(volPath, volBody)],
      volume_down: [makeStep(volPath, volBody)]
    };
    var monPath = outputMuteOnPathEl.value.trim();
    var moffPath = outputMuteOffPathEl.value.trim();
    if (monPath || moffPath) {
      if (!/^\/\S*$/.test(monPath) || !/^\/\S*$/.test(moffPath))
        throw new Error('Provide both mute-on and mute-off paths starting with /, or leave both blank.');
      commands.mute_on = [makeStep(monPath, outputMuteOnBodyEl.value)];
      commands.mute_off = [makeStep(moffPath, outputMuteOffBodyEl.value)];
    }
    function parsePatternList(el, label) {
      var raw = el.value.trim();
      if (!raw) return [];
      var parts = raw.split(',');
      var out = [];
      for (var i = 0; i < parts.length; i++) {
        var item = parts[i].trim();
        if (!item) continue;
        if (item.length > 128)
          throw new Error(label + ' patterns must be 128 characters or fewer.');
        if (out.length >= 8)
          throw new Error(label + ' supports up to 8 patterns.');
        out.push(item);
      }
      return out;
    }
    var discovery = {};
    var discM = parsePatternList(outputDiscManufacturerEl, 'Manufacturer');
    var discModel = parsePatternList(outputDiscModelEl, 'Model');
    var discName = parsePatternList(outputDiscNameEl, 'Name');
    if (discM.length) discovery.manufacturer = discM;
    if (discModel.length) discovery.model = discModel;
    if (discName.length) discovery.name = discName;
    var profile = {
      schema: 1,
      id: id,
      name: name,
      base: { scheme: outputSchemeEl.value === 'https' ? 'https' : 'http',
              port: +portText, path: basePath },
      volume: { min: vmin, max: vmax, unmute_on_volume: outputUnmuteEl.checked },
      status: status,
      commands: commands
    };
    if (discM.length || discModel.length || discName.length)
      profile.discovery = discovery;
    return profile;
  }

  function profileForRequest() {
    if (outputUseRawEl.checked) {
      var raw = outputJsonEl.value;
      var parsed;
      try {
        parsed = JSON.parse(raw);
      } catch (e) {
        throw new Error('Invalid JSON: ' + e.message);
      }
      if (!parsed || typeof parsed !== 'object' || Array.isArray(parsed))
        throw new Error('Profile JSON must be an object.');
      return { raw: raw, obj: parsed };
    }
    var obj = buildProfileFromForm();
    var text = JSON.stringify(obj, null, 2);
    outputJsonEl.value = text;
    return { raw: text, obj: obj };
  }

  function testOutputProfile() {
    if (outputOpInFlight) return;
    var prof;
    try {
      prof = profileForRequest();
    } catch (e) {
      setOutputMsg(e.message, 'bad');
      return;
    }
    var ip = ipEl.value.trim();
    if (!/^\d{1,3}(\.\d{1,3}){3}$/.test(ip)) {
      setOutputMsg('Enter the amplifier/device IP address above before testing.', 'bad');
      return;
    }
    var step = stepEl.value.trim();
    if (!/^\d+$/.test(step) || +step < 1 || +step > 20) {
      setOutputMsg('Volume step must be a whole number from 1 to 20.', 'bad');
      return;
    }
    outputOpInFlight = true;
    outputTestBtn.disabled = true;
    setOutputMsg('Testing output status...', '');
    apiFetch('/api/outputs/test', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ ip: ip, step: +step, profile: prof.obj })
    }).then(function (r) {
      if (!r.ok) return apiJsonError(r);
      return r.json();
    }).then(function (j) {
      setOutputMsg('Status OK: volume ' + j.volume + '/100, ' +
        (j.mute ? 'muted' : 'unmuted') + '.', 'good');
    }).catch(function (e) {
      setOutputMsg('Test failed: ' + e.message, 'bad');
    }).finally(function () {
      outputOpInFlight = false;
      outputTestBtn.disabled = false;
    });
  }

  function saveOutputProfile() {
    if (outputOpInFlight) return;
    var prof;
    try {
      prof = profileForRequest();
    } catch (e) {
      setOutputMsg(e.message, 'bad');
      return;
    }
    var pid = prof.obj && typeof prof.obj.id === 'string' ? prof.obj.id.trim() : '';
    if (!/^[A-Za-z0-9_.-]{1,48}$/.test(pid)) {
      setOutputMsg('Profile ID must be 1-48 characters of letters, digits, dot, dash or underscore.', 'bad');
      return;
    }
    outputOpInFlight = true;
    outputSaveBtn.disabled = true;
    setOutputMsg('Saving profile...', '');
    apiFetch('/api/outputs/custom:' + encodeURIComponent(pid), {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: prof.raw
    }).then(function (r) {
      if (!r.ok) return apiJsonError(r);
      return r.json();
    }).then(function () {
      editingOutputId = 'custom:' + pid;
      outputIdEl.disabled = true;
      outputsLoaded = false;
      loadOutputs(true);
      setOutputMsg('Saved custom output "' + (prof.obj.name || pid) +
        '". Select it above and click Save & apply to activate.', 'good');
    }).catch(function (e) {
      setOutputMsg('Could not save profile: ' + e.message, 'bad');
    }).finally(function () {
      outputOpInFlight = false;
      outputSaveBtn.disabled = false;
    });
  }

  function deleteOutputProfile(id) {
    if (outputOpInFlight) return;
    if (typeof confirm === 'function' &&
        !confirm('Delete custom output "' + id + '"?'))
      return;
    outputOpInFlight = true;
    setOutputMsg('Deleting profile...', '');
    apiFetch('/api/outputs/' + encodeURIComponent(id), { method: 'DELETE' }).then(function (r) {
      if (!r.ok) return apiJsonError(r);
      return r.json();
    }).then(function () {
      if (editingOutputId === id) closeOutputEditor();
      outputsLoaded = false;
      loadOutputs(true);
      setOutputMsg('Deleted custom output.', 'good');
    }).catch(function (e) {
      setOutputMsg('Could not delete profile: ' + e.message, 'bad');
    }).finally(function () {
      outputOpInFlight = false;
    });
  }

  function openOutputSetup(o) {
    if (outputOpInFlight) return;
    closeOutputEditor();
    setupOutputId = o.id || '';
    setupFieldInputs = [];
    outputSetupFields.textContent = '';
    var keys = Array.isArray(o.credential_keys) ? o.credential_keys : [];
    var authSet = Array.isArray(o.auth_set) ? o.auth_set : [];
    for (var i = 0; i < keys.length; i++) {
      var key = keys[i];
      var label = document.createElement('label');
      label.textContent = key;
      var input = document.createElement('input');
      input.type = (key === 'entity_id' || key === 'pid' || key === 'username') ? 'text' : 'password';
      input.id = 'output_setup_field_' + key;
      input.maxLength = 1024;
      input.autocomplete = 'off';
      input.placeholder = authSet.indexOf(key) >= 0 ? 'Saved - leave blank to keep' : '';
      outputSetupFields.appendChild(label);
      outputSetupFields.appendChild(input);
      setupFieldInputs.push({ key: key, el: input });
    }
    outputSetupTitle.textContent = o.name || o.id;
    var pairing = !!o.supports_pairing;
    outputPairBtn.hidden = !pairing;
    outputPairPinLabel.hidden = !pairing;
    outputPairPinEl.hidden = !pairing;
    outputPairPinEl.value = '';
    outputPairPinEl.placeholder = o.id === 'vizio'
      ? 'Click Pair, then enter the TV PIN'
      : 'Usually not needed; accept on the TV';
    setSetupMsg('');
    outputSetup.hidden = false;
  }

  function closeOutputSetup() {
    setupOutputId = '';
    setupFieldInputs = [];
    outputSetup.hidden = true;
    setSetupMsg('');
  }

  function saveOutputSetup() {
    if (!setupOutputId || outputOpInFlight) return;
    var id = setupOutputId;
    var inputs = setupFieldInputs.slice();
    var payload = {};
    var count = 0;
    for (var i = 0; i < inputs.length; i++) {
      var item = inputs[i];
      if (item.el.value !== '') {
        payload[item.key] = item.el.value;
        count++;
      }
    }
    if (!count) {
      setSetupMsg('Enter a value to save.', 'bad');
      return;
    }
    outputOpInFlight = true;
    outputSetupSaveBtn.disabled = true;
    setSetupMsg('Saving credentials...', '');
    apiFetch('/api/outputs/' + encodeURIComponent(id) + '/auth', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(payload)
    }).then(function (r) {
      if (!r.ok) return apiJsonError(r);
      return r.json();
    }).then(function () {
      for (var i = 0; i < inputs.length; i++) inputs[i].el.value = '';
      if (setupOutputId === id) setSetupMsg('Credentials saved.', 'good');
      outputsLoaded = false;
      loadOutputs(true);
    }).catch(function (e) {
      if (setupOutputId === id)
        setSetupMsg('Could not save credentials: ' + e.message, 'bad');
    }).finally(function () {
      outputOpInFlight = false;
      outputSetupSaveBtn.disabled = false;
    });
  }

  function pairOutputSetup() {
    if (!setupOutputId || outputOpInFlight) return;
    var id = setupOutputId;
    var ip = ipEl.value.trim();
    if (!/^\d{1,3}(\.\d{1,3}){3}$/.test(ip)) {
      setSetupMsg('Enter the TV/device IPv4 address above first.', 'bad');
      return;
    }
    outputOpInFlight = true;
    outputPairBtn.disabled = true;
    setSetupMsg('Pairing...', '');
    apiFetch('/api/outputs/' + encodeURIComponent(id) + '/pair', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ ip: ip, pin: outputPairPinEl.value.trim() })
    }).then(function (r) {
      if (!r.ok) return apiJsonError(r);
      return r.json();
    }).then(function (j) {
      if (setupOutputId !== id) return;
      if (j.need_pin) {
        setSetupMsg(j.message || 'Enter the PIN shown on the TV, then click Pair again.', '');
        outputPairPinEl.focus();
        return;
      }
      outputPairPinEl.value = '';
      setSetupMsg(j.message || 'Paired.', 'good');
      outputsLoaded = false;
      loadOutputs(true);
    }).catch(function (e) {
      if (setupOutputId === id)
        setSetupMsg('Pairing failed: ' + e.message, 'bad');
    }).finally(function () {
      outputOpInFlight = false;
      outputPairBtn.disabled = false;
    });
  }

  function load(forceFields) {
    if (loadInFlight) {
      if (forceFields) forceLoadPending = true;
      return;
    }
    loadInFlight = true;
    var epoch = stateEpoch;
    apiFetch('/api/config', { cache: 'no-store' }).then(function (r) {
      if (epoch !== stateEpoch) return null;
      if (r.status === 401 || r.status === 429) {
        sessionPin = '';
        showPinGate(true);
        if (r.status === 429)
          pinMsg.textContent = 'Too many PIN attempts; wait a few seconds and try again.';
        return null;
      }
      if (!r.ok) return apiJsonError(r);
      return r.json();
    }).then(function (j) {
      if (epoch !== stateEpoch || !j) return;
      showPinGate(false);
      if (j.version) setText(versionEl, j.version);
      if (pinStateEl)
        setText(pinStateEl, 'PIN protection: ' + (j.pin_set ? 'On' : 'Off'));
      if (j.output) desiredOutput = j.output;
      renderRuntime(j);
      if (!listening && (forceFields || !dirty)) {
        ipEl.value = j.wiim_ip || '';
        schemeEl.value = j.wiim_scheme === 'http' ? 'http' : 'https';
        stepEl.value = j.volume_step || 1;
        setModifierValue(j.control_modifier || 'r3');
        axisEl.value = j.control_axis || 'right_y';
      }
      if (!outputsLoaded) loadOutputs(false);
      else if (!dirty) {
        syncOutputSelection();
        renderOutputList();
      }
      renderStatus(j);
    }).catch(function (e) {
      if (epoch !== stateEpoch) return;
      statusEl.className = 'card status off';
      resetStatusCache();
      setText(statusEl, 'Settings service unavailable: ' + e.message);
      /* Keep diagnostics reachable because /api/logs is allowed while
       * config.ini is unreadable/oversized. */
      diagnosticsCard.hidden = false;
    }).finally(function () {
      loadInFlight = false;
      if (forceLoadPending) {
        forceLoadPending = false;
        load(true);
      }
    });
  }

  function stopLearning(text) {
    ++learnSession;
    learnPollInFlight = false;
    if (learnTimer) { clearInterval(learnTimer); learnTimer = null; }
    listening = false;
    modBtn.classList.remove('listening');
    modBtn.textContent = idsToLabel(modEl.value);
    if (text) learnMsg.textContent = text;
  }

  function startLearning() {
    if (listening) {
      stopLearning('Binding cancelled. ' + LEARN_HINT);
      return;
    }
    if (!watcherOnline) {
      learnMsg.textContent = 'Watcher is not online yet. Wait for the ready notification or check Diagnostics.';
      return;
    }
    var session = ++learnSession;
    learnPollInFlight = false;
    listening = true;
    learnDeadline = Date.now() + 10000;
    modBtn.classList.add('listening');
    modBtn.textContent = 'Press a button or chord...';
    learnMsg.textContent = 'Listening... press a button or chord (up to 4), then release to confirm. Click again to cancel.';
    apiFetch('/api/learn?start=1', { cache: 'no-store' }).then(function (r) {
      if (!r.ok) return apiJsonError(r);
      return r.json();
    }).then(function (base) {
      if (!listening || session !== learnSession) return;
      learnBaseline = base.completed_seq || 0;
      learnTimer = setInterval(function () {
        if (!listening || session !== learnSession || learnPollInFlight) return;
        if (Date.now() > learnDeadline) {
          stopLearning('No controller input detected. Click to try again.');
          return;
        }
        learnPollInFlight = true;
        apiFetch('/api/learn', { cache: 'no-store' }).then(function (r) {
          if (!r.ok) return apiJsonError(r);
          return r.json();
        }).then(function (j) {
          if (!listening || session !== learnSession) return;
          if (j.current_mask) {
            setText(learnMsg, 'Holding: ' + maskToLabel(j.current_mask) + ' - release to confirm.');
            return;
          }
          if (typeof j.completed_seq === 'number' && j.completed_seq > learnBaseline) {
            var mask = j.chord_mask >>> 0;
            var ids = maskToIds(mask);
            if (!ids) {
              stopLearning('No supported button detected. Click to try again.');
              return;
            }
            if (ids.split('+').length > 4) {
              stopLearning('Use 1 to 4 buttons. Click to try again.');
              return;
            }
            modEl.value = ids;
            dirty = true;
            showMsg('');
            stopLearning('Captured ' + maskToLabel(mask) + '. Click Save & apply to use it.');
          }
        }).catch(function (e) {
          if (!listening || session !== learnSession) return;
          stopLearning('Capture failed: ' + e.message + '. Click to try again.');
        }).finally(function () {
          if (session === learnSession) learnPollInFlight = false;
        });
      }, 100);
    }).catch(function (e) {
      if (session === learnSession && listening)
        stopLearning('Could not start capture: ' + e.message);
    });
  }

  function validateForm() {
    if (listening) stopLearning(LEARN_HINT);
    var ip = ipEl.value.trim();
    var scheme = schemeEl.value === 'http' ? 'http' : 'https';
    var step = stepEl.value.trim();
    var modifier = modEl.value || 'r3';
    var axis = axisEl.value;
    var newPin = newPinEl.value;
    var clearPin = clearPinEl.checked;
    var output = outputSelect.value || desiredOutput || 'wiim';
    if (!/^\d{1,3}(\.\d{1,3}){3}$/.test(ip)) {
      showMsg('Enter an IPv4 address like 192.168.1.50.', 'bad');
      return null;
    }
    if (!/^\d+$/.test(step) || +step < 1 || +step > 20) {
      showMsg('Volume step must be a whole number from 1 to 20.', 'bad');
      return null;
    }
    if (!/^[a-z0-9]+(\+[a-z0-9]+){0,3}$/.test(modifier)) {
      showMsg('The volume modifier is not valid. Click the button and bind it again.', 'bad');
      return null;
    }
    if (axis === 'dpad' && /(^|\+)(up|down)(\+|$)/.test(modifier)) {
      showMsg('D-pad up/down cannot be the modifier when the volume axis is D-pad.', 'bad');
      return null;
    }
    if (!clearPin && newPin && !/^[\x21-\x7e]{4,64}$/.test(newPin)) {
      showMsg('New PIN must be 4-64 visible characters with no spaces.', 'bad');
      return null;
    }
    return { ip: ip, scheme: scheme, step: step, modifier: modifier, axis: axis,
             newPin: newPin, clearPin: clearPin, output: output };
  }

  function saveConfig(data) {
    ++stateEpoch;
    return apiFetch('/api/config', {
      method: 'POST',
      headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
      body: new URLSearchParams({
        wiim_ip: data.ip,
        wiim_scheme: data.scheme,
        volume_step: data.step,
        control_modifier: data.modifier,
        control_axis: data.axis,
        output: data.output || 'wiim',
        new_pin: data.newPin || '',
        clear_pin: data.clearPin ? '1' : ''
      }).toString()
    }).then(apiOkJson);
  }

  function applySavedUi(data) {
    ++stateEpoch;
    dirty = false;
    learnMsg.textContent = LEARN_HINT;
    if (data) {
      if (data.clearPin) sessionPin = '';
      else if (data.newPin) sessionPin = data.newPin;
      if (data.output) desiredOutput = data.output;
    }
    if (pinStateEl)
      setText(pinStateEl, 'PIN protection: ' + (sessionPin ? 'On' : 'Off'));
    newPinEl.value = '';
    clearPinEl.checked = false;
  }

  function discoveredMatch(dev) {
    if (!dev || !Array.isArray(dev.matches)) return null;
    for (var i = 0; i < dev.matches.length; i++) {
      var m = dev.matches[i];
      if (m && outputById(m.id)) return m;
    }
    return null;
  }

  function useDiscovered(dev) {
    ipEl.value = dev.ip || '';
    dirty = true;
    showMsg('');
    var match = discoveredMatch(dev);
    if (match && outputSelect) {
      outputSelect.value = match.id;
      if (outputsLoaded) renderOutputList();
    }
    discoverMsg.textContent = 'Selected ' + (dev.name || 'device') +
      (dev.model ? ' (' + dev.model + ')' : '') + ' at ' + dev.ip +
      (match ? ' and output ' + (match.name || match.id) : '') +
      '. Click Save & apply.';
  }

  function renderDiscovered(list) {
    discoverList.textContent = '';
    for (var i = 0; i < list.length; i++) {
      (function (dev) {
        var b = document.createElement('button');
        b.type = 'button';
        b.className = 'dev-btn';
        var matches = [];
        if (Array.isArray(dev.matches)) {
          for (var j = 0; j < dev.matches.length; j++) {
            var m = dev.matches[j];
            if (m) matches.push(m.name || m.id);
          }
        }
        b.textContent = (dev.name || 'Device') +
          (dev.model ? ' - ' + dev.model : '') + ' - ' + dev.ip +
          (matches.length ? ' [' + matches.join(', ') + ']' : '');
        b.addEventListener('click', function () { useDiscovered(dev); });
        discoverList.appendChild(b);
      })(list[i]);
    }
  }

  function discoverWiiM() {
    if (discovering || configBusy) return;
    discovering = true;
    discoverBtn.disabled = true;
    discoverBtn.textContent = 'Searching...';
    discoverMsg.textContent = 'Searching the LAN for supported output devices...';
    discoverList.textContent = '';
    apiFetch('/api/discover', { cache: 'no-store' }).then(function (r) {
      if (!r.ok) return apiJsonError(r);
      return r.json();
    }).then(function (list) {
      if (!list || !list.length) {
        discoverMsg.textContent = 'No matching output device answered. Make sure it is powered on and on the same LAN; you can still type its IP.';
        return;
      }
      discoverMsg.textContent = 'Found ' + list.length + ' device' +
        (list.length === 1 ? '' : 's') + '. Click one to fill the IP field and select a matching output.';
      renderDiscovered(list);
    }).catch(function (e) {
      discoverMsg.textContent = 'Discovery failed: ' + e.message;
    }).finally(function () {
      discovering = false;
      discoverBtn.disabled = configBusy;
      discoverBtn.textContent = 'Discover devices on LAN';
    });
  }

  function testConnection() {
    var data = validateForm();
    if (!data) return;
    setConfigBusy(true);
    showMsg('Saving and testing connection...', '');
    saveConfig(data).then(function () {
      applySavedUi(data);
      var started = Date.now();
      function pollTest() {
        apiFetch('/api/config', { cache: 'no-store' }).then(function (r) {
          if (!r.ok) return apiJsonError(r);
          return r.json();
        }).then(function (j) {
          var appliedIp = typeof j.applied_wiim_ip === 'string' ?
            j.applied_wiim_ip : j.wiim_ip;
          var appliedScheme = typeof j.applied_wiim_scheme === 'string' ?
            j.applied_wiim_scheme : j.wiim_scheme;
          var needScheme = data.output === 'wiim';
          if (appliedIp === data.ip &&
              (!needScheme || appliedScheme === data.scheme) && j.synced) {
            showMsg('Connected to ' + data.ip + ' - volume ' + j.volume + '/100.', 'good');
            setConfigBusy(false);
            load(false);
            return;
          }
          if (Date.now() - started > 6000) {
            showMsg('No answer from ' + data.ip + '. Check the IP and that the selected output device is on the same network.', 'bad');
            setConfigBusy(false);
            load(false);
            return;
          }
          setTimeout(pollTest, 400);
        }).catch(function (e) {
          if (Date.now() - started > 6000) {
            showMsg('Could not read status while testing the connection: ' + e.message, 'bad');
            setConfigBusy(false);
            load(false);
          } else {
            setTimeout(pollTest, 400);
          }
        });
      }
      setTimeout(pollTest, 400);
    }).catch(function (e) {
      showMsg('Could not save: ' + e.message, 'bad');
      setConfigBusy(false);
    });
  }

  function postVolume(action, label) {
    volDownBtn.disabled = true;
    volUpBtn.disabled = true;
    muteBtn.disabled = true;
    apiFetch('/api/volume', {
      method: 'POST',
      headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
      body: new URLSearchParams({ action: action }).toString()
    }).then(apiOkJson).then(function () {
      showMsg(label + ' sent.', 'good');
      setTimeout(function () { load(false); }, 500);
    }).catch(function (e) {
      showMsg('Could not send ' + label.toLowerCase() + ': ' + e.message, 'bad');
    }).finally(function () {
      volDownBtn.disabled = false;
      volUpBtn.disabled = false;
      muteBtn.disabled = false;
    });
  }

  function fetchLogs() {
    logsBtn.disabled = true;
    logsRefreshBtn.disabled = true;
    apiFetch('/api/logs', { cache: 'no-store' }).then(function (r) {
      if (!r.ok) return apiJsonError(r);
      return r.json();
    }).then(function (j) {
      var text = '== volbridge.log ==\n' + (j.host || '(empty)') +
        '\n\n== shellui.log ==\n' + (j.watcher || '(empty)');
      if (j.crash) text += '\n\n== crash.log ==\n' + j.crash;
      logsEl.textContent = text;
      logsEl.hidden = false;
      logsRefreshBtn.hidden = false;
      logsVisible = true;
      logsBtn.textContent = 'Hide logs';
    }).catch(function (e) {
      logsEl.textContent = 'Could not load logs: ' + e.message;
      logsEl.hidden = false;
      logsRefreshBtn.hidden = false;
      logsVisible = true;
      logsBtn.textContent = 'Hide logs';
    }).finally(function () {
      logsBtn.disabled = false;
      logsRefreshBtn.disabled = false;
    });
  }

  function toggleLogs() {
    if (logsVisible) {
      logsVisible = false;
      logsEl.hidden = true;
      logsRefreshBtn.hidden = true;
      logsBtn.textContent = 'Show logs';
    } else {
      fetchLogs();
    }
  }

  function markDirty() { dirty = true; showMsg(''); }
  ipEl.addEventListener('input', markDirty);
  schemeEl.addEventListener('change', markDirty);
  stepEl.addEventListener('input', markDirty);
  axisEl.addEventListener('change', markDirty);
  outputSelect.addEventListener('change', markDirty);
  newOutputBtn.addEventListener('click', openNewOutputEditor);
  outputTestBtn.addEventListener('click', testOutputProfile);
  outputSaveBtn.addEventListener('click', saveOutputProfile);
  outputCancelBtn.addEventListener('click', closeOutputEditor);
  outputSetupSaveBtn.addEventListener('click', saveOutputSetup);
  outputSetupCancelBtn.addEventListener('click', closeOutputSetup);
  outputPairBtn.addEventListener('click', pairOutputSetup);
  modBtn.addEventListener('click', startLearning);
  discoverBtn.addEventListener('click', discoverWiiM);
  testBtn.addEventListener('click', testConnection);
  volDownBtn.addEventListener('click', function () { postVolume('down', 'Volume down'); });
  volUpBtn.addEventListener('click', function () { postVolume('up', 'Volume up'); });
  muteBtn.addEventListener('click', function () { postVolume('mute', 'Mute toggle'); });
  logsBtn.addEventListener('click', toggleLogs);
  logsRefreshBtn.addEventListener('click', fetchLogs);
  pinBtn.addEventListener('click', unlockSettings);
  pinInput.addEventListener('keydown', function (ev) {
    if (ev.key === 'Enter') {
      ev.preventDefault();
      unlockSettings();
    }
  });
  newPinEl.addEventListener('input', markDirty);
  clearPinEl.addEventListener('change', markDirty);

  form.addEventListener('submit', function (ev) {
    ev.preventDefault();
    var data = validateForm();
    if (!data) return;
    setConfigBusy(true);
    showMsg('Saving...', '');
    saveConfig(data).then(function () {
      applySavedUi(data);
      showMsg('Saved. Applying new settings...', 'good');
      setTimeout(function () { load(false); }, 900);
    }).catch(function (e) {
      showMsg('Could not save: ' + e.message, 'bad');
    }).finally(function () {
      setConfigBusy(false);
    });
  });

  load(true);
  setInterval(function () {
    if (!document.hidden) load(false);
  }, 2000);
  if (document.addEventListener) {
    document.addEventListener('visibilitychange', function () {
      if (!document.hidden) load(false);
    });
  }
})();

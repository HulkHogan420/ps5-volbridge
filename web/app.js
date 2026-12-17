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
      throw new Error(j.error || ('HTTP ' + r.status));
    });
  }

  function apiOkJson(r) {
    return r.json().catch(function () { return { ok: false, error: 'HTTP ' + r.status }; }).then(function (j) {
      if (!r.ok || !j.ok) throw new Error(j.error || ('HTTP ' + r.status));
      return j;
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
    var applying = configured &&
      (appliedIp !== savedIp || appliedScheme !== savedScheme);
    var ok = !!(j.synced && configured && !applying);
    var clsName = 'card status ' + (ok ? 'ok' : (configured ? 'warn' : 'off'));
    if (statusEl.className !== clsName) statusEl.className = clsName;
    if (!configured) {
      resetStatusCache();
      setHtml(statusEl, '<strong>Not configured.</strong><br><span>Enter the WiiM IP address below and save.</span>');
      return;
    }
    if (applying) {
      resetStatusCache();
      setHtml(statusEl, '<strong>Applying new settings...</strong><br><span>Waiting for ' + savedIp + ' to connect.</span>');
      return;
    }
    if (!ok) {
      resetStatusCache();
      setHtml(statusEl, '<strong>Not reachable yet</strong><br><span>Trying ' + appliedIp + '. Check the IP, network and that the WiiM is powered on.</span>');
      return;
    }
    var age = (typeof j.age_ms === 'number' && j.age_ms >= 0) ? Math.round(j.age_ms / 1000) : '?';
    var mute = j.mute ? 'muted' : 'unmuted';
    var statusKey = savedIp + '|' + j.volume + '|' + mute;
    if (statusKey !== lastStatusKey) {
      lastStatusKey = statusKey;
      lastStatusAge = String(age);
      setHtml(statusEl, '<strong>Connected</strong> to ' + savedIp +
        '<br><span>Volume ' + j.volume + ' / 100 &middot; ' + mute + ' &middot; synced <span id="sync_age">' + age + 's</span> ago</span>');
      statusAgeEl = document.getElementById('sync_age');
    } else if (String(age) !== lastStatusAge) {
      lastStatusAge = String(age);
      if (statusAgeEl) setText(statusAgeEl, age + 's');
    }
  }

  function showPinGate(locked) {
    form.hidden = locked;
    diagnosticsCard.hidden = locked;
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
    var pin = pinInput.value;
    if (!pin) {
      pinMsg.textContent = 'Enter the PIN.';
      return;
    }
    pinBtn.disabled = true;
    pinMsg.textContent = '';
    var previous = sessionPin;
    sessionPin = pin;
    ++stateEpoch;
    apiFetch('/api/config', { cache: 'no-store' }).then(function (r) {
      if (!r.ok) {
        if (r.status === 401) throw new Error('Incorrect PIN.');
        return apiJsonError(r);
      }
      return r.json();
    }).then(function () {
      pinInput.value = '';
      pinMsg.textContent = '';
      showPinGate(false);
      load(true);
    }).catch(function (e) {
      sessionPin = previous;
      pinMsg.textContent = e.message;
    }).finally(function () {
      pinBtn.disabled = false;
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
      renderRuntime(j);
      if (!listening && (forceFields || !dirty)) {
        ipEl.value = j.wiim_ip || '';
        schemeEl.value = j.wiim_scheme === 'http' ? 'http' : 'https';
        stepEl.value = j.volume_step || 1;
        setModifierValue(j.control_modifier || 'r3');
        axisEl.value = j.control_axis || 'right_y';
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
        }).catch(function () {}).finally(function () {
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
             newPin: newPin, clearPin: clearPin };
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
    }
    if (pinStateEl)
      setText(pinStateEl, 'PIN protection: ' + (sessionPin ? 'On' : 'Off'));
    newPinEl.value = '';
    clearPinEl.checked = false;
  }

  function useDiscovered(dev) {
    ipEl.value = dev.ip || '';
    dirty = true;
    showMsg('');
    discoverMsg.textContent = 'Selected ' + (dev.name || 'WiiM') +
      (dev.model ? ' (' + dev.model + ')' : '') + ' at ' + dev.ip +
      '. Click Save & apply.';
  }

  function renderDiscovered(list) {
    discoverList.textContent = '';
    for (var i = 0; i < list.length; i++) {
      (function (dev) {
        var b = document.createElement('button');
        b.type = 'button';
        b.className = 'dev-btn';
        b.textContent = (dev.name || 'WiiM') +
          (dev.model ? ' - ' + dev.model : '') + ' - ' + dev.ip;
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
    discoverMsg.textContent = 'Searching the LAN for WiiM/Linkplay devices...';
    discoverList.textContent = '';
    apiFetch('/api/discover', { cache: 'no-store' }).then(function (r) {
      if (!r.ok) return apiJsonError(r);
      return r.json();
    }).then(function (list) {
      if (!list || !list.length) {
        discoverMsg.textContent = 'No WiiM/Linkplay device answered. Make sure it is powered on and on the same LAN; you can still type its IP.';
        return;
      }
      discoverMsg.textContent = 'Found ' + list.length + ' device' +
        (list.length === 1 ? '' : 's') + '. Click one to fill the IP field.';
      renderDiscovered(list);
    }).catch(function (e) {
      discoverMsg.textContent = 'Discovery failed: ' + e.message;
    }).finally(function () {
      discovering = false;
      discoverBtn.disabled = configBusy;
      discoverBtn.textContent = 'Discover WiiM on LAN';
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
          if (appliedIp === data.ip &&
              appliedScheme === data.scheme && j.synced) {
            showMsg('Connected to ' + data.ip + ' - volume ' + j.volume + '/100.', 'good');
            setConfigBusy(false);
            load(false);
            return;
          }
          if (Date.now() - started > 6000) {
            showMsg('No answer from ' + data.ip + '. Check the IP and that the WiiM is on the same network.', 'bad');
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

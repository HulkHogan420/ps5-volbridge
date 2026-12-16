/* LAN settings page for the PS5 volume bridge.
 *
 * Serves a small self-contained page on port 8085 and a tiny JSON/form API:
 *   GET  /              -> embedded HTML page
 *   GET  /api/config    -> current applied config + live WiiM status snapshot
 *   POST /api/config    -> form fields wiim_ip, volume_step, controls
 *   GET  /api/learn     -> latest raw primary-controller button state
 *   GET  /api/logs      -> version + tails of the host/watcher/crash logs
 *   GET  /api/discover  -> SSDP-discovered WiiM/Linkplay devices (blocking)
 *
 * Saving writes /data/ps5vol/config.ini atomically and asks the network
 * worker to reload it. There is no authentication: intended for a trusted
 * home LAN only. One short-lived thread per connection, max 4 clients.
 */
#include "settings_server.hpp"

#include "discover.hpp"
#include "json_util.hpp"
#include "net_bridge.hpp"
#include "version.hpp"

#include <onion/log.h>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

constexpr int kPort = kSettingsPort;
constexpr size_t kMaxHead = 8192;
constexpr size_t kMaxBody = 4096;
constexpr int kTimeoutSec = 5;
constexpr int kMaxClients = 4;
constexpr const char *kConfigPath = "/data/ps5vol/config.ini";

std::atomic<int> g_clients{0};

constexpr const char kPage[] = R"PS5VOLPAGE(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>PS5 Volume Bridge</title>
<style>
:root { color-scheme: dark; --bg:#0f1217; --card:#171c24; --line:#2a3341; --text:#e8edf5; --muted:#95a3b8; --accent:#4f9cf9; --ok:#2ecc71; --warn:#f0b429; --bad:#ff6b6b; }
* { box-sizing: border-box; }
body { margin:0; background:var(--bg); color:var(--text); font:15px/1.5 -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, Helvetica, Arial, sans-serif; }
main { max-width: 560px; margin: 0 auto; padding: 28px 16px 40px; }
h1 { margin: 0 0 2px; font-size: 26px; letter-spacing: 0.2px; }
.sub { margin: 0 0 20px; color: var(--muted); font-size: 14px; }
.card { background: var(--card); border: 1px solid var(--line); border-radius: 14px; padding: 18px; margin: 0 0 14px; }
h2 { margin: 0 0 12px; font-size: 16px; font-weight: 600; }
.status { border-left: 4px solid var(--muted); }
.status strong { font-size: 16px; }
.status span { color: var(--muted); font-size: 14px; }
.status.ok { border-left-color: var(--ok); }
.status.warn { border-left-color: var(--warn); }
.status.off { border-left-color: var(--bad); }
label { display: block; margin: 12px 0 6px; font-size: 14px; color: var(--muted); }
input, select { width: 100%; padding: 12px 13px; border-radius: 10px; border: 1px solid var(--line); background: #0e131a; color: var(--text); font-size: 16px; outline: none; }
input:focus, select:focus { border-color: var(--accent); box-shadow: 0 0 0 3px rgba(79,156,249,0.18); }
button { width: 100%; margin-top: 16px; padding: 12px 14px; border: 0; border-radius: 10px; background: var(--accent); color: #06101f; font-size: 16px; font-weight: 700; cursor: pointer; }
button:disabled { opacity: 0.55; cursor: default; }
.bind-btn { margin-top: 0; padding: 12px 13px; border: 1px solid var(--line); background: #0e131a; color: var(--text); font-size: 16px; font-weight: 600; text-align: left; }
.bind-btn:hover { border-color: #3b4a60; }
.bind-btn.listening { border-color: var(--accent); color: var(--accent); box-shadow: 0 0 0 3px rgba(79,156,249,0.18); }
.row { display: flex; gap: 10px; margin-top: 10px; }
.row > button { margin-top: 0; flex: 1; }
.secondary-btn { padding: 10px 12px; border: 1px solid var(--line); border-radius: 10px; background: #0e131a; color: var(--text); font-size: 14px; font-weight: 600; cursor: pointer; }
.secondary-btn:hover { border-color: #3b4a60; }
.discover-list { display: flex; flex-direction: column; gap: 6px; margin-top: 8px; }
.dev-btn { width: 100%; margin-top: 0; padding: 10px 12px; border: 1px solid var(--line); border-radius: 10px; background: #0e131a; color: var(--text); font-size: 14px; font-weight: 600; text-align: left; cursor: pointer; }
.dev-btn:hover { border-color: var(--accent); }
.logs { margin-top: 10px; max-height: 360px; overflow: auto; padding: 12px; border-radius: 10px; border: 1px solid var(--line); background: #0e131a; color: #cfe0f5; font: 12px/1.45 ui-monospace, SFMono-Regular, Menlo, Consolas, monospace; white-space: pre-wrap; word-break: break-word; }
.msg { min-height: 22px; margin-top: 10px; font-size: 14px; }
.msg.good { color: var(--ok); }
.msg.bad { color: var(--bad); }
ul { margin: 0 0 8px; padding-left: 20px; }
li { margin: 5px 0; }
.fine { margin: 8px 0 0; color: var(--muted); font-size: 13px; }
.foot { color: var(--muted); font-size: 12px; text-align: center; margin-top: 18px; }
code { background: #0e131a; border: 1px solid var(--line); padding: 1px 5px; border-radius: 5px; }
</style>
</head>
<body>
<main>
  <h1>PS5 Volume Bridge</h1>
  <p class="sub">DualSense &rarr; WiiM Amp Pro &rarr; TV over eARC/CEC</p>

  <div id="status" class="card status">Loading status...</div>

  <form id="form" class="card" autocomplete="off">
    <h2>Settings</h2>
    <label for="wiim_ip">WiiM IP address</label>
    <input id="wiim_ip" name="wiim_ip" type="text" inputmode="decimal" placeholder="192.168.1.50" required>
    <button type="button" id="discover_btn" class="secondary-btn">Discover WiiM on LAN</button>
    <div id="discover_msg" class="fine">Finds WiiM/Linkplay devices on the local network.</div>
    <div id="discover_list" class="discover-list"></div>
    <label for="volume_step">Volume step per press (1&ndash;20)</label>
    <input id="volume_step" name="volume_step" type="number" min="1" max="20" step="1" value="1" required>
    <label for="modifier_btn">Volume modifier</label>
    <input id="control_modifier" name="control_modifier" type="hidden" value="r3">
    <button type="button" id="modifier_btn" class="bind-btn">R3</button>
    <div id="learn_msg" class="fine">Click the button, then press any controller button or chord (up to 4) and release to bind it.</div>
    <label for="control_axis">Volume axis</label>
    <select id="control_axis" name="control_axis">
      <option value="right_y">Right stick up / down</option>
      <option value="left_y">Left stick up / down</option>
      <option value="dpad">D-pad up / down</option>
    </select>
    <p class="fine">Hold the modifier and move the selected axis up or down. Double-tap the modifier with the axis centred to toggle mute.</p>
    <button id="save" type="submit">Save &amp; apply</button>
    <div class="row">
      <button type="button" id="test_btn" class="secondary-btn">Test connection</button>
    </div>
    <p class="fine">Test connection saves the current settings, then checks whether the WiiM answers.</p>
    <div id="msg" class="msg"></div>
  </form>

  <section class="card">
    <h2>Controls</h2>
    <ul>
      <li>Hold the selected <strong>volume modifier</strong> and push the selected <strong>axis</strong> up or down to change volume. Keep holding to repeat.</li>
      <li><strong>Double-tap the modifier</strong> with the axis centred to toggle mute.</li>
    </ul>
    <p class="fine">The game still receives the modifier and axis input; the gesture is not suppressed. The native TV volume overlay follows the WiiM when the TV is linked over eARC/CEC.</p>
  </section>

  <section class="card">
    <h2>Diagnostics</h2>
    <p class="fine">Version <strong id="version">...</strong> &middot; logs may contain local IP addresses; share with care.</p>
    <div class="row">
      <button type="button" id="logs_btn" class="secondary-btn">Show logs</button>
      <button type="button" id="logs_refresh_btn" class="secondary-btn" hidden>Refresh logs</button>
    </div>
    <pre id="logs" class="logs" hidden></pre>
  </section>

  <p class="foot">LAN-only settings page &middot; no login, keep this PS5 on a trusted network<br>PS5 Volume Bridge</p>
</main>
<script>
(function () {
  var ipEl = document.getElementById('wiim_ip');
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
  var logsVisible = false;
  var dirty = false;
  var listening = false;
  var learnBaseline = -1;
  var learnTimer = null;
  var LEARN_HINT = 'Click the button, then press any controller button or chord (up to 4) and release to bind it.';

  var BUTTONS = [
    { bit: 0x400, id: 'l1', label: 'L1' },
    { bit: 0x800, id: 'r1', label: 'R1' },
    { bit: 0x1000, id: 'l2', label: 'L2' },
    { bit: 0x2000, id: 'r2', label: 'R2' },
    { bit: 0x4000, id: 'l3', label: 'L3' },
    { bit: 0x8000, id: 'r3', label: 'R3' },
    { bit: 0x40000, id: 'touchpad', label: 'Touchpad' },
    { bit: 0x100, id: 'options', label: 'Options' },
    { bit: 0x200, id: 'create', label: 'Create' },
    { bit: 0x2, id: 'up', label: 'D-pad Up' },
    { bit: 0x8, id: 'down', label: 'D-pad Down' },
    { bit: 0x1, id: 'left', label: 'D-pad Left' },
    { bit: 0x4, id: 'right', label: 'D-pad Right' },
    { bit: 0x20, id: 'triangle', label: 'Triangle' },
    { bit: 0x40, id: 'circle', label: 'Circle' },
    { bit: 0x80, id: 'cross', label: 'Cross' },
    { bit: 0x10, id: 'square', label: 'Square' }
  ];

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

  function showMsg(text, cls) {
    msgEl.textContent = text || '';
    msgEl.className = 'msg' + (cls ? ' ' + cls : '');
  }

  function renderStatus(j) {
    var configured = !!(j.wiim_ip && j.wiim_ip.length);
    var ok = !!(j.synced && configured);
    statusEl.className = 'card status ' + (ok ? 'ok' : (configured ? 'warn' : 'off'));
    if (!configured) {
      statusEl.innerHTML = '<strong>Not configured.</strong><br><span>Enter the WiiM IP address below and save.</span>';
      return;
    }
    if (!ok) {
      statusEl.innerHTML = '<strong>Not reachable yet</strong><br><span>Trying ' + j.wiim_ip + '. Check the IP, network and that the WiiM is powered on.</span>';
      return;
    }
    var age = (typeof j.age_ms === 'number' && j.age_ms >= 0) ? Math.round(j.age_ms / 1000) : '?';
    var mute = j.mute ? 'muted' : 'unmuted';
    statusEl.innerHTML = '<strong>Connected</strong> to ' + j.wiim_ip +
      '<br><span>Volume ' + j.volume + ' / 100 &middot; ' + mute + ' &middot; synced ' + age + 's ago</span>';
  }

  function load(forceFields) {
    fetch('/api/config', { cache: 'no-store' }).then(function (r) {
      if (!r.ok) throw new Error('HTTP ' + r.status);
      return r.json();
    }).then(function (j) {
      if (j.version) versionEl.textContent = j.version;
      if (!listening && (forceFields || !dirty)) {
        ipEl.value = j.wiim_ip || '';
        stepEl.value = j.volume_step || 1;
        setModifierValue(j.control_modifier || 'r3');
        axisEl.value = j.control_axis || 'right_y';
      }
      renderStatus(j);
    }).catch(function (e) {
      statusEl.className = 'card status off';
      statusEl.textContent = 'Settings service unavailable: ' + e.message;
    });
  }

  function stopLearning(text) {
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
    listening = true;
    modBtn.classList.add('listening');
    modBtn.textContent = 'Press a button or chord...';
    learnMsg.textContent = 'Listening... press a button or chord (up to 4), then release to confirm. Click again to cancel.';
    fetch('/api/learn', { cache: 'no-store' }).then(function (r) {
      if (!r.ok) throw new Error('HTTP ' + r.status);
      return r.json();
    }).then(function (base) {
      if (!listening) return;
      learnBaseline = base.completed_seq || 0;
      learnTimer = setInterval(function () {
        fetch('/api/learn', { cache: 'no-store' }).then(function (r) {
          return r.json();
        }).then(function (j) {
          if (!listening) return;
          if (j.current_mask) {
            learnMsg.textContent = 'Holding: ' + maskToLabel(j.current_mask) + ' - release to confirm.';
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
        }).catch(function () {});
      }, 100);
    }).catch(function (e) {
      stopLearning('Could not start capture: ' + e.message);
    });
  }

  function validateForm() {
    if (listening) stopLearning(LEARN_HINT);
    var ip = ipEl.value.trim();
    var step = stepEl.value.trim();
    var modifier = modEl.value || 'r3';
    var axis = axisEl.value;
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
    return { ip: ip, step: step, modifier: modifier, axis: axis };
  }

  function saveConfig(data) {
    return fetch('/api/config', {
      method: 'POST',
      headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
      body: new URLSearchParams({ wiim_ip: data.ip, volume_step: data.step, control_modifier: data.modifier, control_axis: data.axis }).toString()
    }).then(function (r) {
      return r.json().catch(function () { return { ok: false, error: 'HTTP ' + r.status }; }).then(function (j) {
        if (!r.ok || !j.ok) throw new Error(j.error || ('HTTP ' + r.status));
        return j;
      });
    });
  }

  function applySavedUi() {
    dirty = false;
    learnMsg.textContent = LEARN_HINT;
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
    discoverBtn.disabled = true;
    discoverBtn.textContent = 'Searching...';
    discoverMsg.textContent = 'Searching the LAN for WiiM/Linkplay devices...';
    discoverList.textContent = '';
    fetch('/api/discover', { cache: 'no-store' }).then(function (r) {
      if (!r.ok) throw new Error('HTTP ' + r.status);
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
      discoverBtn.disabled = false;
      discoverBtn.textContent = 'Discover WiiM on LAN';
    });
  }

  function testConnection() {
    var data = validateForm();
    if (!data) return;
    saveBtn.disabled = true;
    testBtn.disabled = true;
    showMsg('Saving and testing connection...', '');
    saveConfig(data).then(function () {
      applySavedUi();
      var started = Date.now();
      function pollTest() {
        fetch('/api/config', { cache: 'no-store' }).then(function (r) {
          return r.json();
        }).then(function (j) {
          if (j.wiim_ip === data.ip && j.synced) {
            showMsg('Connected to ' + data.ip + ' - volume ' + j.volume + '/100.', 'good');
            saveBtn.disabled = false;
            testBtn.disabled = false;
            load(true);
            return;
          }
          if (Date.now() - started > 6000) {
            showMsg('No answer from ' + data.ip + '. Check the IP and that the WiiM is on the same network.', 'bad');
            saveBtn.disabled = false;
            testBtn.disabled = false;
            load(false);
            return;
          }
          setTimeout(pollTest, 400);
        }).catch(function () {
          if (Date.now() - started > 6000) {
            showMsg('Could not read status while testing the connection.', 'bad');
            saveBtn.disabled = false;
            testBtn.disabled = false;
          } else {
            setTimeout(pollTest, 400);
          }
        });
      }
      setTimeout(pollTest, 400);
    }).catch(function (e) {
      showMsg('Could not save: ' + e.message, 'bad');
      saveBtn.disabled = false;
      testBtn.disabled = false;
    });
  }

  function fetchLogs() {
    logsBtn.disabled = true;
    logsRefreshBtn.disabled = true;
    fetch('/api/logs', { cache: 'no-store' }).then(function (r) {
      if (!r.ok) throw new Error('HTTP ' + r.status);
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
  stepEl.addEventListener('input', markDirty);
  axisEl.addEventListener('change', markDirty);
  modBtn.addEventListener('click', startLearning);
  discoverBtn.addEventListener('click', discoverWiiM);
  testBtn.addEventListener('click', testConnection);
  logsBtn.addEventListener('click', toggleLogs);
  logsRefreshBtn.addEventListener('click', fetchLogs);

  form.addEventListener('submit', function (ev) {
    ev.preventDefault();
    var data = validateForm();
    if (!data) return;
    saveBtn.disabled = true;
    testBtn.disabled = true;
    showMsg('Saving...', '');
    saveConfig(data).then(function () {
      applySavedUi();
      showMsg('Saved. Applying new settings...', 'good');
      setTimeout(function () { load(true); }, 900);
    }).catch(function (e) {
      showMsg('Could not save: ' + e.message, 'bad');
    }).finally(function () {
      saveBtn.disabled = false;
      testBtn.disabled = false;
    });
  });

  load(true);
  setInterval(function () { load(false); }, 2000);
})();
</script>
</body>
</html>
)PS5VOLPAGE";

const char *reason(int code) {
  switch (code) {
  case 200:
    return "OK";
  case 400:
    return "Bad Request";
  case 404:
    return "Not Found";
  case 405:
    return "Method Not Allowed";
  case 413:
    return "Payload Too Large";
  case 500:
    return "Internal Server Error";
  case 503:
    return "Service Unavailable";
  default:
    return "Error";
  }
}

bool send_all(int fd, const char *p, size_t n) {
  while (n > 0) {
    const ssize_t w = send(fd, p, n, MSG_NOSIGNAL);
    if (w < 0 && errno == EINTR)
      continue;
    if (w <= 0)
      return false;
    p += w;
    n -= (size_t)w;
  }
  return true;
}

void respond(int fd, int code, const char *type, const char *body, size_t len) {
  char head[256];
  const int n = snprintf(head, sizeof(head),
                         "HTTP/1.1 %d %s\r\n"
                         "Content-Type: %s\r\n"
                         "Content-Length: %zu\r\n"
                         "Cache-Control: no-store\r\n"
                         "X-Content-Type-Options: nosniff\r\n"
                         "Connection: close\r\n\r\n",
                         code, reason(code), type, len);
  if (n > 0) {
    (void)send_all(fd, head, (size_t)n);
    (void)send_all(fd, body, len);
  }
}

void respond_json(int fd, int code, const char *json) {
  respond(fd, code, "application/json; charset=utf-8", json, strlen(json));
}

void respond_error(int fd, int code, const char *message) {
  char json[256];
  snprintf(json, sizeof(json), "{\"ok\":false,\"error\":\"%s\"}", message);
  respond_json(fd, code, json);
}

bool valid_wiim_ip(const std::string &text) {
  in_addr addr {};
  if (inet_pton(AF_INET, text.c_str(), &addr) != 1)
    return false;
  const uint32_t h = ntohl(addr.s_addr);
  if (h == 0 || (h >> 24) == 127 || (h >> 28) == 0xE || h == 0xFFFFFFFFu)
    return false;
  return true;
}

void trim_string(std::string &s) {
  size_t start = 0;
  while (start < s.size() && (s[start] == ' ' || s[start] == '\t' ||
                              s[start] == '\r' || s[start] == '\n'))
    ++start;
  size_t end = s.size();
  while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' ||
                         s[end - 1] == '\r' || s[end - 1] == '\n'))
    --end;
  s = s.substr(start, end - start);
}

struct ModToken {
  const char *id;
  uint32_t bit;
};

/* Canonical order, shared with the watcher and web page. */
constexpr ModToken kModifierTokens[] = {
    {"l1", 1024U},        {"r1", 2048U},       {"l2", 4096U},
    {"r2", 8192U},        {"l3", 16384U},      {"r3", 32768U},
    {"touchpad", 262144U}, {"options", 256U},  {"create", 512U},
    {"up", 2U},           {"down", 8U},        {"left", 1U},
    {"right", 4U},        {"triangle", 32U},   {"circle", 64U},
    {"cross", 128U},      {"square", 16U},
};

/* Parses 1-4 button ids separated by '+'. Legacy values l1_r1 / l1r1 /
 * touch_pad are accepted. Returns the canonical string, or "" when invalid. */
std::string canonical_modifier(const std::string &raw) {
  std::string s = raw;
  trim_string(s);
  if (s == "l1_r1" || s == "l1r1")
    s = "l1+r1";
  else if (s == "touch_pad")
    s = "touchpad";
  if (s.empty())
    return "";

  uint32_t mask = 0;
  int count = 0;
  size_t pos = 0;
  while (pos <= s.size()) {
    size_t plus = s.find('+', pos);
    if (plus == std::string::npos)
      plus = s.size();
    std::string token = s.substr(pos, plus - pos);
    trim_string(token);
    if (!token.empty()) {
      bool found = false;
      for (const ModToken &t : kModifierTokens) {
        if (token == t.id) {
          if ((mask & t.bit) == 0) {
            mask |= t.bit;
            ++count;
          }
          found = true;
          break;
        }
      }
      if (!found || count > 4)
        return "";
    }
    if (plus == s.size())
      break;
    pos = plus + 1;
  }
  if (mask == 0)
    return "";

  std::string out;
  for (const ModToken &t : kModifierTokens) {
    if (mask & t.bit) {
      if (!out.empty())
        out += "+";
      out += t.id;
    }
  }
  return out;
}

std::string normalize_axis(const std::string &raw) {
  std::string s = raw;
  trim_string(s);
  if (s == "right_y" || s == "left_y" || s == "dpad")
    return s;
  if (s == "right")
    return "right_y";
  if (s == "left")
    return "left_y";
  if (s == "d-pad")
    return "dpad";
  return "";
}

/* Reads the control settings from config.ini, falling back to the defaults. */
void read_control_settings(std::string &modifier, std::string &axis) {
  modifier = "r3";
  axis = "right_y";
  const int fd = open(kConfigPath, O_RDONLY);
  if (fd < 0)
    return;
  char buf[2048];
  const ssize_t n = read(fd, buf, sizeof(buf) - 1);
  close(fd);
  if (n <= 0)
    return;
  buf[n] = 0;
  char *save = nullptr;
  for (char *line = strtok_r(buf, "\n", &save); line;
       line = strtok_r(nullptr, "\n", &save)) {
    std::string text(line);
    const size_t eq = text.find('=');
    if (eq == std::string::npos)
      continue;
    std::string key = text.substr(0, eq);
    std::string value = text.substr(eq + 1);
    trim_string(key);
    if (key == "control_modifier") {
      const std::string m = canonical_modifier(value);
      if (!m.empty())
        modifier = m;
    } else if (key == "control_axis") {
      const std::string a = normalize_axis(value);
      if (!a.empty())
        axis = a;
    }
  }
}

std::string url_decode(const std::string &in) {
  std::string out;
  out.reserve(in.size());
  for (size_t i = 0; i < in.size(); ++i) {
    const char c = in[i];
    if (c == '+') {
      out.push_back(' ');
    } else if (c == '%' && i + 2 < in.size()) {
      auto hex = [](char x) -> int {
        if (x >= '0' && x <= '9')
          return x - '0';
        if (x >= 'a' && x <= 'f')
          return x - 'a' + 10;
        if (x >= 'A' && x <= 'F')
          return x - 'A' + 10;
        return -1;
      };
      const int hi = hex(in[i + 1]), lo = hex(in[i + 2]);
      if (hi >= 0 && lo >= 0) {
        out.push_back((char)((hi << 4) | lo));
        i += 2;
      } else {
        out.push_back(c);
      }
    } else {
      out.push_back(c);
    }
  }
  return out;
}

bool form_get(const std::string &body, const char *key, std::string &out) {
  size_t pos = 0;
  while (pos <= body.size()) {
    size_t amp = body.find('&', pos);
    if (amp == std::string::npos)
      amp = body.size();
    const std::string pair = body.substr(pos, amp - pos);
    const size_t eq = pair.find('=');
    if (eq != std::string::npos &&
        url_decode(pair.substr(0, eq)) == key) {
      out = url_decode(pair.substr(eq + 1));
      return true;
    }
    if (amp == body.size())
      break;
    pos = amp + 1;
  }
  return false;
}

bool write_config(const std::string &ip, int step, const std::string &modifier,
                  const std::string &axis) {
  (void)mkdir("/data/ps5vol", 0777);
  const char *tmp = "/data/ps5vol/config.ini.tmp";
  const int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  if (fd < 0)
    return false;
  char out[512];
  const int n = snprintf(out, sizeof(out),
                         "# PS5 Volume Bridge configuration\n"
                         "wiim_ip=%s\n"
                         "volume_step=%d\n"
                         "control_modifier=%s\n"
                         "control_axis=%s\n",
                         ip.c_str(), step, modifier.c_str(), axis.c_str());
  bool ok = n > 0 && (size_t)n < sizeof(out);
  if (ok) {
    size_t left = (size_t)n;
    const char *p = out;
    while (left > 0) {
      const ssize_t w = write(fd, p, left);
      if (w < 0 && errno == EINTR)
        continue;
      if (w <= 0) {
        ok = false;
        break;
      }
      p += w;
      left -= (size_t)w;
    }
  }
  if (ok)
    (void)fsync(fd);
  close(fd);
  if (!ok) {
    unlink(tmp);
    return false;
  }
  if (rename(tmp, kConfigPath) != 0) {
    unlink(tmp);
    return false;
  }
  return true;
}

void respond_config(int fd) {
  NetBridgeState s {};
  net_bridge_get_state(&s);
  std::string modifier, axis;
  read_control_settings(modifier, axis);
  const bool configured = s.wiim_ip[0] != 0;
  const bool synced = configured && s.synced;
  char json[896];
  snprintf(json, sizeof(json),
           "{\"version\":\"%s\",\"wiim_ip\":\"%s\",\"volume_step\":%d,"
           "\"control_modifier\":\"%s\",\"control_axis\":\"%s\","
           "\"synced\":%s,\"volume\":%d,\"mute\":%s,\"age_ms\":%lld}",
           ps5vol::kVersion, configured ? s.wiim_ip : "",
           s.volume_step > 0 ? s.volume_step : 1, modifier.c_str(),
           axis.c_str(), synced ? "true" : "false", synced ? s.volume : -1,
           (synced && s.mute) ? "true" : "false",
           synced ? s.last_sync_age_ms : -1LL);
  respond_json(fd, 200, json);
}

void respond_learn(int fd) {
  RawInputState s {};
  net_bridge_get_raw_input(&s);
  char json[256];
  snprintf(json, sizeof(json),
           "{\"current_mask\":%u,\"chord_mask\":%u,"
           "\"completed_seq\":%llu,\"completed_age_ms\":%lld}",
           s.current_mask, s.chord_mask,
           (unsigned long long)s.completed_seq, s.completed_age_ms);
  respond_json(fd, 200, json);
}

/* Last kTailBytes of a file, starting at a line boundary when truncated.
 * Missing/unreadable files read as "". */
std::string read_tail(const char *path, size_t max_bytes) {
  const int fd = open(path, O_RDONLY);
  if (fd < 0)
    return "";
  const off_t size = lseek(fd, 0, SEEK_END);
  if (size <= 0) {
    close(fd);
    return "";
  }
  const off_t start = size > (off_t)max_bytes ? size - (off_t)max_bytes : 0;
  if (lseek(fd, start, SEEK_SET) < 0) {
    close(fd);
    return "";
  }
  std::string out;
  out.resize((size_t)(size - start));
  size_t got = 0;
  while (got < out.size()) {
    const ssize_t n = read(fd, &out[got], out.size() - got);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0)
      break;
    got += (size_t)n;
  }
  close(fd);
  out.resize(got);
  if (start > 0) {
    const size_t nl = out.find('\n');
    if (nl != std::string::npos)
      out.erase(0, nl + 1);
  }
  return out;
}

void respond_logs(int fd) {
  static constexpr size_t kTail = 8192;
  const std::string host = read_tail("/data/ps5vol/volbridge.log", kTail);
  const std::string watcher = read_tail("/data/ps5vol/shellui.log", kTail);
  const std::string crash = read_tail("/data/ps5vol/crash.log", kTail);
  std::string json;
  json.reserve(host.size() + watcher.size() + crash.size() + 256);
  json += "{\"version\":\"";
  json += ps5vol::json_escape(ps5vol::kVersion);
  json += "\",\"host\":\"";
  json += ps5vol::json_escape(host);
  json += "\",\"watcher\":\"";
  json += ps5vol::json_escape(watcher);
  json += "\",\"crash\":\"";
  json += ps5vol::json_escape(crash);
  json += "\"}";
  respond(fd, 200, "application/json; charset=utf-8", json.data(), json.size());
}

void respond_discover(int fd) {
  const std::string json = discover_wiim_json();
  respond(fd, 200, "application/json; charset=utf-8", json.data(), json.size());
}

void handle_post_config(int fd, const std::string &body) {
  std::string ip, step_text;
  if (!form_get(body, "wiim_ip", ip) || !form_get(body, "volume_step", step_text)) {
    respond_error(fd, 400, "missing wiim_ip or volume_step");
    return;
  }
  if (!valid_wiim_ip(ip)) {
    respond_error(fd, 400, "wiim_ip must be a valid unicast IPv4 address");
    return;
  }
  char *end = nullptr;
  errno = 0;
  const long step = strtol(step_text.c_str(), &end, 10);
  if (errno != 0 || end == step_text.c_str() || *end != 0 || step < 1 || step > 20) {
    respond_error(fd, 400, "volume_step must be an integer from 1 to 20");
    return;
  }

  /* Control fields are optional for older clients: keep the current values
   * when omitted. */
  std::string current_modifier, current_axis;
  read_control_settings(current_modifier, current_axis);
  std::string modifier = current_modifier;
  std::string axis = current_axis;
  std::string modifier_in, axis_in;
  if (form_get(body, "control_modifier", modifier_in)) {
    modifier = canonical_modifier(modifier_in);
    if (modifier.empty()) {
      respond_error(fd, 400, "control_modifier must be 1-4 valid buttons separated by +");
      return;
    }
  }
  if (form_get(body, "control_axis", axis_in)) {
    axis = normalize_axis(axis_in);
    if (axis.empty()) {
      respond_error(fd, 400, "invalid control_axis");
      return;
    }
  }

  if (!write_config(ip, (int)step, modifier, axis)) {
    respond_error(fd, 500, "could not write config.ini");
    return;
  }
  net_bridge_request_reload();
  LOG_INFO("ps5vol-web: config saved (wiim_ip=%s, volume_step=%ld, "
           "modifier=%s, axis=%s)",
           ip.c_str(), step, modifier.c_str(), axis.c_str());
  respond_json(fd, 200, "{\"ok\":true}");
}

/* Returns the body offset after the blank line, or 0 if headers are not
 * complete yet. */
size_t find_header_end(const char *buf, size_t len) {
  if (len < 4)
    return 0;
  for (size_t i = 0; i + 3 < len; ++i) {
    if (buf[i] == '\r' && buf[i + 1] == '\n' && buf[i + 2] == '\r' &&
        buf[i + 3] == '\n')
      return i + 4;
  }
  return 0;
}

/* Case-insensitive Content-Length lookup in the header block. */
bool content_length(const char *headers, size_t len, size_t *out) {
  size_t pos = 0;
  while (pos < len) {
    size_t eol = pos;
    while (eol + 1 < len && !(headers[eol] == '\r' && headers[eol + 1] == '\n'))
      ++eol;
    const size_t line_len = eol - pos;
    static const char kName[] = "Content-Length:";
    const size_t name_len = sizeof(kName) - 1;
    if (line_len > name_len && strncasecmp(headers + pos, kName, name_len) == 0) {
      char value[32];
      size_t vlen = line_len - name_len;
      if (vlen >= sizeof(value))
        return false;
      memcpy(value, headers + pos + name_len, vlen);
      value[vlen] = 0;
      char *end = nullptr;
      errno = 0;
      const long n = strtol(value, &end, 10);
      if (errno != 0 || end == value || n < 0)
        return false;
      *out = (size_t)n;
      return true;
    }
    pos = eol + 2;
  }
  return false;
}

void handle_connection(int fd) {
  timeval tv {};
  tv.tv_sec = kTimeoutSec;
  (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

  char buf[kMaxHead + kMaxBody + 1];
  size_t got = 0;
  size_t header_end = 0;

  while (got < kMaxHead) {
    const ssize_t n = recv(fd, buf + got, kMaxHead - got, 0);
    if (n <= 0)
      return;
    got += (size_t)n;
    buf[got] = 0;
    header_end = find_header_end(buf, got);
    if (header_end != 0)
      break;
  }
  if (header_end == 0) {
    respond_error(fd, 400, "bad request");
    return;
  }

  char method[16] = {}, target[256] = {}, version[16] = {};
  const size_t first_eol = (size_t)(strstr(buf, "\r\n") - buf);
  char first[320];
  const size_t first_len = first_eol < sizeof(first) - 1 ? first_eol : sizeof(first) - 1;
  memcpy(first, buf, first_len);
  first[first_len] = 0;
  if (sscanf(first, "%15s %255s %15s", method, target, version) != 3) {
    respond_error(fd, 400, "bad request line");
    return;
  }

  size_t body_len = 0;
  const bool has_body_len = content_length(buf, header_end, &body_len);
  if (has_body_len && body_len > kMaxBody) {
    respond_error(fd, 413, "request body too large");
    return;
  }
  const size_t already = got - header_end;
  if (has_body_len && body_len > already) {
    if (header_end + body_len > sizeof(buf) - 1) {
      respond_error(fd, 413, "request body too large");
      return;
    }
    while (got - header_end < body_len) {
      const ssize_t n = recv(fd, buf + got, header_end + body_len - got, 0);
      if (n <= 0)
        return;
      got += (size_t)n;
    }
  }
  const size_t actual_body = (got > header_end) ? (got - header_end) : 0;
  const size_t body_use = has_body_len && body_len < actual_body ? body_len : actual_body;
  std::string body(buf + header_end, body_use);
  buf[header_end] = 0; /* null-terminate headers for line parsing */

  char *query = strchr(target, '?');
  if (query)
    *query = 0;

  if (strcmp(method, "GET") == 0) {
    if (strcmp(target, "/") == 0 || strcmp(target, "/index.html") == 0) {
      respond(fd, 200, "text/html; charset=utf-8", kPage, sizeof(kPage) - 1);
    } else if (strcmp(target, "/api/config") == 0) {
      respond_config(fd);
    } else if (strcmp(target, "/api/learn") == 0) {
      respond_learn(fd);
    } else if (strcmp(target, "/api/logs") == 0) {
      respond_logs(fd);
    } else if (strcmp(target, "/api/discover") == 0) {
      respond_discover(fd);
    } else {
      respond_error(fd, 404, "not found");
    }
    return;
  }
  if (strcmp(method, "POST") == 0) {
    if (strcmp(target, "/api/config") == 0) {
      handle_post_config(fd, body);
    } else {
      respond_error(fd, 404, "not found");
    }
    return;
  }
  respond_error(fd, 405, "method not allowed");
}

void *client_thread(void *arg) {
  const int fd = (int)(intptr_t)arg;
  handle_connection(fd);
  close(fd);
  g_clients.fetch_sub(1);
  return nullptr;
}

void *server_thread(void *) {
  int fd = -1;
  while (fd < 0) {
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd >= 0) {
      int one = 1;
      (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
      sockaddr_in addr {};
      addr.sin_family = AF_INET;
      addr.sin_port = htons(kPort);
      addr.sin_addr.s_addr = htonl(INADDR_ANY);
      if (bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0 ||
          listen(fd, 8) != 0) {
        close(fd);
        fd = -1;
      }
    }
    if (fd < 0) {
      LOG_WARN("ps5vol-web: cannot bind TCP %d errno=%d; retrying", kPort, errno);
      sleep(2);
    }
  }
  LOG_INFO("ps5vol-web: settings page on http://<PS5-IP>:%d/", kPort);

  for (;;) {
    const int client = accept(fd, nullptr, nullptr);
    if (client < 0) {
      if (errno == EINTR)
        continue;
      sleep(1);
      continue;
    }
    if (g_clients.fetch_add(1) >= kMaxClients) {
      g_clients.fetch_sub(1);
      close(client);
      continue;
    }
    pthread_t thread;
    if (pthread_create(&thread, nullptr, client_thread,
                       reinterpret_cast<void *>(static_cast<intptr_t>(client))) == 0) {
      pthread_detach(thread);
    } else {
      g_clients.fetch_sub(1);
      close(client);
    }
  }
}

} // namespace

int settings_server_start(void) {
  pthread_t thread;
  const int rc = pthread_create(&thread, nullptr, server_thread, nullptr);
  if (rc != 0) {
    LOG_ERROR("ps5vol-web: pthread_create failed rc=%d", rc);
    return rc;
  }
  pthread_detach(thread);
  return 0;
}

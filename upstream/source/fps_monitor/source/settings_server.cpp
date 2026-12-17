/* LAN settings page for the PS5 volume bridge.
 *
 * Serves a small self-contained page on port 8085 and a tiny JSON/form API:
 *   GET  /              -> embedded HTML page
 *   GET  /api/config    -> current applied config + live WiiM/watcher/tile
 * status POST /api/config    -> form fields wiim_ip, volume_step, controls, PIN
 * changes POST /api/volume    -> form field action=up|down|mute (quick test
 * buttons) GET  /api/learn     -> latest raw primary-controller button state
 *   GET  /api/logs      -> version + tails of the host/watcher/crash logs
 *   GET  /api/discover  -> SSDP-discovered WiiM/Linkplay devices (blocking)
 *
 * Saving writes /data/ps5vol/config.ini atomically and asks the network
 * worker to reload it. /api/ endpoints are gated by an optional settings PIN,
 * requests must carry an allowed Host header (IP literal or localhost), and
 * POSTs with an Origin/Referer must match http://<Host>. Intended for a trusted
 * home LAN only. One short-lived thread per connection, max 4 clients.
 */
#include "settings_server.hpp"

#include "button_table.hpp"
#include "config_util.hpp"
#include "discover.hpp"
#include "home_tile.hpp"
#include "json_util.hpp"
#include "net_bridge.hpp"
#include "runtime_status.hpp"
#include "settings_util.hpp"
#include "version.hpp"

#include <onion/log.h>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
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
#ifdef PS5VOL_HOST_TESTS
constexpr int64_t kRequestDeadlineMs = 500;
#else
constexpr int64_t kRequestDeadlineMs = 5000;
#endif

inline const char *config_path() {
#ifdef PS5VOL_HOST_TESTS
  const char *p = getenv("PS5VOL_CONFIG_PATH");
  return (p && *p) ? p : "/tmp/ps5vol-settings-test.ini";
#else
  return "/data/ps5vol/config.ini";
#endif
}

std::atomic<int> g_clients{0};
int g_port = kPort;
std::string g_page_cache;
pthread_mutex_t g_config_mu = PTHREAD_MUTEX_INITIALIZER;

int64_t monotonic_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

struct ConfigCache {
  bool valid = false;
  std::string path;
  bool have_stat = false;
  dev_t dev = 0;
  ino_t ino = 0;
  off_t size = 0;
  time_t mtime = 0;
  time_t ctime = 0;
  int64_t read_ms = 0;
  int64_t stat_ms = 0;
  ps5vol::web::ConfigReadStatus status = ps5vol::web::ConfigReadStatus::Missing;
  ps5vol::web::ConfigValues values;
};
ConfigCache g_config_cache;
pthread_mutex_t g_config_cache_mu = PTHREAD_MUTEX_INITIALIZER;
constexpr int64_t kConfigCacheMaxAgeMs = 2500;
constexpr int64_t kConfigStatRecheckMs = 500;

struct ConfigGuard {
  ConfigGuard() { pthread_mutex_lock(&g_config_mu); }
  ~ConfigGuard() { pthread_mutex_unlock(&g_config_mu); }
};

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
.check { display: flex; align-items: center; gap: 8px; margin: 12px 0 0; color: var(--text); font-size: 14px; }
.check input { width: auto; margin: 0; padding: 0; }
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

  <section id="pin_card" class="card" hidden>
    <h2>Settings locked</h2>
    <p class="fine">This page has a settings PIN. Enter it to view or change these settings.</p>
    <label for="pin_input">PIN</label>
    <input id="pin_input" type="password" autocomplete="off" maxlength="64">
    <div class="row">
      <button type="button" id="pin_btn" class="secondary-btn">Unlock</button>
    </div>
    <div id="pin_msg" class="msg bad"></div>
  </section>

  <form id="form" class="card" autocomplete="off">
    <h2>Settings</h2>
    <label for="wiim_ip">WiiM IP address</label>
    <input id="wiim_ip" name="wiim_ip" type="text" inputmode="decimal" placeholder="192.168.1.50" required>
    <label for="wiim_scheme">WiiM connection protocol</label>
    <select id="wiim_scheme" name="wiim_scheme">
      <option value="https">HTTPS (default; tested WiiM Amp Pro)</option>
      <option value="http">HTTP (some other Linkplay devices)</option>
    </select>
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
    <label for="new_pin">Change settings PIN (optional)</label>
    <input id="new_pin" type="password" placeholder="Leave blank to keep current" autocomplete="new-password" maxlength="64">
    <label class="check" for="clear_pin"><input id="clear_pin" type="checkbox"> Remove PIN protection</label>
    <p class="fine">A PIN is optional (4&ndash;64 visible characters, no spaces; use at least 6 characters for better security). When set, it is required for the settings page API; it is not a PS5 login.</p>
    <p class="fine" id="pin_state">PIN protection: checking...</p>
    <button id="save" type="submit">Save &amp; apply</button>
    <div class="row">
      <button type="button" id="test_btn" class="secondary-btn">Test connection</button>
    </div>
    <p class="fine">Test connection saves the current settings, then checks whether the WiiM answers.</p>
    <div class="row">
      <button type="button" id="vol_down_btn" class="secondary-btn">Vol &minus;</button>
      <button type="button" id="vol_up_btn" class="secondary-btn">Vol +</button>
      <button type="button" id="mute_btn" class="secondary-btn">Mute</button>
    </div>
    <p class="fine">Quick volume test buttons send the same commands as the controller.</p>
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

  <section id="diagnostics_card" class="card">
    <h2>Diagnostics</h2>
    <p class="fine">Version <strong id="version">...</strong> &middot; logs may contain local IP addresses; share with care.</p>
    <p class="fine" id="runtime_status">Watcher: checking &middot; Tile: checking</p>
    <p class="fine" id="activity_status">Last event: <span id="last_event_text">checking</span><span id="last_event_age"></span> &middot; Last WiiM error: <span id="last_error_text">checking</span><span id="last_error_age"></span></p>
    <div class="row">
      <button type="button" id="logs_btn" class="secondary-btn">Show logs</button>
      <button type="button" id="logs_refresh_btn" class="secondary-btn" hidden>Refresh logs</button>
    </div>
    <pre id="logs" class="logs" hidden></pre>
  </section>

  <p class="foot">LAN-only settings page &middot; optional PIN, keep this PS5 on a trusted network<br>PS5 Volume Bridge</p>
</main>
<script>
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
  case 401:
    return "Unauthorized";
  case 403:
    return "Forbidden";
  case 404:
    return "Not Found";
  case 405:
    return "Method Not Allowed";
  case 408:
    return "Request Timeout";
  case 413:
    return "Payload Too Large";
  case 429:
    return "Too Many Requests";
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
    if (w < 0 && errno == EINTR) continue;
    if (w <= 0) return false;
    p += w;
    n -= (size_t)w;
  }
  return true;
}

void respond(int fd, int code, const char *type, const char *body, size_t len) {
  char head[1024];
  const int n = snprintf(head, sizeof(head),
                         "HTTP/1.1 %d %s\r\n"
                         "Content-Type: %s\r\n"
                         "Content-Length: %zu\r\n"
                         "Cache-Control: no-store\r\n"
                         "X-Content-Type-Options: nosniff\r\n"
                         "X-Frame-Options: DENY\r\n"
                         "Referrer-Policy: no-referrer\r\n"
                         "Content-Security-Policy: default-src 'self'; "
                         "script-src 'self' 'unsafe-inline'; "
                         "style-src 'self' 'unsafe-inline'; "
                         "connect-src 'self'; img-src 'self' data:; "
                         "base-uri 'none'; frame-ancestors 'none'; "
                         "form-action 'self'\r\n"
                         "Connection: close\r\n\r\n",
                         code, reason(code), type, len);
  if (n > 0 && (size_t)n < sizeof(head)) {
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

using ps5vol::canonical_modifier;
using ps5vol::modifier_conflicts_with_axis;
using ps5vol::web::ConfigReadStatus;
using ps5vol::web::ConfigValues;
using ps5vol::web::form_get;
using ps5vol::web::header_count;
using ps5vol::web::header_value;
using ps5vol::web::host_allowed;
using ps5vol::web::normalize_axis;
using ps5vol::web::parse_config_text;
using ps5vol::web::parse_content_length;
using ps5vol::web::read_config_file;
using ps5vol::web::render_config;
using ps5vol::web::same_origin_post;
using ps5vol::web::trim_string;
using ps5vol::web::url_decode;
using ps5vol::web::valid_pin;
using ps5vol::web::valid_unicast_ipv4;
using ps5vol::web::verify_config_pin;

/* Short-lived cache of a successfully verified PIN so the 100 ms /api/learn
 * polling loop does not repeat PBKDF2 on every request. Only a fast
 * fingerprint of the supplied PIN is kept, keyed by the stored hash. */
struct PinVerifyCache {
  bool valid = false;
  std::string hash;
  std::string fingerprint;
  int64_t expires_ms = 0;
};
PinVerifyCache g_pin_verify_cache;
pthread_mutex_t g_pin_verify_cache_mu = PTHREAD_MUTEX_INITIALIZER;
constexpr int64_t kPinVerifyCacheMs = 30 * 1000;

void clear_pin_verify_cache() {
  pthread_mutex_lock(&g_pin_verify_cache_mu);
  g_pin_verify_cache = PinVerifyCache{};
  pthread_mutex_unlock(&g_pin_verify_cache_mu);
}

bool verify_api_pin(const ConfigValues &cfg, const std::string &supplied) {
  if (cfg.settings_pin_hash.empty())
    return verify_config_pin(cfg, supplied); /* legacy or no PIN path */
  const int64_t now = monotonic_ms();
  const std::string fingerprint =
      ps5vol::web::pin_verify_fingerprint(cfg.settings_pin_hash, supplied);
  pthread_mutex_lock(&g_pin_verify_cache_mu);
  const bool hit =
      g_pin_verify_cache.valid && now < g_pin_verify_cache.expires_ms &&
      ps5vol::web::constant_time_equal(g_pin_verify_cache.hash,
                                       cfg.settings_pin_hash) &&
      ps5vol::web::constant_time_equal(g_pin_verify_cache.fingerprint,
                                       fingerprint);
  pthread_mutex_unlock(&g_pin_verify_cache_mu);
  if (hit) return true;
  if (!verify_config_pin(cfg, supplied)) return false;
  pthread_mutex_lock(&g_pin_verify_cache_mu);
  g_pin_verify_cache.valid = true;
  g_pin_verify_cache.hash = cfg.settings_pin_hash;
  g_pin_verify_cache.fingerprint = fingerprint;
  g_pin_verify_cache.expires_ms = monotonic_ms() + kPinVerifyCacheMs;
  pthread_mutex_unlock(&g_pin_verify_cache_mu);
  return true;
}

void invalidate_config_cache() {
  pthread_mutex_lock(&g_config_cache_mu);
  g_config_cache.valid = false;
  pthread_mutex_unlock(&g_config_cache_mu);
  clear_pin_verify_cache();
}

/* Loads config.ini once. Missing yields defaults; Error/TooLarge are reported
 * so callers can refuse to overwrite an unreadable or oversized file. The
 * parsed result is cached briefly and invalidated by stat changes / saves so
 * 100 ms /api/learn polling does not reopen and parse the file every time.
 * allow_cached_stat lets /api/learn skip repeated stat() calls within a short
 * window; config saves still invalidate immediately. */
ConfigReadStatus load_config_values(ConfigValues &out,
                                    bool allow_cached_stat = false) {
  out = ConfigValues{};
  const std::string path = config_path();
  const int64_t now = monotonic_ms();

  pthread_mutex_lock(&g_config_cache_mu);
  const bool path_matches = g_config_cache.valid && g_config_cache.path == path;
  if (allow_cached_stat && path_matches &&
      now - g_config_cache.stat_ms < kConfigStatRecheckMs &&
      now - g_config_cache.read_ms < kConfigCacheMaxAgeMs) {
    const ConfigReadStatus status = g_config_cache.status;
    out = g_config_cache.values;
    pthread_mutex_unlock(&g_config_cache_mu);
    return status;
  }

  struct stat st {};
  const bool have_stat = stat(path.c_str(), &st) == 0;
  const bool same_file = path_matches &&
                         g_config_cache.have_stat == have_stat &&
                         (!have_stat || (g_config_cache.dev == st.st_dev &&
                                         g_config_cache.ino == st.st_ino &&
                                         g_config_cache.size == st.st_size &&
                                         g_config_cache.mtime == st.st_mtime &&
                                         g_config_cache.ctime == st.st_ctime));
  if (same_file && now - g_config_cache.read_ms < kConfigCacheMaxAgeMs) {
    g_config_cache.stat_ms = now;
    const ConfigReadStatus status = g_config_cache.status;
    out = g_config_cache.values;
    pthread_mutex_unlock(&g_config_cache_mu);
    return status;
  }

  std::string text;
  const ConfigReadStatus status = read_config_file(path, text);
  ConfigValues values;
  if (status == ConfigReadStatus::Ok) values = parse_config_text(text);
  g_config_cache.valid = true;
  g_config_cache.path = path;
  g_config_cache.have_stat = have_stat;
  if (have_stat) {
    g_config_cache.dev = st.st_dev;
    g_config_cache.ino = st.st_ino;
    g_config_cache.size = st.st_size;
    g_config_cache.mtime = st.st_mtime;
    g_config_cache.ctime = st.st_ctime;
  }
  g_config_cache.read_ms = now;
  g_config_cache.stat_ms = now;
  g_config_cache.status = status;
  g_config_cache.values = values;
  out = values;
  pthread_mutex_unlock(&g_config_cache_mu);
  return status;
}

bool write_config_values(const ConfigValues &values) {
  const std::string path = config_path();
  const size_t slash = path.rfind('/');
  const std::string dir =
      (slash != std::string::npos && slash > 0) ? path.substr(0, slash) : ".";
  if (dir != ".") (void)mkdir(dir.c_str(), 0755);

  std::string existing;
  const ConfigReadStatus status = read_config_file(path, existing);
  if (status == ConfigReadStatus::Error || status == ConfigReadStatus::TooLarge)
    return false;
  if (status == ConfigReadStatus::Missing) existing.clear();

  const std::string out = render_config(existing, values);
  if (out.size() > ps5vol::web::kConfigMaxBytes) return false;

  static std::atomic<unsigned> seq{0};
  char tmp[640] = {};
  int fd = -1;
  for (int attempt = 0; attempt < 4 && fd < 0; ++attempt) {
    snprintf(tmp, sizeof(tmp), "%s.tmp.%d.%u", path.c_str(), (int)getpid(),
             seq.fetch_add(1));
    fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0 && errno != EEXIST) return false;
  }
  if (fd < 0) return false;
  (void)fchmod(fd, 0600);
  bool ok = true;
  size_t written = 0;
  while (written < out.size()) {
    const ssize_t w = write(fd, out.data() + written, out.size() - written);
    if (w < 0 && errno == EINTR) continue;
    if (w <= 0) {
      ok = false;
      break;
    }
    written += (size_t)w;
  }
  if (ok && fsync(fd) != 0) ok = false;
  if (close(fd) != 0) ok = false;
  if (!ok) {
    unlink(tmp);
    return false;
  }
  if (rename(tmp, path.c_str()) != 0) {
    unlink(tmp);
    return false;
  }
  const int dir_fd = open(dir.c_str(), O_RDONLY);
  if (dir_fd >= 0) {
    (void)fsync(dir_fd);
    close(dir_fd);
  }
  invalidate_config_cache();
  return true;
}

bool write_config(const std::string &ip, int step, const std::string &scheme,
                  const std::string &modifier, const std::string &axis,
                  const std::string &pin_hash) {
  ConfigValues values;
  values.wiim_ip = ip;
  values.volume_step = step;
  values.wiim_scheme = scheme;
  values.control_modifier = modifier;
  values.control_axis = axis;
  values.settings_pin_hash = pin_hash;
  return write_config_values(values);
}

bool random_pin_salt(uint8_t salt[ps5vol::web::kPinSaltBytes]) {
  const int fd = open("/dev/urandom", O_RDONLY);
  if (fd < 0) return false;
  size_t got = 0;
  while (got < ps5vol::web::kPinSaltBytes) {
    const ssize_t n = read(fd, salt + got, ps5vol::web::kPinSaltBytes - got);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) break;
    got += static_cast<size_t>(n);
  }
  close(fd);
  return got == ps5vol::web::kPinSaltBytes;
}

bool make_pin_hash(const std::string &pin, std::string &out) {
  uint8_t salt[ps5vol::web::kPinSaltBytes] = {};
  if (!random_pin_salt(salt)) return false;
  out =
      ps5vol::web::encode_pin_hash(pin, salt, ps5vol::web::kPinHashIterations);
  return true;
}

void migrate_legacy_pin() {
  const std::string path = config_path();
  std::string text;
  if (read_config_file(path, text) != ConfigReadStatus::Ok) return;
  const ConfigValues parsed = parse_config_text(text);
  if (parsed.settings_pin.empty()) return;
  ConfigValues updated = parsed;
  const bool had_hash = !updated.settings_pin_hash.empty();
  if (!had_hash &&
      !make_pin_hash(parsed.settings_pin, updated.settings_pin_hash)) {
    LOG_WARN("ps5vol-web: could not hash legacy PIN; keeping it until the "
             "next config save");
    return;
  }
  updated.settings_pin.clear();
  if (!write_config_values(updated)) {
    LOG_WARN("ps5vol-web: could not remove legacy plaintext PIN");
    return;
  }
  LOG_INFO(had_hash ? "ps5vol-web: removed legacy plaintext PIN entry"
                    : "ps5vol-web: migrated settings PIN to a salted hash");
}

void respond_config(int fd, const ConfigValues &cfg) {
  NetBridgeState s{};
  net_bridge_get_state(&s);
  const std::string config_ip =
      valid_unicast_ipv4(cfg.wiim_ip) ? cfg.wiim_ip : std::string();
  const std::string applied_ip =
      s.wiim_ip[0] ? std::string(s.wiim_ip) : std::string();
  const std::string applied_scheme =
      s.wiim_scheme[0] ? std::string(s.wiim_scheme) : cfg.wiim_scheme;
  const int applied_step = s.volume_step > 0 ? s.volume_step : cfg.volume_step;
  const bool configured = !applied_ip.empty();
  const bool synced = configured && s.synced;
  const ps5vol::RuntimeStatus rt = ps5vol::runtime_status_get();
  const HomeTileState tile = home_tile_state();
  char head[1024];
  snprintf(head, sizeof(head),
           "{\"version\":\"%s\",\"wiim_ip\":\"%s\",\"wiim_scheme\":\"%s\","
           "\"volume_step\":%d,\"applied_wiim_ip\":\"%s\","
           "\"applied_wiim_scheme\":\"%s\",\"applied_volume_step\":%d,"
           "\"control_modifier\":\"%s\",\"control_axis\":\"%s\","
           "\"pin_set\":%s,\"synced\":%s,\"volume\":%d,\"mute\":%s,"
           "\"age_ms\":%lld,\"watcher_online\":%s,\"watcher_pid\":%d,"
           "\"shell_pid\":%d,\"inject_failures\":%d,\"inject_gave_up\":%s,"
           "\"tile_on\":%s,\"tile_busy\":%s,\"tile_error\":\"",
           ps5vol::kVersion, config_ip.c_str(), cfg.wiim_scheme.c_str(),
           cfg.volume_step, applied_ip.c_str(), applied_scheme.c_str(),
           applied_step, cfg.control_modifier.c_str(), cfg.control_axis.c_str(),
           cfg.has_pin() ? "true" : "false", synced ? "true" : "false",
           synced ? s.volume : -1, (synced && s.mute) ? "true" : "false",
           synced ? s.last_sync_age_ms : -1LL,
           rt.watcher_online ? "true" : "false", rt.watcher_pid, rt.shell_pid,
           rt.inject_failures, rt.inject_gave_up ? "true" : "false",
           tile.on ? "true" : "false", tile.busy ? "true" : "false");
  std::string json(head);
  json += ps5vol::json_escape(tile.error);
  char tail[256];
  snprintf(tail, sizeof(tail),
           "\",\"last_event\":%d,\"last_event_age_ms\":%lld,"
           "\"last_error\":\"",
           s.last_event, s.last_event_age_ms);
  json += tail;
  json += ps5vol::json_escape(s.last_error);
  snprintf(tail, sizeof(tail), "\",\"last_error_age_ms\":%lld}",
           s.last_error_age_ms);
  json += tail;
  respond(fd, 200, "application/json; charset=utf-8", json.data(), json.size());
}

void respond_learn(int fd, bool start) {
  RawInputState s{};
  net_bridge_arm_raw_capture(start, &s);
  char json[256];
  snprintf(json, sizeof(json),
           "{\"current_mask\":%u,\"chord_mask\":%u,"
           "\"completed_seq\":%llu,\"completed_age_ms\":%lld}",
           s.current_mask, s.chord_mask, (unsigned long long)s.completed_seq,
           s.completed_age_ms);
  respond_json(fd, 200, json);
}

/* Last kTailBytes of a file, starting at a line boundary when truncated.
 * Missing/unreadable files read as "". */
std::string read_tail(const char *path, size_t max_bytes) {
  const int fd = open(path, O_RDONLY);
  if (fd < 0) return "";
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
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) break;
    got += (size_t)n;
  }
  close(fd);
  out.resize(got);
  if (start > 0) {
    const size_t nl = out.find('\n');
    if (nl != std::string::npos) out.erase(0, nl + 1);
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

/* The page's JavaScript button table is generated from the same shared table
 * the watcher and server use, so capture and parsing cannot drift apart. */
std::string build_page() {
  std::string buttons = "[";
  for (size_t i = 0; i < ps5vol::kButtonCount; ++i) {
    if (i != 0) buttons += ",";
    char item[160];
    snprintf(item, sizeof(item), "{bit:0x%x,id:'%s',label:'%s'}",
             ps5vol::kButtons[i].bit, ps5vol::kButtons[i].id,
             ps5vol::kButtons[i].label);
    buttons += item;
  }
  buttons += "]";
  std::string page(kPage);
  const std::string marker = "__BUTTONS__";
  const size_t pos = page.find(marker);
  if (pos != std::string::npos) page.replace(pos, marker.size(), buttons);
  return page;
}

void handle_post_config(int fd, const std::string &body) {
  std::string ip, step_text;
  if (!form_get(body, "wiim_ip", ip) ||
      !form_get(body, "volume_step", step_text)) {
    respond_error(fd, 400, "missing wiim_ip or volume_step");
    return;
  }
  if (!valid_unicast_ipv4(ip)) {
    respond_error(fd, 400, "wiim_ip must be a valid unicast IPv4 address");
    return;
  }
  if (step_text.empty() || step_text.size() > 2) {
    respond_error(fd, 400, "volume_step must be an integer from 1 to 20");
    return;
  }
  long step = 0;
  for (const char c : step_text) {
    if (c < '0' || c > '9') {
      respond_error(fd, 400, "volume_step must be an integer from 1 to 20");
      return;
    }
    step = step * 10 + (c - '0');
  }
  if (step < 1 || step > 20) {
    respond_error(fd, 400, "volume_step must be an integer from 1 to 20");
    return;
  }

  /* Serialize the read-modify-write of config.ini across client threads. */
  ConfigGuard config_guard;

  /* Control fields are optional for older clients: keep the current values
   * when omitted. */
  ConfigValues current;
  const ConfigReadStatus read_status = load_config_values(current);
  if (read_status == ConfigReadStatus::Error ||
      read_status == ConfigReadStatus::TooLarge) {
    respond_error(fd, 500,
                  read_status == ConfigReadStatus::TooLarge
                      ? "config.ini is too large"
                      : "could not read config.ini");
    return;
  }
  std::string modifier = current.control_modifier;
  std::string axis = current.control_axis;
  std::string scheme = current.wiim_scheme;
  std::string modifier_in, axis_in, scheme_in;
  if (form_get(body, "control_modifier", modifier_in)) {
    modifier = canonical_modifier(modifier_in);
    if (modifier.empty()) {
      respond_error(
          fd, 400, "control_modifier must be 1-4 valid buttons separated by +");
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
  if (form_get(body, "wiim_scheme", scheme_in)) {
    trim_string(scheme_in);
    if (scheme_in != "http" && scheme_in != "https") {
      respond_error(fd, 400, "wiim_scheme must be http or https");
      return;
    }
    scheme = scheme_in;
  }
  if (modifier_conflicts_with_axis(modifier, axis)) {
    respond_error(
        fd, 400,
        "control_modifier cannot use D-pad up/down with the D-pad axis");
    return;
  }

  /* Optional PIN changes: clear_pin=1 removes it; a non-empty new_pin sets
   * it; otherwise the current value is kept (hashing a legacy plaintext PIN
   * during this save). Only the salted hash is written to config.ini. */
  std::string pin_hash = current.settings_pin_hash;
  std::string clear_pin, new_pin;
  const bool cleared =
      form_get(body, "clear_pin", clear_pin) &&
      (clear_pin == "1" || clear_pin == "true" || clear_pin == "on");
  if (cleared) {
    pin_hash.clear();
  } else if (form_get(body, "new_pin", new_pin) && !new_pin.empty()) {
    if (!valid_pin(new_pin)) {
      respond_error(fd, 400,
                    "new_pin must be 4-64 visible characters without spaces");
      return;
    }
    if (!make_pin_hash(new_pin, pin_hash)) {
      respond_error(fd, 500, "could not generate a PIN salt");
      return;
    }
  } else if (pin_hash.empty() && !current.settings_pin.empty()) {
    if (!make_pin_hash(current.settings_pin, pin_hash)) {
      respond_error(fd, 500, "could not generate a PIN salt");
      return;
    }
  }

  if (!write_config(ip, (int)step, scheme, modifier, axis, pin_hash)) {
    respond_error(fd, 500, "could not write config.ini");
    return;
  }
  net_bridge_request_reload();
  LOG_INFO("ps5vol-web: config saved (wiim=%s://%s, volume_step=%ld, "
           "modifier=%s, axis=%s, pin_set=%s)",
           scheme.c_str(), ip.c_str(), step, modifier.c_str(), axis.c_str(),
           pin_hash.empty() ? "no" : "yes");
  respond_json(fd, 200, "{\"ok\":true}");
}

void handle_post_volume(int fd, const std::string &body) {
  std::string action;
  if (!form_get(body, "action", action)) {
    respond_error(fd, 400, "missing action");
    return;
  }
  char token = 0;
  if (action == "up")
    token = 'D';
  else if (action == "down")
    token = 'U';
  else if (action == "mute" || action == "toggle_mute")
    token = 'M';
  else {
    respond_error(fd, 400, "action must be up, down or mute");
    return;
  }
  if (!net_bridge_send_event(token)) {
    respond_error(fd, 503, "network worker is not ready");
    return;
  }
  respond_json(fd, 200, "{\"ok\":true}");
}

/* Returns the body offset after the blank line, or 0 if headers are not
 * complete yet. */
size_t find_header_end(const char *buf, size_t len) {
  if (len < 4) return 0;
  for (size_t i = 0; i + 3 < len; ++i) {
    if (buf[i] == '\r' && buf[i + 1] == '\n' && buf[i + 2] == '\r' &&
        buf[i + 3] == '\n')
      return i + 4;
  }
  return 0;
}

/* Per-source-IP throttle for wrong PINs. Missing PINs (the locked page polls
 * /api/config without one) are not counted; only supplied wrong values are. */
constexpr int kPinMaxFailures = 5;
constexpr int64_t kPinFailureWindowMs = 60 * 1000;
#ifdef PS5VOL_HOST_TESTS
constexpr int64_t kPinLockoutMs = 200;
#else
constexpr int64_t kPinLockoutMs = 15 * 1000;
#endif

struct PinThrottleEntry {
  bool used = false;
  uint32_t ip = 0;
  int failures = 0;
  int64_t window_start_ms = 0;
  int64_t locked_until_ms = 0;
};
PinThrottleEntry g_pin_throttle[8];
pthread_mutex_t g_pin_throttle_mu = PTHREAD_MUTEX_INITIALIZER;

PinThrottleEntry *pin_entry_locked(uint32_t ip, bool create, int64_t now) {
  PinThrottleEntry *empty = nullptr;
  PinThrottleEntry *oldest = nullptr;
  for (PinThrottleEntry &e : g_pin_throttle) {
    if (e.used && e.ip == ip) return &e;
    if (!e.used && !empty) empty = &e;
    if (e.used && (!oldest || e.window_start_ms < oldest->window_start_ms))
      oldest = &e;
  }
  if (!create) return nullptr;
  PinThrottleEntry *e = empty ? empty : oldest;
  *e = PinThrottleEntry{};
  e->used = true;
  e->ip = ip;
  e->window_start_ms = now;
  return e;
}

bool pin_is_locked(uint32_t ip, int64_t now) {
  pthread_mutex_lock(&g_pin_throttle_mu);
  PinThrottleEntry *e = pin_entry_locked(ip, false, now);
  const bool locked = e && e->locked_until_ms > now;
  pthread_mutex_unlock(&g_pin_throttle_mu);
  return locked;
}

void pin_record_failure(uint32_t ip, int64_t now) {
  pthread_mutex_lock(&g_pin_throttle_mu);
  PinThrottleEntry *e = pin_entry_locked(ip, true, now);
  if (now - e->window_start_ms > kPinFailureWindowMs) {
    e->failures = 0;
    e->window_start_ms = now;
  }
  if (++e->failures >= kPinMaxFailures) {
    e->locked_until_ms = now + kPinLockoutMs;
    e->failures = 0;
    e->window_start_ms = now;
  }
  pthread_mutex_unlock(&g_pin_throttle_mu);
}

void pin_record_success(uint32_t ip) {
  pthread_mutex_lock(&g_pin_throttle_mu);
  PinThrottleEntry *e = pin_entry_locked(ip, false, 0);
  if (e) *e = PinThrottleEntry{};
  pthread_mutex_unlock(&g_pin_throttle_mu);
}

/* Read at most len bytes before an absolute monotonic deadline.
 * Returns -2 on timeout, -1 on error/EOF, otherwise bytes read. */
ssize_t recv_with_deadline(int fd, char *buf, size_t len, int64_t deadline) {
  for (;;) {
    const int64_t left = deadline - monotonic_ms();
    if (left <= 0) return -2;
    pollfd pfd{};
    pfd.fd = fd;
    pfd.events = POLLIN;
    const int pr = poll(&pfd, 1, (int)(left > 1000 ? 1000 : left));
    if (pr == 0) continue;
    if (pr < 0) {
      if (errno == EINTR) continue;
      return -1;
    }
    const ssize_t n = recv(fd, buf, len, 0);
    if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
      continue;
    return n <= 0 ? -1 : n;
  }
}

void handle_connection(int fd) {
  timeval tv{};
  tv.tv_sec = kTimeoutSec;
  (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

  uint32_t peer_ip = 0;
  sockaddr_in peer{};
  socklen_t peer_len = sizeof(peer);
  if (getpeername(fd, reinterpret_cast<sockaddr *>(&peer), &peer_len) == 0 &&
      peer.sin_family == AF_INET)
    peer_ip = peer.sin_addr.s_addr;

  const int64_t deadline = monotonic_ms() + kRequestDeadlineMs;
  char buf[kMaxHead + kMaxBody + 1];
  size_t got = 0;
  size_t header_end = 0;

  while (got < kMaxHead) {
    const ssize_t n =
        recv_with_deadline(fd, buf + got, kMaxHead - got, deadline);
    if (n == -2) {
      respond_error(fd, 408, "request timeout");
      return;
    }
    if (n < 0) return;
    got += (size_t)n;
    buf[got] = 0;
    header_end = find_header_end(buf, got);
    if (header_end != 0) break;
  }
  if (header_end == 0) {
    respond_error(fd, 400, "bad request");
    return;
  }

  char method[16] = {}, target[256] = {}, version[16] = {};
  const size_t first_eol = (size_t)(strstr(buf, "\r\n") - buf);
  char first[320];
  const size_t first_len =
      first_eol < sizeof(first) - 1 ? first_eol : sizeof(first) - 1;
  memcpy(first, buf, first_len);
  first[first_len] = 0;
  if (sscanf(first, "%15s %255s %15s", method, target, version) != 3 ||
      strncmp(version, "HTTP/", 5) != 0) {
    respond_error(fd, 400, "bad request line");
    return;
  }
  if (header_count(buf, header_end, "Host") > 1) {
    respond_error(fd, 400, "duplicate Host");
    return;
  }
  if (header_count(buf, header_end, "Content-Length") > 1) {
    respond_error(fd, 400, "duplicate Content-Length");
    return;
  }

  size_t body_len = 0;
  std::string content_len_text;
  const bool has_body_len =
      header_value(buf, header_end, "Content-Length", content_len_text);
  if (has_body_len && !parse_content_length(content_len_text, &body_len)) {
    respond_error(fd, 400, "invalid Content-Length");
    return;
  }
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
      const ssize_t n = recv_with_deadline(
          fd, buf + got, header_end + body_len - got, deadline);
      if (n == -2) {
        respond_error(fd, 408, "request timeout");
        return;
      }
      if (n < 0) return;
      got += (size_t)n;
    }
  }
  const size_t actual_body = (got > header_end) ? (got - header_end) : 0;
  const size_t body_use =
      has_body_len && body_len < actual_body ? body_len : actual_body;
  std::string body(buf + header_end, body_use);
  buf[header_end] = 0; /* null-terminate headers for line parsing */

  char *query = strchr(target, '?');
  bool learn_start = false;
  if (query) {
    learn_start = strcmp(query + 1, "start=1") == 0;
    *query = 0;
  }

  std::string host_header;
  if (!header_value(buf, header_end, "Host", host_header) ||
      !host_allowed(host_header)) {
    respond_error(fd, 403, "host not allowed");
    return;
  }

  if (strcmp(method, "POST") == 0 && !same_origin_post(buf, header_end)) {
    respond_error(fd, 403, "cross-origin request refused");
    return;
  }

  /* Optional PIN gate for every /api/ endpoint (the HTML page itself stays
   * readable so it can show the unlock prompt). Load the config once per
   * request and reuse it for /api/config. */
  ConfigValues api_cfg;
  if (strncmp(target, "/api/", 5) == 0) {
    const bool learn_request = strcmp(target, "/api/learn") == 0;
    const ConfigReadStatus status = load_config_values(api_cfg, learn_request);
    if (status == ConfigReadStatus::Error ||
        status == ConfigReadStatus::TooLarge) {
      /* If config.ini cannot be read we cannot check a PIN; allow the logs
       * endpoint so the page can still show diagnostics while it is repaired.
       */
      if (strcmp(method, "GET") == 0 && strcmp(target, "/api/logs") == 0) {
        respond_logs(fd);
        return;
      }
      respond_error(fd, 500,
                    status == ConfigReadStatus::TooLarge
                        ? "config.ini is too large"
                        : "could not read config.ini");
      return;
    }
    if (api_cfg.has_pin()) {
      if (header_count(buf, header_end, "X-PS5Vol-Pin") > 1) {
        respond_error(fd, 400, "duplicate PIN header");
        return;
      }
      const int64_t now = monotonic_ms();
      if (pin_is_locked(peer_ip, now)) {
        respond_error(fd, 429, "too many PIN attempts; try again later");
        return;
      }
      std::string supplied_pin;
      const bool supplied =
          header_value(buf, header_end, "X-PS5Vol-Pin", supplied_pin);
      if (!supplied || !verify_api_pin(api_cfg, supplied_pin)) {
        if (supplied && !supplied_pin.empty()) pin_record_failure(peer_ip, now);
        respond_error(fd, 401, "PIN required");
        return;
      }
      pin_record_success(peer_ip);
    }
  }

  if (strcmp(method, "GET") == 0) {
    if (strcmp(target, "/") == 0 || strcmp(target, "/index.html") == 0) {
      respond(fd, 200, "text/html; charset=utf-8", g_page_cache.data(),
              g_page_cache.size());
    } else if (strcmp(target, "/api/config") == 0) {
      respond_config(fd, api_cfg);
    } else if (strcmp(target, "/api/learn") == 0) {
      respond_learn(fd, learn_start);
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
    } else if (strcmp(target, "/api/volume") == 0) {
      handle_post_volume(fd, body);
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

int open_listener_socket() {
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return -1;
  int one = 1;
  (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons((uint16_t)g_port);
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  if (bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0 ||
      listen(fd, 8) != 0) {
    const int err = errno;
    close(fd);
    errno = err;
    return -1;
  }
  return fd;
}

int open_listener_retry() {
  int fd = -1;
  while (fd < 0) {
    fd = open_listener_socket();
    if (fd < 0) {
      LOG_WARN("ps5vol-web: cannot bind TCP %d errno=%d; retrying", g_port,
               errno);
      sleep(2);
    }
  }
  return fd;
}

void *server_thread(void *) {
  int fd = open_listener_retry();
  int64_t last_active_ms = monotonic_ms();
  LOG_INFO("ps5vol-web: settings page on http://<PS5-IP>:%d/", g_port);

  for (;;) {
    /* Poll so a listener invalidated by a network/rest-mode reset is
     * detected and recreated even if accept() would block forever. */
    pollfd pfd{};
    pfd.fd = fd;
    pfd.events = POLLIN;
    const int pr = poll(&pfd, 1, 5000);
    if (pr < 0) {
      if (errno == EINTR) continue;
      LOG_WARN("ps5vol-web: listener poll failed errno=%d; recreating", errno);
      close(fd);
      fd = open_listener_retry();
      last_active_ms = monotonic_ms();
      LOG_INFO("ps5vol-web: settings page listening again on port %d", g_port);
      continue;
    }
    if (pr == 0) {
      int type = 0;
      socklen_t type_len = sizeof(type);
      const bool invalid =
          getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &type_len) != 0 ||
          type != SOCK_STREAM;
      const int64_t now = monotonic_ms();
      if (invalid || now - last_active_ms >= 30000) {
        if (invalid) LOG_WARN("ps5vol-web: listener invalid; recreating");
        close(fd);
        fd = open_listener_retry();
        last_active_ms = monotonic_ms();
        if (invalid)
          LOG_INFO("ps5vol-web: settings page listening again on port %d",
                   g_port);
      }
      continue;
    }
    if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
      LOG_WARN("ps5vol-web: listener error revents=0x%x; recreating",
               (unsigned)pfd.revents);
      close(fd);
      fd = open_listener_retry();
      last_active_ms = monotonic_ms();
      LOG_INFO("ps5vol-web: settings page listening again on port %d", g_port);
      continue;
    }
    if (!(pfd.revents & POLLIN)) continue;
    const int client = accept(fd, nullptr, nullptr);
    if (client < 0) {
      if (errno == EINTR || errno == ECONNABORTED || errno == EPROTO ||
          errno == EAGAIN || errno == EWOULDBLOCK)
        continue;
      if (errno == EMFILE || errno == ENFILE) {
        LOG_WARN("ps5vol-web: accept fd limit errno=%d; retrying", errno);
        usleep(100 * 1000);
        continue;
      }
      const int err = errno;
      (void)err;
      LOG_WARN("ps5vol-web: accept failed errno=%d; recreating listener", err);
      close(fd);
      fd = open_listener_retry();
      last_active_ms = monotonic_ms();
      LOG_INFO("ps5vol-web: settings page listening again on port %d", g_port);
      continue;
    }
    last_active_ms = monotonic_ms();
    if (g_clients.fetch_add(1) >= kMaxClients) {
      g_clients.fetch_sub(1);
      close(client);
      continue;
    }
    pthread_t thread;
    if (pthread_create(
            &thread, nullptr, client_thread,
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
  g_page_cache = build_page();
  migrate_legacy_pin();
#ifdef PS5VOL_HOST_TESTS
  const char *port_env = getenv("PS5VOL_SETTINGS_PORT");
  if (port_env && *port_env) {
    const int port = atoi(port_env);
    if (port > 0 && port <= 65535) g_port = port;
  }
#endif
  pthread_t thread;
  const int rc = pthread_create(&thread, nullptr, server_thread, nullptr);
  if (rc != 0) {
    LOG_ERROR("ps5vol-web: pthread_create failed rc=%d", rc);
    return rc;
  }
  pthread_detach(thread);
  return 0;
}

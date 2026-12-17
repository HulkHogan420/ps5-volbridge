# Custom HTTP output profiles

User-defined outputs let you control many local amps with HTTP(S) without
rebuilding the payload. Profiles are JSON files stored in:

```text
/data/ps5vol/outputs/<anything>.json
```

A profile with `"id": "living-room-amp"` is selected in `config.ini` as:

```ini
output=custom:living-room-amp
wiim_ip=192.168.1.50
```

Custom profiles use their own `base.scheme` (`http` or `https`). The legacy
`wiim_scheme` config key applies only to the built-in WiiM output.

## Schema (version 1)

```json
{
  "schema": 1,
  "id": "living-room-amp",
  "name": "Living Room Amp",
  "description": "Optional note",
  "base": { "scheme": "http", "port": 80, "path": "" },
  "volume": { "min": 0, "max": 100, "unmute_on_volume": true },
  "status": {
    "method": "GET",
    "path": "/api/status",
    "headers": { "X-Token": "optional-static-header" },
    "volume": { "type": "json", "path": "volume" },
    "mute": { "type": "json", "path": "muted" }
  },
  "commands": {
    "volume_up": [
      { "method": "POST", "path": "/api/volume", "body": "{\"volume\":{target}}" }
    ],
    "volume_down": [
      { "method": "POST", "path": "/api/volume", "body": "{\"volume\":{target}}" }
    ],
    "mute_on": [
      { "method": "POST", "path": "/api/mute", "body": "{\"muted\":true}" }
    ],
    "mute_off": [
      { "method": "POST", "path": "/api/mute", "body": "{\"muted\":false}" }
    ]
  },
  "discovery": {
    "manufacturer": ["Example Audio"],
    "model": ["Amp 100", "Amp 200"],
    "name": ["Living Room"]
  }
}
```

- `status.volume` / `status.mute` parsers:
  - `{"type":"json","path":"a.b.0"}` reads a JSON field/nested path. Numeric
    strings and booleans (`true`/`false`, `0`/`1`) are accepted for mute.
  - Optional `"scale": 100` multiplies a decimal number before rounding (for
    APIs such as Home Assistant `volume_level` in 0–1).
  - `{"type":"regex","pattern":"volume=([0-9]+)"}` captures a POSIX ERE match
    (first capture group, or the whole match if there is no group).
- `volume.mode` is `"absolute"` by default. Set `"mode": "relative"` for
  devices that only take keypress/relative commands (for example Roku TV ECP):
  the backend sends `volume_up`/`volume_down` once per volume point and
  supports `mute_toggle` for single-key mute devices.
- `commands.volume_up` / `volume_down` are arrays of 1–4 ordered request steps.
  Methods are `GET`, `POST`, or `PUT`. `mute_on` and `mute_off` must be supplied
  together, or use `mute_toggle` for devices with a single toggle endpoint.
- Templates may use:
  `{ip}`, `{scheme}`, `{port}`, `{base_path}`,
  `{volume}`, `{volume_norm}`, `{volume_ratio}`, `{target}`,
  `{target_norm}`, `{target_ratio}`, `{step}`, `{delta}`, `{mute}`.
  `volume`/`target` are in the profile's `volume.min..max` device scale;
  `volume_norm`/`target_norm` are normalized 0–100; `volume_ratio`/
  `target_ratio` are normalized decimals 0.000–1.000 (for Home Assistant
  `volume_level`). Literal JSON braces such as `{"volume":{target}}` are
  preserved.
- `discovery` is optional. Each list contains case-insensitive substrings;
  any pattern in a list may match that UPnP field, and every list you provide
  must match. A profile with a discovery rule can be offered by
  `GET /api/discover` and selected from the settings page's **Discover
  devices on LAN** results.
- Headers are static; `Host`, `Content-Length`, `Connection` and
  `Transfer-Encoding` cannot be overridden.
- Profiles are strict: unknown keys, invalid paths, invalid regexes, reserved
  headers and malformed templates are rejected. Invalid profiles are skipped
  with a warning in the host log.
- User profiles currently support HTTP(S) requests only. Complex protocols
  (SOAP/UPnP, telnet, binary) belong in compiled output adapters.

## Examples

- `examples/generic-http-amp.json` — JSON status and body commands.
- `examples/regex-status-amp.json` — text status with regex parsing.
- `examples/multi-step-scaled-amp.json` — nested JSON, two-step volume commands
  and a 0–200 device volume scale.
- `examples/kodi-jsonrpc.json` — Kodi JSON-RPC over HTTP port 8080.
- `examples/vlc-http.json` — VLC HTTP interface on port 8080.
- `examples/home-assistant-media-player.json` — Home Assistant REST
  `media_player` bridge with decimal scaling and bearer token header.
- `examples/roku-tv-ecp.json` — Roku TV ECP relative keypress profile.

Copy an example to `/data/ps5vol/outputs/` and adjust the ID, paths and body
format to match your device, or use the settings page's **Outputs** section to
create, validate/test, edit and delete profiles. After saving a profile, pick
it in **Output device** and click **Save & apply** to activate it. The settings
page also exposes the same operations through `GET /api/outputs`,
`GET /api/outputs/{id}`, `POST /api/outputs/test`, `POST /api/outputs/{id}` and
`DELETE /api/outputs/{id}`.

---
name: fake-dmserver
description: >-
  Use this skill when starting, running, testing, or configuring fake_dmserver
  with Chromium/Chrome (desktop, iOS, Android) for policy testing, or when
  authoring policy.json configurations.
---

# Fake DMServer

`fake_dmserver` is a local Device Management test server for testing cloud
policies without an external server. This skill covers desktop (Linux and
macOS), iOS, and Android; for ChromeOS, see
`components/policy/tools/fake_dmserver/chromeos_instructions.md`.

## Policy Lookup

- **Source of Truth**: Look up policy names, types, scopes, and schemas in YAML
  templates under `components/policy/resources/templates/policy_definitions/`
  (indexed in `components/policy/resources/templates/policies.yaml`). Do not
  inspect Chromium C++ source just to find policy names or schemas.
- **Verify Before Authoring**: Confirm every policy key exists in
  `policy_definitions/`, and check `schema:`, `example_value:`, `supported_on:`
  (target platform), and `per_profile:` (machine vs. user scope). Include only
  policies needed for the task.

## Authoring `policy.json`

`fake_dmserver` ingests `policy.json` directly via `--policy-path=<path>` (no
protobuf compilation or preprocessing scripts needed). Minimal example:

```json
{
  "policy_user": "alice@example.com",
  "machine": {
    "ShowHomeButton": true
  }
}
```

Key rules and gotchas:

- **Scopes & Levels**: Use `"machine"` / `"user"` for mandatory policies, and
  `"recommended_machine"` / `"recommended_user"` for recommended policies.
  Default to `"machine"` so policies apply on startup via CBCM. `"user"`
  policies require signing into a profile with any managed (non-consumer)
  account (no need to match `policy_user`).
- **Allowed Domains**: If set, `policy_user` MUST use `@example.com`,
  `@chromepolicytest.com`, or `@managedchrome.com` (defaults to
  `username@example.com`). `managed_users` defaults to `["*"]`.
- **JSON-Typed Policies**: Pass raw JSON objects or arrays (e.g.
  `ExtensionSettings`), NOT pre-serialized escaped strings—`fake_dmserver`
  rejects string values for JSON policies.
- **Silent Skips**: Unknown policy names and wrong value types log warnings and
  are silently skipped (even `POST /admin/api/policies` returns `200 OK`). Check
  `fake_dmserver` stderr or `chrome://policy` if a policy does not appear.
- **Signing Keys**: Do NOT set `use_universal_signing_keys`; desktop Chrome
  rejects those signatures.
- **Live Reload**: Saving `policy.json` automatically reloads policies and
  pushes FCM invalidations to Chrome without restarting (on iOS and Android, FCM
  push invalidations aren't supported, so tap "Reload policies" in
  `chrome://policy` after editing).
- **Other Keys**: See
  `components/policy/tools/fake_dmserver/desktop_instructions.md` for extension
  policies (`machine-extensions`, `machine-extension-install`) and other
  top-level keys.

## Running `fake_dmserver` and Chrome

- **Build**: Build `fake_dmserver` in a host build directory (e.g.,
  `out/Default` with no `target_os`) and `chrome` (`chrome_public_apk` on
  Android) in the target build directory (`out/Default` for desktop,
  `out/Debug-iphonesimulator` for iOS, `out/Android` for Android) if binaries
  are missing, after a sync, or after source edits.
- **GN Arg**: `--use-fake-dmserver` requires `allow_fake_dmserver = true`
  (default on unbranded `is_linux`, `is_mac`, `is_ios`, and `is_android`
  builds). Chrome-branded builds without this arg silently ignore
  `--use-fake-dmserver`.
- **Server**: Run `fake_dmserver --policy-path=<path>` (keep `policy.json` and
  `--user-data-dir` in `/tmp`, not the repo). Defaults to HTTP port `6112` and
  FCM port `6113`; readiness check is `GET http://127.0.0.1:6112/test/ping`.
  Unknown flags are rejected (`--help` lists `--port`, `--fcm-port`, `--no-fcm`,
  etc.). Writes `state.json`, `fake_gcm_server_state.json`, and report files
  (`.pb`/`.textproto`) alongside `policy.json` by default.
- **Browser (Desktop)**: Launch
  `chrome --use-fake-dmserver=always-enroll --user-data-dir=<tmp>`. This
  supplies a dummy CBCM enrollment token and configures the local DMServer,
  real-time reporting, and mock FCM endpoints (`--gcm-mcs-endpoint`,
  `--gcm-checkin-url`, `--gcm-registration-url`).
- **Browser (iOS Simulator)**: Start `fake_dmserver` with `--no-fcm`, and launch
  with
  `vpython3 ios/tools/run_app.py --wipe --args=--use-fake-dmserver=always-enroll`
  (omit `--wipe` on subsequent runs to keep enrollment). See
  `components/policy/tools/fake_dmserver/ios_instructions.md`.
- **Browser (Android)**: Start `fake_dmserver` with `--no-fcm`, forward the port
  with `adb reverse tcp:6112 tcp:6112`, and launch `chrome_public_apk` with
  `--args="--use-fake-dmserver=always-enroll --disable-fre"`. See
  `components/policy/tools/fake_dmserver/android_instructions.md`.

## Admin Dashboard & REST API

- **Dashboard**: `http://127.0.0.1:6112/admin` (clients, browser/profile
  reports, real-time events, live `policy.json` editor, remote commands).
- **REST API**: Under `http://127.0.0.1:6112/admin/api/`. **All** `POST`
  requests (including bodyless `POST /admin/api/policies/invalidate`) MUST send
  `Content-Type: application/json`, or the server returns HTTP 415. See
  `components/policy/tools/fake_dmserver/rest_api.md` for endpoints, schemas,
  and remote command types.

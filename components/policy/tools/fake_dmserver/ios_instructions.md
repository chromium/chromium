# Local Policy Testing on iOS

This workflow is for users who want to run `fake_dmserver` on a macOS host and
connect Chromium for iOS on an iOS simulator to it.

### Step 1: Build and Start `fake_dmserver` on the Host Mac

`fake_dmserver` is a host binary. An iOS build directory cannot build it, so
use a separate macOS host build directory (for example, `out/Default` with no
`target_os` in `args.gn`).

Create a `policies.json` file (for example, `$HOME/dmserver_data/policies.json`)
with iOS-supported policies:

```json
{
  "policy_user": "alice@example.com",
  "machine": {
    "AllowDinosaurEasterEgg": true
  }
}
```

> **Important**: Desktop and iOS Chromium validate cloud policy signatures
> against Google's production verification key. `fake_dmserver` includes
> pre-computed production key signatures for `example.com`,
> `chromepolicytest.com`, and `managedchrome.com` only.

Build and start `fake_dmserver`:

```bash
autoninja -C out/Default fake_dmserver
out/Default/fake_dmserver --policy-path=$HOME/dmserver_data/policies.json --no-fcm
```

### Step 2: Build and Launch Chromium for iOS on the Simulator

The `--use-fake-dmserver` switch is available when `allow_fake_dmserver` is
true (the default for unbranded `is_ios` builds). In your iOS simulator build
directory (for example, `out/Debug-iphonesimulator`), build `chrome` and launch
it with `run_app.py`:

```bash
autoninja -C out/Debug-iphonesimulator chrome
vpython3 ios/tools/run_app.py --wipe --args=--use-fake-dmserver=always-enroll
```

Use `--args=--use-fake-dmserver=always-enroll` with `=` so `run_app.py` does
not parse `--use-fake-dmserver` as its own flag. Omit `--wipe` on subsequent
launches to keep the enrolled state.

> **Warning (iOS)**: Each app bundle ID has its own container, so an
> unbranded `Chromium` build does not share DM tokens with `Google Chrome`.
> However, if the same development app enrolled on a real server earlier,
> `--use-fake-dmserver` will send that DM token to `fake_dmserver` unless you
> uninstall the app (or pass `--wipe` to `run_app.py`).

### Step 3: Verify Policies

Open `chrome://policy` in the iOS simulator app to see the policies from
`policies.json`. If you edit `policies.json` while the app is running, tap
"Reload policies" in `chrome://policy` to fetch the updated policies (iOS does
not support CBCM push invalidations).

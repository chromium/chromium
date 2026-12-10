# Local Policy Testing on Android

This workflow is for users who want to run `fake_dmserver` on a Linux or macOS
host and connect Chromium for Android on an emulator or USB device to it.

### Step 1: Build and Start `fake_dmserver` on the Host

`fake_dmserver` is a host binary. An Android build directory cannot build it,
so use a separate host build directory (for example, `out/Default` with no
`target_os` in `args.gn`).

Create a `policies.json` file (for example, `$HOME/dmserver_data/policies.json`)
and start `fake_dmserver` with `--no-fcm` (Android does not support push
invalidations):

```bash
autoninja -C out/Default fake_dmserver
out/Default/fake_dmserver --policy-path=$HOME/dmserver_data/policies.json \
  --no-fcm
```

> **Important**: Chromium validates cloud policy signatures against Google's
> production verification key. `fake_dmserver` includes pre-computed production
> key signatures for `example.com`, `chromepolicytest.com`, and
> `managedchrome.com` only.

### Step 2: Forward the Server Port with `adb reverse`

Forward port 6112 from the emulator or USB device to the host:

```bash
adb reverse tcp:6112 tcp:6112
```

### Step 3: Install and Launch Chromium for Android

The `--use-fake-dmserver` switch is available when `allow_fake_dmserver` is
true (the default for unbranded `is_android` builds). In your Android build
directory (for example, `out/Android`), install and launch the APK:

```bash
out/Android/bin/chrome_public_apk install
out/Android/bin/chrome_public_apk argv \
  --args="--use-fake-dmserver=always-enroll --disable-fre"
out/Android/bin/chrome_public_apk launch
```

> **Warning (Android)**: The DM token is stored in the app package's private
> shared preferences, so `org.chromium.chrome` does not share it with an
> installed Google Chrome. However, clearing app data or reinstalling is
> needed when switching servers, and on a managed device the OS platform policy
> enrollment token is sent to `fake_dmserver`.

### Step 4: Verify and Clean Up

Open `chrome://policy` on Android to see the policies from `policies.json`.
After editing `policies.json`, tap "Reload policies" in `chrome://policy`.

To clean up when finished:

```bash
adb reverse --remove-all
adb shell rm -f /data/local/tmp/chrome-command-line
```

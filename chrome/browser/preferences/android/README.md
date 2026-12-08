# Storing preferences

This guide is intended for developers of Chrome for Android who need to read
and/or write small amounts of data from Java to a persistent key-value store.

## PrefService

[`PrefService`][1] is a JNI bridge providing access to a native Chrome
[PrefService][2] instance. Prefs are registered through a `PrefRegistry` in C++
and exposed to Java by way of a `java_cpp_strings` build target such as
[this one][3].

*   Per-profile prefs: [`UserPrefs.get(profile)`][4].
*   App-wide prefs: [`LocalStatePrefs.get()`][5].

Both are only available after native initialization.

## SharedPreferencesManager

[`SharedPreferencesManager`][6] is a lightweight wrapper around Android
[SharedPreferences][7] to handle additional key management logic in Chrome. It
supports reading and writing simple key-value pairs to a file that is saved
across app sessions. In `//chrome`:

*   App-wide preferences use [`ChromeSharedPreferences`][8], with keys declared
    in [`ChromePreferenceKeys`][9].
*   Per-profile preferences use [`ProfileSharedPreferences`][14], with keys
    declared in [`ProfilePreferenceKeys`][15].

## FAQ

**Should I use SharedPreferences or PrefService?**

Prefer PrefService for new preferences. Compared to SharedPreferences, it:

*   Stores per-profile values with the profile, so each profile gets its own
    value, the value is deleted with the profile, and Incognito gets an
    in-memory overlay instead of writing to the regular profile.
*   Can be read from native C++ code, synced by Chrome Sync, and controlled by
    enterprise policy.

Use SharedPreferences only if the preference must be read or written:

*   Before native initialization (such as early startup UI before the profile
    is loaded or crash-recovery state), or from a process/background task that
    does not start native.
*   From a background thread, since `PrefService` can only be used on the UI
    thread.

**What if the PrefService type I need to access is not supported by PrefService
(i.e. double, Time, etc.)?**

If a base value type is supported by PrefService, then PrefService should be
extended to support it once it's needed.

**How do I access a PrefService pref associated with local state rather than
browser profile?**

Most Chrome for Android preferences should be associated with a specific
profile. If your preference should instead be associated with [local state][10]
(for example, if it is related to the First Run Experience), use
[`LocalStatePrefs.get()`][5] (with preference key constants exposed to Java by
way of [`java_pref_names_srcjar`][3]).

**Can I move a pref from SharedPreferences to PrefService?**

Yes. Register the new pref, switch the Java code to PrefService, and add an
entry to `kMigratedPrefs` in `android::GetMigratedPrefs()` in
[`browser_prefs_android.cc`][11] (see `SharedPreferencesMigrator` in
[`shared_preferences_migrator_android.h`][12] for the migration semantics).
Keep the old key in `ChromePreferenceKeys` while the migration code reads it,
then move it to `DeprecatedChromePreferenceKeys` when the migration is removed.

SharedPreferences values for per-profile data were shared by all profiles, so
the migrator copies them to the initial profile only. To avoid losing data if
the new pref is not written to disk, it clears the SharedPreferences key only
after the profile's prefs have been written; if Chrome exits first, a later
launch copies the value again. A value equal to the pref's default is not
copied, unless `copy_default_value` is set because readers use `HasPrefPath()`
to tell an explicit choice from no choice.

See [crrev.com/c/8869704][13] for an example that moves the last shared app
from SharedPreferences to a per-profile pref.

**Should I use the default SharedPreferences or create my own?**

You should prefer to use the default one through `SharedPreferencesManager`
unless you are going to store large amounts of data.

Rationale:

*   SharedPreferences are stored in binary xml files in the app's data directory
    and cached in memory the first time they are accessed.
*   The default one is prefetched on early start-up, so you can always rely on
    it being in memory (no need to read it on a background thread).


[1]: https://source.chromium.org/chromium/chromium/src/+/main:components/prefs/android/java/src/org/chromium/components/prefs/PrefService.java
[2]: https://chromium.googlesource.com/chromium/src/+/main/services/preferences/README.md
[3]: https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/preferences/BUILD.gn;drc=4ae1b7be67cd9b470ebcc90f2747a9f31f155b00;l=28
[4]: https://source.chromium.org/chromium/chromium/src/+/main:components/user_prefs/android/java/src/org/chromium/components/user_prefs/UserPrefs.java
[5]: https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/prefs/android/java/src/org/chromium/chrome/browser/prefs/LocalStatePrefs.java
[6]: https://source.chromium.org/chromium/chromium/src/+/main:base/android/java/src/org/chromium/base/shared_preferences/SharedPreferencesManager.java
[7]: https://developer.android.com/reference/android/content/SharedPreferences
[8]: https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/preferences/android/java/src/org/chromium/chrome/browser/preferences/ChromeSharedPreferences.java
[9]: https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/preferences/android/java/src/org/chromium/chrome/browser/preferences/ChromePreferenceKeys.java
[10]: https://www.chromium.org/developers/design-documents/preferences#TOC-Introduction
[11]: https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/android/preferences/browser_prefs_android.cc
[12]: https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/android/preferences/shared_preferences_migrator_android.h
[13]: https://crrev.com/c/8869704
[14]: https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/profiles/android/java/src/org/chromium/chrome/browser/profiles/ProfileSharedPreferences.java
[15]: https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/preferences/android/java/src/org/chromium/chrome/browser/preferences/ProfilePreferenceKeys.java

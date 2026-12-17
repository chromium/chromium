---
name: android-multiprofile
description: >-
  Gives guidance on multiprofile pitfalls, gotchas, and established solutions.
  Use whenever you are refactoring Chrome for Android to support multiple
  profiles, removing `getLastUsedRegularProfile()`, scoping `SharedPreferences`
  or `ProfileKeyedMap` / `ProfileTokenUtils`, or changing how a feature
  interacts with profiles.
---

# Chrome for Android Multiprofile Guide

Clank has been long assuming that only 1 global profile exists in the browser.
We now aim to support multiple profiles, and expect to see significant
refactoring of existing code to support this.

Desktop shared code already supports multiple profiles; prefer removing
`#if !BUILDFLAG(IS_ANDROID)` guards over inventing Android-only paths. Clank's
issues live in Android-specific Java/C++ glue built around pre-native UI
startup, one regular profile (`Default`), one primary Incognito profile, and
APK-wide OS APIs.

## Use Established Solutions

- **Tab / page code:** `tab.getProfile()` or
  `Profile.fromWebContents(webContents)`.
- **Window / Activity UI:** Observe a `Profile` supplier
  (`TabModelSelectorProfileSupplier` for active regular/OTR switches, or a
  `MonotonicObservableSupplier<Profile>` /
  `NullableObservableSupplier<Profile>`); store a direct `Profile` field only
  when post-native and destroyed before the profile. `ActivityProfileProvider`
  (`OneshotSupplier<ProfileProvider>`) resolves the activity's profile from its
  intent token (failing closed if invalid; falling back to
  `getLastUsedRegularProfile()` only when no token is present), without tracking
  regular/OTR switches — mark any still-missing upstream routing with
  `TODO(crbug.com/40254448)`.
- **Java-owned per-profile state (`ProfileKeyedMap`):** Use
  `static final ProfileKeyedMap<T>` (`createMapOfDestroyables()`). Set
  `ProfileSelection.REDIRECTED_TO_ORIGINAL` (shared with OTR) vs. default
  `OWN_INSTANCE` on the map instead of manually calling `getOriginalProfile()`.
  Use `ProfileKeyedMap<Boolean>` to replace `static boolean sInitialized`.
- **C++ `KeyedService` & JNI bridges:** Pass `@JniType("Profile*") Profile`
  across JNI (`FooFactory.getForProfile(profile)`) and delete C++ ambient calls
  (`GetLastUsedProfile*`, `GetActiveUserProfile`, `GetPrimaryUserProfile`,
  `GetLastUsedRegularProfileKey`). Do not wrap stateless shims in
  `ProfileKeyedMap`; for stateful wrappers around a C++ `KeyedService`, prefer
  C++ owning a `ScopedJavaGlobalRef` and destroying it in `Shutdown()`.
- **Internal Intents:** Use `ProfileTokenUtils` (`addProfileToIntent`,
  `resolveProfileToken`, `retrieveProfileFromIntent`, `getNotificationTag`) to
  encode which profile to use.
- **Preferences:** Prefer `UserPrefs.get(profile)` (`PrefService`) for
  per-profile prefs (sync, policy, OTR, and deletion work automatically) unless
  accessed off the UI thread or before native, or would be annoying to migrate;
  otherwise use `ProfileSharedPreferences.get(profile)` /
  `getSideStore(profile, baseFileName)`. Keep
  `ChromeSharedPreferences.getInstance()` and
  `ChromeSharedPreferences.getSideStore(fileName)` strictly for device/app-wide
  state. Never bypass via `ContextUtils.getAppSharedPreferences()`, direct
  `context.getSharedPreferences(name, ...)`, or `//base`'s
  `SharedPreferencesManager` directly. If converting an old SharedPreferences,
  be wary of migrating data and prefer `ProfileSharedPreferences` unless the
  migration is trivial or would be extremely low impact on users to lose this
  data.
- **Disk / cache paths:** Key by `profile.getBaseName()` (`"Default"`,
  `"Profile 1"`). Note `chrome::GetUserCacheDirectory()` maps `"Default"` to
  bare `Context.getCacheDir()` and secondary profiles to
  `getCacheDir()/<baseName>`.
- **Before native is initialized:**
  - *Defer via supplier (preferred):* Hold the `Activity`'s
    `OneshotSupplier<ProfileProvider>` and run work once populated post-native.
  - *Java state:* `PreNativeProfileKeyedMap<T>` takes
    `(factory, onProfileInitializedAction, destroyAction)` (optional leading
    `ProfileSelection`; a non-null `destroyAction` disables `LifetimeAssert`
    during factory/init); the `Factory<T>` gets
    `(profileToken, @Nullable profile)`, where a pending instance or the
    flag-off single instance gets a `null` profile and receives its regular
    `Profile` later via `onProfileInitializedAction`, if set. Before a profile
    is added, call `getForProfileToken(profileToken)` with the Activity's
    regular `ProfileToken` (no `otr_profile_id`): windows of different profiles
    get separate pending instances, moved to their profiles when native adds
    them or `getForProfile` is first called for that profile (or its OTR
    profile); one for a never-added profile lives until the map is destroyed.
    Use `getForProfile(profile)` once you have the `Profile`. With
    `AndroidMultiprofile` off, it keeps a single instance.
  - *Preferences:* `ProfileSharedPreferences.getForProfileToken(profileToken)`
    (or `getSideStoreForProfileToken(profileToken, baseFileName)` for side
    stores), passing a non-null `ProfileToken` obtained from the Activity,
    intent (`ProfileTokenUtils.getProfileToken(intent)`), or encoded token
    (`ProfileTokenUtils.parseProfileToken()`).
  - *Tokens & notifications:* `ProfileTokenUtils.parseProfileToken()` and
    `getNotificationTagFromIntent()` work pre-native (e.g. to inspect tokens or
    dismiss a notification from a cold `BroadcastReceiver`).
- **Enumerating profiles:** `ProfileAttributesStorage` covers unloaded profiles
  (`ProfileManager.getLoadedProfiles()` returns only loaded regular ones). Java
  `ProfileAttributesStorage.get()` exposes `getSummariesForAllProfiles()` (skips
  omitted), `chooseNameForNewProfile()`, primary-account lookups (skip
  signed-out/omitted), and observers.

## Non-Obvious Pitfalls

- **Startup, recreation, and Activity reuse:**
  - `AsyncInitializationActivity` gates `onStartWithNative`,
    `onResumeWithNative`, and `finishNativeInitialization` on `ProfileProvider`.
  - In `SynchronousInitializationActivity`, async profile load runs *after*
    `super.onCreate()` (including restored `Fragment`s/`DialogFragment`s),
    `onStart()`, and `onResume()`.
  - Note when `Intent`s are rewritten/replaced, preserve their token with
    `ProfileTokenUtils.copyProfileToken(from, to)`.
    Recents/process-death/config-change recreation can strip or rewrite launch
    intent extras (`IntentHandler.rewriteFromHistoryIntent`,
    `sClearIntentWhenRecreated`, Settings-in-tab recreation); do not assume
    launch extras survive.
  - `singleTop`/`singleTask`/`singleInstance`/`singleInstancePerTask` activities
    receive `onNewIntent()` — route to the profile's window, recreate, or reject
    (don't rebind a live window to a different profile).
- **Profile teardown & UAF:**
  - `ProfileManager.Observer.onProfileAdded` fires *only* for regular profiles,
    while `onProfileDestroyed` fires for *both* regular and OTR profiles.
  - Teardown runs: `onProfileWillBeDestroyed` (`shutdownStarted() == true`,
    `onProfileDestroyed` + `ProfileKeyedMap` cleanup while native `Profile*` is
    live) → OTR teardown → `KeyedService` shutdown → `onNativeDestroyed`.
  - Never call `sProfileMap.destroy()` from a per-window `destroy()`. Supply a
    cleanup action to unregister global observers and clear `ObserverList`s, and
    null-check optional services *before* `getForProfile` (factories must return
    non-null).
  - Java-owned C++ bridges holding `raw_ptr<KeyedService>` or
    `ScopedObservation` must tear down via `ProfileKeyedMap` or
    `ProfileObserver::OnProfileWillBeDestroyed`, not GC or `Activity.onDestroy`
    (see `send_tab_to_self_android_bridge.cc`).
  - Do not oneshot-read observable `Profile` suppliers; re-check active profile,
    `shutdownStarted()`, and `isFinishing()` in async callbacks.
- **Implicit contamination in "already per-profile" features:**
  - Features reading `UserPrefs` or `TrackerFactory.getTrackerForProfile()`
    still leak when they cache values in `static` fields/maps, gate on a global
    pref (e.g. first-launch timestamps) or counter (skewing UMA/Finch), or write
    cached `SharedPreferences` back into synced `UserPrefs`.
  - Scoping files does not scope `static` in-memory caches over them, nor
    startup GC tasks that purge unopened windows belonging to unloaded profiles.
  - AndroidX `Preference` widgets auto-persist their `android:key` into default
    global `SharedPreferences` unless persistence is disabled or backed by a
    `PreferenceDataStore`.
- **`ProfileTokenUtils` subtleties:**
  - `addProfileToIntent` is post-native only, requires an explicit self
    component/package already set on the `Intent` (for
    `addTrustedIntentExtras`), and sets `intent.setIdentifier(token)` so
    `PendingIntent`s don't overwrite across profiles. It asserts
    `getIdentifier() == null` — don't pre-set one or call twice; use
    `requestCode` for within-profile uniqueness.
  - `retrieveProfileFromIntent` runs its callback with **`null`** if a failure
    occurs - never fall back to `getLastUsedRegularProfile()`.
  - Encoded tokens persist in OS `PendingIntent`s and notification tags; keep
    `ProfileToken` wire-compatible. When migrating to `getNotificationTag`,
    cancel legacy untagged notifications only for
    `!profile.isOffTheRecord() && profile.isInitialProfile()`.
- **Multiple Incognito profiles exist:** Each regular `Profile` has its own
  primary OTR profile (and custom OTRs can also exist). Use
  `IncognitoTabHostUtils.doIncognitoTabsExistForProfile(otrProfile)` /
  `isIncognitoTabModelActive(otrProfile)` for profile-scoped queries.
  - `OtrProfileId` is only unique within its owning regular `Profile` (every
    regular profile shares `OtrProfileId.getPrimaryOtrProfileId()`); compare
    `Profile` instances, not `OtrProfileId` or `isOffTheRecord()`.
  - Do not conflate `isOffTheRecord()` with `isIncognitoBranded()` (Ephemeral
    CCT and enterprise isolated profiles are OTR without Incognito UI).

## Easily Missed Android Surfaces

- **Activity / window / tab lookups:**
  `ApplicationStatus.getLastTrackedFocusedActivity()` /
  `getRunningActivities()`, `MultiWindowUtils.getLastAccessedWindowId()`, and
  `TabWindowManager` iterators span all profiles (plus CCT/Incognito/PiP). Use
  `TabWindowManagerSingleton.getForProfile(profile)` for scoped queries and
  `MultiInstanceOrchestrator.focusExistingWindowOrCreateNewForProfile()` to
  switch to a regular profile's window.
- **`BackgroundTaskScheduler` / `JobScheduler`:** Static `TaskIds` map 1:1 to
  APK-global job IDs — scheduling or canceling for Profile B overwrites/cancels
  Profile A even with `PersistableBundle` extras. Prefer a single dispatcher job
  that fans out across profiles or schedules the earliest deadline from
  per-profile state.
- **`Service`s, `BroadcastReceiver`s, `ContentProvider`s:** One instance per APK
  UID, often cold/pre-native (foreground services, `DownloadManagerService`, 3P
  autofill `ContentProvider`).
- **OS, AndroidX & GMSCore APK-wide state:** Notification channels,
  `PackageManager` component toggles (watch cleanup wiping shared state),
  `AppCompatDelegate` global night mode, OS donors (AppSearch, Assist, Digital
  Wellbeing, Backup), OS Settings endpoints, and app-scoped AndroidX/GMSCore
  APIs (Cast, `GCMDriver` / `InstanceID` subtypes, CredMan/UPM/WebAuthn).
- **Identity, enterprise & consents:** `AccountManagerFacade` exposes all
  OS-user accounts and Android uses `kMirror` cookie reconciliation. Do not
  auto-delete profile dirs on OS account removal or equate a managed Chrome
  profile with an Android Work Profile. Confirm install-wide vs. per-profile
  scope for consents and ambiguous UX with product/owners.

## Flags & Testing

Land failing critical multiprofile Public Transit tests with `@DisabledTest`
referencing the feature's "Add multi-profile regression tests" bug (one is filed
per feature), and remove `@DisabledTest` when fixing the underlying issue. Only
critical behavior needs this coverage, not every small fix.

- **Feature flag** (off by default, including in tests):
  `ChromeFeatureList.sAndroidMultiprofile` /
  `ChromeFeatureList.ANDROID_MULTIPROFILE` /
  `chrome::android::kAndroidMultiprofile` (prefer
  `profiles::IsMultipleProfilesEnabled()` in C++) gates multi-profile creation,
  startup, and account filtering.
- **Test annotation:** Annotate every multiprofile Java instrumentation test
  method with `@Feature("Multi-Profile")` (or append to an existing
  `@Feature({...})`) for `-A Feature=Multi-Profile` filtering.
- **Avoid single `@Mock Profile` false confidence:**
  `ProfileManager.setLastUsedProfileForTesting()`,
  `Profile.setProfileFromWebContentsForTesting()`, and single-slot
  `FooFactory.setInstanceForTesting()` hide wrong-profile bugs, and mock
  `getOriginalProfile()` / `getBaseName()` return `null`.
- **Test types**
  - **Manual testing:** Launch with
    `--enable-features=AndroidMultiprofile --profile-directory=<name>` to start
    in (or create) a profile, and check `chrome://version` (`Profile Path`) to
    verify which profile a window is using.
  - **Preferred: Java instrumentation tests (Public Transit):** Follow
    `MultiProfileWindowTest` (`@MinAndroidSdkLevel(VERSION_CODES.S)`,
    `@Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)`,
    `ANDROID_MULTIPROFILE`, `station.getOriginalProfile()`,
    `openNewWindowInNewProfileFast(name)`,
    `BasePageStation.Builder#inNewWindow(profile)`). For
    `@Batch(Batch.PER_CLASS)`, add `MultiProfileCleanupRule` at a higher
    `@Rule(order = ...)` (or inner in a `RuleChain`) so it tears down before the
    activity rule. It assumes a `Default` start and leaves `Default` state
    intact (clean it in `@After`); deleted profiles stay in
    memory/`getLoadedProfiles()` until process exit. Beware legacy helpers
    (`SigninTestRule`, `SigninTestUtil`, `SyncTestUtil`, `BookmarkTestUtil`)
    that call `getLastUsedRegularProfile()`.
  - **Robolectric (Java unit tests):** Use two `TestProfile.createRegular(...)`
    profiles (`"Default"`, `"Profile 1"`, plus `createIncognito(testProfile)`),
    `TestProfileProvider`, `FakeProfileAttributesStorage`, and per-profile
    `UserPrefs.setPrefServiceForTesting(profile, ...)` (with
    `PrefService.createForTesting()`).
  - **C++ `unit_tests`:** Call `TestingProfileManager::SetUp()` and
    `CreateTestingProfile(...)` to test with multiple `TestingProfile`
    instances.
  - **C++ `android_browsertests`:** Enable
    `chrome::android::kAndroidMultiprofile` and use
    `profiles::testing::CreateProfileSync()` (or
    `GenerateNextProfileDirectoryPath()` / `CreateMultiProfileAsync()`).

---
name: ios/migrate-obsolete-prefs-in-profile-and-local-state-prefs
description: Migrate or clear deprecated NSUserDefaults and PrefService keys in profile_prefs.mm or local_state_prefs.mm, keeping old PrefService keys registered unsynced for one year
rubric: correctness
severity: should_fix
citations:
  - path: chrome/browser/prefs/README.md
    heading: Deleting an old pref
    quote: _Most_ deleted prefs should be left in a delete-self state for 1 year to help avoid leaving unused text in JSON files storing User Prefs.
  - path: chrome/browser/prefs/README.md
    heading: Migrating a pref
    quote: Note that this code in `browser_prefs.cc` does *not* run on iOS, so if you're migrating a pref that also is used on iOS, then the pref may also need to be migrated or cleared specifically for iOS as well. This could be by doing the migration in feature code that's called by all platforms instead of here, or by calling migration code in the appropriate place for iOS specifically, e.g. [ios/chrome/browser/shared/model/prefs/browser_prefs.mm].
  - path: ios/chrome/browser/shared/model/prefs/local_state_prefs.h
    heading: MigrateObsoleteUserDefault
    quote: Migrate/cleanup deprecated prefs from the standard NSUserDefault store.
  - path: ios/chrome/browser/shared/model/prefs/profile_prefs.h
    heading: MigrateObsoleteProfilePrefs
    quote: Migrate/cleanup deprecated prefs in the profile's pref store.
  - path: ios/chrome/browser/shared/model/prefs/deprecated_preference.h
    heading: RegisterDeprecatedPreferences
    quote: Registers all `deprecated_prefs` into `registry`.
---

**Rule.** Migrate or clear deprecated preferences in
`ios/chrome/browser/shared/model/prefs/profile_prefs.mm` or
`local_state_prefs.mm` rather than in feature code.

1. **`NSUserDefaults` keys:** Copy migrated values in
   `MigrateObsoleteProfilePrefs()` or `MigrateObsoleteLocalStatePrefs()` and
   remove the old key. Remove retired keys with no replacement via
   `MigrateObsoleteUserDefault()` in `local_state_prefs.mm`.
2. **`PrefService` keys:** Add retired or same-type renamed keys (with
   `.rename_to`) to `kDeprecatedPreferences` for one year so
   `RegisterDeprecatedPreferences()` and
   `MigrateAndClearDeprecatedPreferences()` handle them. For custom migrations,
   register the old key unsynced in `RegisterProfilePrefs()` or
   `RegisterLocalStatePrefs()` for one year, copy user-set values via
   `PrefService::GetUserPrefValue()`, and call `PrefService::ClearPref()`.

**Why.** Desktop `browser_prefs.cc` does not run on iOS. `ProfileIOS` and
`ApplicationContext` run `profile_prefs.mm` and `local_state_prefs.mm` hooks
before features read preferences, preserving user settings and removing stale
keys from disk. Keeping old keys registered unsynced lets `ClearPref()` remove
them without hitting `NOTREACHED()`. Setting `.rename_to` copies a non-default
old value only when the new pref still has its default value. For custom
migrations, `GetUserPrefValue()` copies only user-set values, not defaults or
policies. See `chrome/browser/prefs/README.md#deleting-an-old-pref` and
`chrome/browser/prefs/README.md#migrating-a-pref`.

## Examples

Bad:

```cpp
// Variant 1: Moving state from NSUserDefaults to PrefService without
// migrating the existing value or removing the legacy key.
// ios/chrome/browser/shared/model/prefs/profile_prefs.mm
void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry) {
  registry->RegisterBooleanPref(prefs::kExampleNewPref, false);
}

// Variant 2: Reading GetInteger() instead of using kDeprecatedPreferences or
// GetUserPrefValue() (copies default/policy values), or calling ClearPref()
// after dropping kExampleLegacyPref registration (hits NOTREACHED()).
void MigrateObsoleteProfilePrefs(PrefService* prefs) {
  prefs->SetInteger(prefs::kExampleRenamedPref,
                    prefs->GetInteger(kExampleLegacyPref));
  prefs->ClearPref(kExampleLegacyPref);
}

// Variant 3: Clearing a retired NSUserDefaults key ad hoc in feature code
// instead of centralizing cleanup in MigrateObsoleteUserDefault().
// ios/chrome/browser/example/coordinator/example_mediator.mm
@implementation ExampleMediator

- (void)cleanupLegacyDefaults {
  [[NSUserDefaults standardUserDefaults]
      removeObjectForKey:@"ExampleRetiredUserDefaultKey"];
}

@end
```

Good:

```cpp
// ios/chrome/browser/shared/model/prefs/profile_prefs.mm
namespace {

// Deprecated profile prefs. Year+ old items should be pruned periodically.
constexpr auto kDeprecatedPreferences = std::to_array<DeprecatedPreference>({
    // Deprecated 12/2026.
    {
        .kind = PreferenceKind::kInteger,
        .name = "ios.example.legacy",
        .rename_to = prefs::kExampleRenamedPref,
    },
    {
        .kind = PreferenceKind::kBoolean,
        .name = "ios.example.retired",
    },
});

}  // namespace

void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry) {
  registry->RegisterBooleanPref(prefs::kExampleNewPref, false);
  registry->RegisterIntegerPref(prefs::kExampleRenamedPref, 0);
  RegisterDeprecatedPreferences(registry, kDeprecatedPreferences);
}

void MigrateObsoleteProfilePrefs(PrefService* prefs) {
  // Variant 1 (Added 12/2026): Migrate NSUserDefaults state to PrefService
  // and remove the legacy key.
  NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
  if ([defaults objectForKey:@"ExampleLegacyUserDefaultKey"]) {
    if (!prefs->GetUserPrefValue(prefs::kExampleNewPref)) {
      prefs->SetBoolean(
          prefs::kExampleNewPref,
          [defaults boolForKey:@"ExampleLegacyUserDefaultKey"]);
    }
    [defaults removeObjectForKey:@"ExampleLegacyUserDefaultKey"];
  }

  // Variant 2: RegisterDeprecatedPreferences() and
  // MigrateAndClearDeprecatedPreferences() register, rename, and clear
  // kDeprecatedPreferences entries (for custom migrations, copy via
  // GetUserPrefValue() and call ClearPref()).
  MigrateAndClearDeprecatedPreferences(prefs, kDeprecatedPreferences);
}

// Variant 3: Remove retired NSUserDefaults keys in
// ios/chrome/browser/shared/model/prefs/local_state_prefs.mm.
void MigrateObsoleteUserDefault() {
  NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];

  // Added 12/2026.
  [defaults removeObjectForKey:@"ExampleRetiredUserDefaultKey"];
}
```

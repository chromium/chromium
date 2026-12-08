// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_MODEL_PREFS_DEPRECATED_PREFERENCE_H_
#define IOS_CHROME_BROWSER_SHARED_MODEL_PREFS_DEPRECATED_PREFERENCE_H_

#include <string_view>

#include "base/containers/span.h"

class PrefRegistrySimple;
class PrefService;

// Preference types.
enum class PreferenceKind {
  kBoolean,
  kInteger,
  kDouble,
  kString,
  kFilePath,
  kLanguageTag,
  kList,
  kDict,
  kInt64,
  kUint64,
  kTime,
  kTimeDelta,
};

// Represents a deprecated preference.
struct DeprecatedPreference {
  PreferenceKind kind;
  std::string_view name;
  std::string_view rename_to;
};

// Registers all `deprecated_prefs` into `registry`.
void RegisterDeprecatedPreferences(
    PrefRegistrySimple* registry,
    base::span<const DeprecatedPreference> deprecated_prefs);

// Migrates and clear all `deprecated_prefs` from `service`.
void MigrateAndClearDeprecatedPreferences(
    PrefService* service,
    base::span<const DeprecatedPreference> deprecated_prefs);

#endif  // IOS_CHROME_BROWSER_SHARED_MODEL_PREFS_DEPRECATED_PREFERENCE_H_

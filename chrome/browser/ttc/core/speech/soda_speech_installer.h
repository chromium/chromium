// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_SPEECH_SODA_SPEECH_INSTALLER_H_
#define CHROME_BROWSER_TTC_CORE_SPEECH_SODA_SPEECH_INSTALLER_H_

#include <string>
#include <string_view>

#include "chrome/services/speech/buildflags/buildflags.h"
#include "components/soda/constants.h"

#if !BUILDFLAG(ENABLE_SPEECH_SERVICE)
#error "Requires ENABLE_SPEECH_SERVICE."
#endif

class Profile;

namespace ttc {

// Resolves the BCP-47 language tag to use for TTC on-device SODA speech
// recognition and pre-caching. Uses the profile's explicit Live Caption
// language if set; otherwise falls back to the default Live Caption language
// for the application UI locale without mutating the profile preference.
std::string GetTtcRecognitionLanguage(Profile& profile);

// Returns whether any TTC feature that relies on on-device SODA speech
// recognition is enabled.
bool IsTtcOnDeviceSpeechEnabled();

// Returns whether TTC should pre-cache SODA and the language pack for
// `language` given the currently enabled TTC speech features.
bool ShouldPrecacheSodaForLanguage(std::string_view language);

// Returns whether the SODA binary and the language pack needed for `language`
// are currently installed.
bool IsTtcSodaReadyForLanguage(std::string_view language);

// Returns whether a SODA install error for `error_language` prevents TTC
// on-device recognition for `target_language` from starting.
bool IsRelevantSodaInstallErrorForTtc(std::string_view target_language,
                                      speech::LanguageCode error_language);

// Pre-caches the SODA binary and required language pack(s) for
// `target_language` (or `GetTtcRecognitionLanguage(profile)`) if enabled and
// supported on this device. Already-installed language packs have their 30-day
// uninstallation timers refreshed. Returns true if SODA for that language is
// already installed or an install was initiated, or false if the
// feature/language is unsupported, disabled in SODA, or no SODA installer is
// available.
bool PrecacheSodaForTtc(Profile& profile);
bool PrecacheSodaForTtc(std::string_view target_language);

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_SPEECH_SODA_SPEECH_INSTALLER_H_

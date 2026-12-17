// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SPEECH_ON_DEVICE_SPEECH_RECOGNITION_UTIL_H_
#define CHROME_BROWSER_SPEECH_ON_DEVICE_SPEECH_RECOGNITION_UTIL_H_

#include <string>
#include <string_view>

#include "base/functional/callback_forward.h"
#include "media/mojo/mojom/speech_recognizer.mojom.h"

class PrefService;

namespace content {
class BrowserContext;
}  // namespace content

namespace speech {

// Returns the primary language tag from `language::prefs::kAcceptLanguages`,
// falling back to "en-US" if empty.
std::string GetOnDeviceSpeechRecognitionLanguage(const PrefService& prefs);

// Returns whether on-device speech recognition is supported for `language` and
// `quality` based on feature flags and supported language configuration (or
// SODA support for `kCommand`). Does not check whether Optimization Guide model
// assets are downloaded or eligible on this device.
bool IsOnDeviceSpeechRecognitionSupportedForLanguage(
    std::string_view language,
    media::mojom::SpeechRecognitionQuality quality);

// Returns the on-device speech recognition availability status for a given
// language code (i.e. "en-US"). Speech recognition considered available if the
// Speech On-Device API is supported and the language pack for the corresponding
// language is installed. This utility function must be run in the browser
// process.
media::mojom::AvailabilityStatus GetOnDeviceSpeechRecognitionAvailabilityStatus(
    content::BrowserContext* context,
    std::string_view language,
    media::mojom::SpeechRecognitionQuality quality);

// Asynchronously returns the on-device speech recognition availability status
// for a given language code (i.e. "en-US") and quality. Similar to
// `GetOnDeviceSpeechRecognitionAvailabilityStatus` but async.
void GetOnDeviceSpeechRecognitionAvailabilityStatusAsync(
    content::BrowserContext* context,
    std::string_view language,
    media::mojom::SpeechRecognitionQuality quality,
    base::OnceCallback<void(media::mojom::AvailabilityStatus)> callback);

}  // namespace speech

#endif  // CHROME_BROWSER_SPEECH_ON_DEVICE_SPEECH_RECOGNITION_UTIL_H_

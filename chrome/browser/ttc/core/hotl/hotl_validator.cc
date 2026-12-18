// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/hotl/hotl_validator.h"

#include <stddef.h>
#include <stdint.h>

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/char_iterator.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/hotl/hotl_speech_recognizer.h"
#include "chrome/browser/ttc/core/hotl/hotl_transcript_matcher.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/ttc/app/public/conversation.h"
#include "third_party/icu/source/common/unicode/uchar.h"

namespace ttc {

namespace {

constexpr size_t kMaxTranscriptBytes = 512;

// Replaces Unicode control characters (Cc) with spaces, strips format
// characters (Cf, such as bidi overrides and zero-width characters) and
// invalid code points, collapses whitespace, and bounds UTF-8 byte length
// across the speech-service IPC boundary.
std::string SanitizeTranscript(std::u16string_view transcript) {
  std::u16string cleaned;
  cleaned.reserve(transcript.size());
  for (base::i18n::UTF16CharIterator iter(transcript); !iter.end();
       iter.Advance()) {
    const UChar32 cp = iter.get();
    if (!base::IsValidCodepoint(cp)) {
      continue;
    }
    const int8_t category = u_charType(cp);
    if (category == U_CONTROL_CHAR) {
      cleaned.push_back(u' ');
      continue;
    }
    if (category == U_FORMAT_CHAR) {
      continue;
    }
    base::WriteUnicodeCharacter(cp, &cleaned);
  }
  const std::string utf8 = base::UTF16ToUTF8(base::CollapseWhitespace(
      cleaned, /*trim_sequences_with_line_breaks=*/true));
  return std::string(base::TrimWhitespaceASCII(
      base::TruncateUTF8ToByteSize(utf8, kMaxTranscriptBytes),
      base::TRIM_TRAILING));
}

std::string_view MatchResultToString(HotlMatchResult result) {
  switch (result) {
    case HotlMatchResult::kYes:
      return "yes";
    case HotlMatchResult::kNo:
      return "no";
    case HotlMatchResult::kAmbiguous:
      return "ambiguous";
    case HotlMatchResult::kIgnored:
      return "ignored";
  }
}

}  // namespace

// static
std::string_view HotlValidator::ToString(Result result) {
  switch (result) {
    case Result::kApproved:
      return "approved";
    case Result::kDenied:
      return "denied";
    case Result::kAmbiguous:
      return "ambiguous";
    case Result::kTimedOut:
      return "timeout";
  }
}

// static
std::string_view HotlValidator::ToString(Source source) {
  switch (source) {
    case Source::kButton:
      return "button";
    case Source::kSpeech:
      return "speech";
    case Source::kTimeout:
      return "timeout";
  }
}

HotlValidator::RecognizerOptions::RecognizerOptions(
    Conversation& conversation,
    std::unique_ptr<HotlSpeechRecognizer> recognizer,
    std::string locale)
    : conversation(conversation),
      recognizer(std::move(recognizer)),
      locale(std::move(locale)) {}

HotlValidator::RecognizerOptions::RecognizerOptions(RecognizerOptions&&) =
    default;
HotlValidator::RecognizerOptions& HotlValidator::RecognizerOptions::operator=(
    RecognizerOptions&&) = default;
HotlValidator::RecognizerOptions::~RecognizerOptions() = default;

HotlValidator::HotlValidator(
    SessionJournal& journal,
    ResultCallback callback,
    std::optional<RecognizerOptions> recognizer_options)
    : journal_(journal), callback_(std::move(callback)) {
  CHECK(callback_);
  const base::TimeDelta timeout = kHotlConfirmationTimeout.Get();
  journal_event_ = journal_->BeginAsyncEvent(
      "TtcHotlConfirmation", actor::JournalDetailsBuilder()
                                 .Add("timeout_ms", timeout.InMilliseconds())
                                 .Build());
  CHECK(journal_event_);
  timeout_.Start(
      FROM_HERE, timeout,
      base::BindOnce(&HotlValidator::OnTimeout, base::Unretained(this)));
  if (recognizer_options.has_value()) {
    CHECK(recognizer_options->recognizer);
    CHECK(!recognizer_options->locale.empty());
    conversation_ = &recognizer_options->conversation.get();
    StartSpeech(std::move(recognizer_options->recognizer),
                recognizer_options->locale);
  }
}

HotlValidator::~HotlValidator() {
  StopSpeech();
  if (journal_event_) {
    journal_event_->EndEntry(
        actor::JournalDetailsBuilder().Add("outcome", "cancelled").Build());
  }
}

void HotlValidator::Answer(bool approved) {
  CHECK(callback_);
  Resolve(approved ? Result::kApproved : Result::kDenied, Source::kButton);
}

void HotlValidator::StopListening() {
  CHECK(callback_);
  StopSpeech();
  timeout_.Stop();
}

void HotlValidator::StartSpeech(
    std::unique_ptr<HotlSpeechRecognizer> recognizer,
    std::string_view locale) {
  recognizer_ = std::move(recognizer);
  journal_->Log("TtcHotlSpeechStarted",
                actor::JournalDetailsBuilder().Add("locale", locale).Build());
  // `recognizer_` drops its callbacks when it stops or is destroyed.
  recognizer_->Start(
      locale,
      base::BindRepeating(&HotlValidator::OnTranscript, base::Unretained(this)),
      base::BindOnce(&HotlValidator::OnSpeechError, base::Unretained(this)));
  // StopSpeech() clears the sink before `this` is destroyed.
  conversation_->SetHotlAudioSink(base::BindRepeating(
      &HotlValidator::OnCapturedAudio, base::Unretained(this)));
}

void HotlValidator::StopSpeech() {
  ambiguous_debounce_timer_.Stop();
  pending_ambiguous_transcript_.clear();
  if (!recognizer_) {
    return;
  }
  conversation_->SetHotlAudioSink(base::NullCallback());
  conversation_ = nullptr;
  recognizer_.reset();
}

void HotlValidator::OnCapturedAudio(base::span<const int16_t> pcm_data,
                                    const media::AudioParameters& params) {
  recognizer_->PushAudioChunk(pcm_data, params);
}

void HotlValidator::OnTranscript(std::u16string_view transcript,
                                 bool is_final) {
  const bool include_raw_transcript =
      base::FeatureList::IsEnabled(kTtcDebugTools);
  if (!is_final) {
    // Partial hypotheses can still change before SODA finalizes the utterance,
    // so never resolve the confirmation from them. Only record raw text when
    // debug tools are enabled so ambient speech is not logged by default.
    actor::JournalDetailsBuilder details;
    if (include_raw_transcript) {
      details.Add("transcript", base::UTF16ToUTF8(transcript));
    }
    journal_->Log("TtcHotlTranscriptPartial", std::move(details).Build());
    if (ambiguous_debounce_timer_.IsRunning() &&
        !SanitizeTranscript(transcript).empty()) {
      ambiguous_debounce_timer_.Reset();
    }
    return;
  }

  const HotlMatchResult result = MatchHotlTranscript(transcript);
  // Keep raw text out of `TtcHotlTranscriptMatched` unless debug tools are
  // enabled so local-only HOTL speech (such as approvals) is not journaled by
  // default. Spoken denials and ambiguous utterances are returned in
  // `Outcome::transcript` and forwarded in the tool response (which is
  // journaled like other `ToolResponse` frames).
  actor::JournalDetailsBuilder details;
  details.Add("result", MatchResultToString(result));
  if (include_raw_transcript) {
    details.Add("transcript", base::UTF16ToUTF8(transcript));
  }
  journal_->Log("TtcHotlTranscriptMatched", std::move(details).Build());
  switch (result) {
    case HotlMatchResult::kYes:
      Resolve(Result::kApproved, Source::kSpeech);
      return;
    case HotlMatchResult::kNo: {
      std::string sanitized = SanitizeTranscript(transcript);
      Resolve(Result::kDenied, Source::kSpeech,
              sanitized.empty()
                  ? std::nullopt
                  : std::optional<std::string>(std::move(sanitized)));
      return;
    }
    case HotlMatchResult::kIgnored:
      return;
    case HotlMatchResult::kAmbiguous: {
      std::string sanitized = SanitizeTranscript(transcript);
      if (sanitized.empty()) {
        return;
      }
      AppendAmbiguousTranscript(sanitized);
      const base::TimeDelta debounce = kHotlAmbiguousSpeechDebounce.Get();
      if (!debounce.is_positive()) {
        std::string combined = std::move(pending_ambiguous_transcript_);
        pending_ambiguous_transcript_.clear();
        Resolve(Result::kAmbiguous, Source::kSpeech, std::move(combined));
        return;
      }
      // Wait briefly before aborting so hesitation fillers (e.g. "Um... yes")
      // and pause-split corrections (e.g. "Actually... click the second one")
      // can finish before handing control back to the model.
      ambiguous_debounce_timer_.Start(
          FROM_HERE, debounce,
          base::BindOnce(&HotlValidator::OnAmbiguousDebounceTimeout,
                         base::Unretained(this)));
      return;
    }
  }
}

void HotlValidator::AppendAmbiguousTranscript(std::string_view segment) {
  if (pending_ambiguous_transcript_.empty()) {
    pending_ambiguous_transcript_ = std::string(segment);
    return;
  }
  if (pending_ambiguous_transcript_.size() >= kMaxTranscriptBytes) {
    return;
  }
  pending_ambiguous_transcript_.push_back(' ');
  pending_ambiguous_transcript_.append(segment);
  pending_ambiguous_transcript_ = std::string(base::TrimWhitespaceASCII(
      base::TruncateUTF8ToByteSize(pending_ambiguous_transcript_,
                                   kMaxTranscriptBytes),
      base::TRIM_TRAILING));
}

void HotlValidator::OnAmbiguousDebounceTimeout() {
  CHECK(!pending_ambiguous_transcript_.empty());
  std::string transcript = std::move(pending_ambiguous_transcript_);
  pending_ambiguous_transcript_.clear();
  Resolve(Result::kAmbiguous, Source::kSpeech, std::move(transcript));
}

void HotlValidator::OnSpeechError() {
  journal_->Log("TtcHotlSpeechUnavailable", {});
  // Buttons and the timeout still resolve the confirmation.
  StopSpeech();
}

void HotlValidator::OnTimeout() {
  if (!pending_ambiguous_transcript_.empty()) {
    std::string transcript = std::move(pending_ambiguous_transcript_);
    pending_ambiguous_transcript_.clear();
    Resolve(Result::kAmbiguous, Source::kSpeech, std::move(transcript));
    return;
  }
  Resolve(Result::kTimedOut, Source::kTimeout);
}

void HotlValidator::Resolve(Result result,
                            Source source,
                            std::optional<std::string> transcript) {
  CHECK(callback_);
  DCHECK(!transcript.has_value() || !transcript->empty());
  DCHECK(result != Result::kAmbiguous || transcript.has_value());
  StopSpeech();
  timeout_.Stop();
  journal_event_->EndEntry(actor::JournalDetailsBuilder()
                               .Add("outcome", ToString(result))
                               .Add("source", ToString(source))
                               .Build());
  journal_event_.reset();
  ResultCallback callback = std::move(callback_);
  // Run the callback last because it may destroy `this`.
  std::move(callback).Run(
      Outcome{.result = result, .transcript = std::move(transcript)});
}

}  // namespace ttc

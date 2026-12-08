// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/accessibility/live_caption/live_caption_speech_recognition_host.h"

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/legacy_language_tag_helpers.h"
#include "base/memory/self_deleting.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "chrome/browser/accessibility/caption_bubble_context_browser.h"
#include "chrome/browser/accessibility/live_caption/live_caption_controller_factory.h"
#include "chrome/browser/accessibility/live_caption/live_translate_controller_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "components/live_caption/features.h"
#include "components/live_caption/greedy_text_stabilizer.h"
#include "components/live_caption/live_caption_controller.h"
#include "components/live_caption/live_translate_controller.h"
#include "components/live_caption/pref_names.h"
#include "components/live_caption/translation_util.h"
#include "components/live_caption/views/caption_bubble_model.h"
#include "components/prefs/pref_service.h"
#include "components/soda/soda_installer.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "media/base/media_switches.h"
#include "media/mojo/mojom/speech_recognition_result.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "third_party/icu/source/common/unicode/brkiter.h"
#include "third_party/icu/source/common/unicode/unistr.h"
#include "third_party/icu/source/common/unicode/uscript.h"
#include "third_party/re2/src/re2/re2.h"
#include "ui/base/l10n/l10n_util.h"

namespace {
static constexpr int kMinTokenFrequency = 1;
static constexpr int kWaitKValue = 1;

// The number of consecutive highly confident language identification events
// required to trigger an automatic download of the missing language pack.
static constexpr int kLangIdEventCountThresholdForDownload = 3;

// The number of consecutive highly confident language identification events
// required to extend the uninstallation of the language pack.
static constexpr int kLangIdEventCountThresholdForUninstallationExtension = 10;

std::string RemoveLastKWords(const std::string& input) {
  int words_to_remove = kWaitKValue;

  if (words_to_remove == 0) {
    return input;
  }

  size_t length = input.length();
  size_t last_space_pos = 0;

  while (words_to_remove > 0 && length > 0) {
    length--;
    if (std::isspace(input[length])) {
      words_to_remove--;
      last_space_pos = length;
    }
  }

  if (words_to_remove == 0) {
    return input.substr(0, last_space_pos);
  } else {
    return std::string();
  }
}

// Returns a boolean indicating whether the language is both enabled and not
// already installed.
bool IsLanguageInstallable(std::string_view language_code) {
  for (const auto& language : g_browser_process->local_state()->GetList(
           prefs::kSodaRegisteredLanguagePacks)) {
    if (language.GetString() == language_code) {
      return false;
    }
  }

  return std::ranges::contains(
      speech::SodaInstaller::GetInstance()->GetLiveCaptionEnabledLanguages(),
      language_code);
}

// Returns whether `string_to_translate` should be dispatched immediately
// without debouncing (i.e. on final results, empty text, or when ending with
// punctuation, ignoring trailing whitespace).
bool ShouldDispatchImmediately(const std::string& string_to_translate,
                               bool is_final) {
  if (is_final || string_to_translate.empty()) {
    return true;
  }

  std::string_view trimmed =
      base::TrimWhitespaceASCII(string_to_translate, base::TRIM_TRAILING);
  static constexpr auto kPunctuationMarks = std::to_array<std::string_view>(
      {".", ",", "?", "!", ";", ":", "。", "，", "、", "？", "！", "；", "："});
  for (std::string_view p : kPunctuationMarks) {
    if (trimmed.ends_with(p)) {
      return true;
    }
  }

  return false;
}

}  // namespace

namespace captions {

// static
void LiveCaptionSpeechRecognitionHost::Create(
    content::RenderFrameHost* frame_host,
    mojo::PendingReceiver<media::mojom::SpeechRecognitionRecognizerClient>
        receiver) {
  CHECK(frame_host);
  // The object is bound to the lifetime of |host| and the mojo
  // connection. See DocumentService for details.
  base::MakeSelfDeleting<LiveCaptionSpeechRecognitionHost>(*frame_host,
                                                           std::move(receiver));
}

LiveCaptionSpeechRecognitionHost::LiveCaptionSpeechRecognitionHost(
    content::RenderFrameHost& frame_host,
    mojo::PendingReceiver<media::mojom::SpeechRecognitionRecognizerClient>
        receiver,
    base::SelfDeletingPassKey key)
    : DocumentService<media::mojom::SpeechRecognitionRecognizerClient>(
          frame_host,
          std::move(receiver),
          key) {
  content::WebContents* web_contents = GetWebContents();
  if (!web_contents)
    return;
  Observe(web_contents);
  prefs_ = Profile::FromBrowserContext(GetWebContents()->GetBrowserContext())
               ->GetPrefs();
  context_ = CaptionBubbleContextBrowser::Create(web_contents);

  source_language_ = prefs_->GetString(prefs::kLiveCaptionLanguageCode);

  if (base::FeatureList::IsEnabled(
          media::kLiveCaptionUseGreedyTextStabilizer)) {
    greedy_text_stabilizer_ =
        std::make_unique<captions::GreedyTextStabilizer>(kMinTokenFrequency);
  }
}

LiveCaptionSpeechRecognitionHost::~LiveCaptionSpeechRecognitionHost() {
  LiveCaptionController* live_caption_controller = GetLiveCaptionController();
  if (live_caption_controller)
    live_caption_controller->OnAudioStreamEnd(&render_frame_host(),
                                              context_.get());
  if (media::IsLiveTranslateEnabled() && characters_translated_ > 0) {
    base::UmaHistogramCounts10M(
        "Accessibility.LiveTranslate.CharactersTranslated",
        characters_translated_);

    if (base::FeatureList::IsEnabled(media::kLiveCaptionLogFlickerRate)) {
      // Log the average number of characters omitted from the translation by
      // the text stabilization policy per partial recognition result.
      double lag_rate =
          (partial_result_count_ > 0)
              ? translation_characters_erased_ / partial_result_count_
              : 0;
      LOG(WARNING) << "Live caption average lag rate:" << lag_rate
                   << ". (not a warning)";
    }
  }
}

void LiveCaptionSpeechRecognitionHost::DispatchTranslation(
    const media::SpeechRecognitionResult& result,
    DispatchBehavior dispatch_behavior) {
  CHECK(!is_translating_);

  if (!IsLiveTranslateActive()) {
    translation_cache_.Clear();
    DispatchTranscription(result);
    return;
  }

  if (!GetLiveCaptionController()) {
    return;
  }

  LiveTranslateController* live_translate_controller =
      GetLiveTranslateController();
  if (!live_translate_controller) {
    return;
  }

  const base::i18n::LanguageTag target_language =
      prefs_->GetLanguageTag(prefs::kLiveTranslateTargetLanguageCode);
  auto [string_to_translate, cached_translation] =
      translation_cache_.FindCachedTranslationOrRemaining(
          result.transcription, source_language_,
          std::string(target_language.tag_string()));

  if (dispatch_behavior != DispatchBehavior::kFlush &&
      base::FeatureList::IsEnabled(live_caption::kLiveTranslateTimeGating) &&
      !ShouldDispatchImmediately(string_to_translate, result.is_final)) {
    base::TimeDelta debounce_duration =
        live_caption::kLiveTranslateDebounceDuration.Get();
    base::TimeDelta max_duration =
        live_caption::kLiveTranslateMaxDuration.Get();
    base::TimeTicks now = base::TimeTicks::Now();

    if (!translation_gate_timer_.IsRunning()) {
      batch_start_time_ = now;
    }

    base::TimeDelta elapsed = now - batch_start_time_;
    if (elapsed < max_duration) {
      base::TimeDelta delay =
          std::min(debounce_duration, max_duration - elapsed);
      gated_partial_result_ = result;
      translation_gate_timer_.Start(
          FROM_HERE, delay,
          base::BindOnce(
              &LiveCaptionSpeechRecognitionHost::FlushGatedTranslation,
              weak_factory_.GetWeakPtr()));
      return;
    }
  }

  StopTranslationGate();

  if (!string_to_translate.empty()) {
    characters_translated_ += string_to_translate.size();
    is_translating_ = true;
    live_translate_controller->GetTranslation(
        string_to_translate, source_language_,
        std::string(target_language.tag_string()),
        base::BindOnce(
            &LiveCaptionSpeechRecognitionHost::OnTranslationCallback,
            weak_factory_.GetWeakPtr(), std::move(cached_translation),
            string_to_translate, source_language_,
            std::string(target_language.tag_string()), result.is_final));
    return;
  }
  // The entire transcription was cached, dispatch the transcription.
  DispatchTranscription(
      media::SpeechRecognitionResult(cached_translation, result.is_final));
  if (result.is_final) {
    translation_cache_.Clear();
  }
}

void LiveCaptionSpeechRecognitionHost::OnSpeechRecognitionRecognitionEvent(
    const media::SpeechRecognitionResult& result,
    OnSpeechRecognitionRecognitionEventCallback reply) {
  if (stop_transcriptions_ || !GetLiveCaptionController()) {
    std::move(reply).Run(false);
    return;
  }

  // TODO(crbug.com/413823334): Forward `result.timing_information` even we are
  // live-translating a video.
  if (IsLiveTranslateActive()) {
    if (is_translating_) {
      // Translation in progress. Replace partial result with the latest or
      // queue if final.
      if (!pending_speech_results_.empty() &&
          !pending_speech_results_.back().is_final) {
        pending_speech_results_.back() = result;
      } else {
        pending_speech_results_.push_back(result);
      }
      std::move(reply).Run(!stop_transcriptions_);
      return;
    }

    DispatchTranslation(result, DispatchBehavior::kDefault);
    std::move(reply).Run(!stop_transcriptions_);
    return;
  }

  StopTranslationGate();

  std::move(reply).Run(DispatchTranscription(result));
}

void LiveCaptionSpeechRecognitionHost::OnLanguageIdentificationEvent(
    media::mojom::LanguageIdentificationEventPtr event) {
  LiveCaptionController* live_caption_controller = GetLiveCaptionController();
  if (!live_caption_controller)
    return;

  if (event->asr_switch_result ==
      media::mojom::AsrSwitchResult::kSwitchSucceeded) {
    source_language_ = event->language;
    language_auto_switched_ = true;
    if (!IsLiveTranslateActive()) {
      StopTranslationGate();
    }
  }

  if (auto_detected_language_ != event->language) {
    language_identification_event_count_ = 0;
    auto_detected_language_ = event->language;
  }

  if (event->confidence_level ==
      media::mojom::ConfidenceLevel::kHighlyConfident) {
    language_identification_event_count_++;
  } else {
    language_identification_event_count_ = 0;
  }

  std::optional<speech::SodaLanguagePackComponentConfig> language_config =
      speech::GetLanguageComponentConfigMatchingLanguageSubtag(event->language);
  if (language_config.has_value()) {
    if (language_identification_event_count_ ==
            kLangIdEventCountThresholdForUninstallationExtension &&
        language_auto_switched_) {
      speech::SodaInstaller::GetInstance()->SetUninstallTimer(
          g_browser_process->local_state(),
          language_config.value().language_name);
    }

    if (base::FeatureList::IsEnabled(
            media::kLiveCaptionAutomaticLanguageDownload) &&
        language_identification_event_count_ ==
            kLangIdEventCountThresholdForDownload) {
      if (IsLanguageInstallable(language_config.value().language_name)) {
        // InstallLanguage will only install languages that are not already
        // installed.
        speech::SodaInstaller::GetInstance()->InstallLanguage(
            language_config.value().language_name,
            g_browser_process->local_state());
      }
    }
  }

  live_caption_controller->OnLanguageIdentificationEvent(
      &render_frame_host(), context_.get(), std::move(event));
}

void LiveCaptionSpeechRecognitionHost::OnSpeechRecognitionError() {
  weak_factory_.InvalidateWeakPtrs();
  is_translating_ = false;
  pending_speech_results_.clear();
  StopTranslationGate();
  LiveCaptionController* live_caption_controller = GetLiveCaptionController();
  if (live_caption_controller)
    live_caption_controller->OnError(
        context_.get(), CaptionBubbleErrorType::kGeneric,
        base::RepeatingClosure(),
        base::BindRepeating(
            [](CaptionBubbleErrorType error_type, bool checked) {}));
}

void LiveCaptionSpeechRecognitionHost::OnSpeechRecognitionStopped() {
  weak_factory_.InvalidateWeakPtrs();
  is_translating_ = false;
  pending_speech_results_.clear();
  StopTranslationGate();
  LiveCaptionController* live_caption_controller = GetLiveCaptionController();
  if (live_caption_controller) {
    live_caption_controller->OnAudioStreamEnd(&render_frame_host(),
                                              context_.get());
  }
}

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_CHROMEOS)
void LiveCaptionSpeechRecognitionHost::MediaEffectivelyFullscreenChanged(
    bool is_fullscreen) {
  LiveCaptionController* live_caption_controller = GetLiveCaptionController();
  if (live_caption_controller)
    live_caption_controller->OnToggleFullscreen(context_.get());
}
#endif

void LiveCaptionSpeechRecognitionHost::OnTranslationCallback(
    const std::string& cached_translation,
    const std::string& original_transcription,
    const std::string& source_language,
    const std::string& target_language,
    bool is_final,
    const captions::TranslateEvent& result) {
  is_translating_ = false;

  if (result.has_value()) {
    std::string formatted_result = result.value();
    // Don't cache the translation if the source language is an ideographic
    // language but the target language is not to avoid translate
    // sentence by sentence because the Cloud Translation API does not properly
    // translate ideographic punctuation marks.
    if (!IsIdeographicLocale(source_language) ||
        IsIdeographicLocale(target_language)) {
      if (is_final) {
        translation_cache_.Clear();
      } else {
        translation_cache_.InsertIntoCache(original_transcription,
                                           result.value(), source_language,
                                           target_language);
      }
    }

    auto text = base::StrCat({cached_translation, formatted_result});

    if (IsLiveTranslateActive()) {
      DispatchTranscription(media::SpeechRecognitionResult(text, is_final));
    }
  }

  while (!is_translating_ && !pending_speech_results_.empty() &&
         !stop_transcriptions_) {
    media::SpeechRecognitionResult next_result =
        std::move(pending_speech_results_.front());
    pending_speech_results_.pop_front();
    DispatchTranslation(next_result, DispatchBehavior::kFlush);
  }

  if (stop_transcriptions_) {
    pending_speech_results_.clear();
  }
}

content::WebContents* LiveCaptionSpeechRecognitionHost::GetWebContents() {
  return content::WebContents::FromRenderFrameHost(&render_frame_host());
}

LiveCaptionController*
LiveCaptionSpeechRecognitionHost::GetLiveCaptionController() {
  content::WebContents* web_contents = GetWebContents();
  if (!web_contents)
    return nullptr;
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  if (!profile)
    return nullptr;
  return LiveCaptionControllerFactory::GetForProfile(profile);
}

LiveTranslateController*
LiveCaptionSpeechRecognitionHost::GetLiveTranslateController() {
  content::WebContents* web_contents = GetWebContents();
  if (!web_contents) {
    return nullptr;
  }
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  if (!profile) {
    return nullptr;
  }
  return LiveTranslateControllerFactory::GetForProfile(profile);
}

std::string LiveCaptionSpeechRecognitionHost::GetTextForDispatch(
    const std::string& input_text,
    bool is_final) {
  std::string text = input_text;
  if (base::FeatureList::IsEnabled(media::kLiveCaptionUseWaitK) && !is_final) {
    text = RemoveLastKWords(text);
  }

  if (base::FeatureList::IsEnabled(
          media::kLiveCaptionUseGreedyTextStabilizer)) {
    text = greedy_text_stabilizer_->UpdateText(text, is_final);
  }

  if (media::IsLiveTranslateEnabled()) {
    translation_characters_erased_ += input_text.length() - text.length();
    partial_result_count_++;
  }

  return text;
}

void LiveCaptionSpeechRecognitionHost::FlushGatedTranslation() {
  if (!gated_partial_result_.has_value()) {
    return;
  }
  media::SpeechRecognitionResult to_dispatch =
      std::move(*gated_partial_result_);
  StopTranslationGate();

  DispatchTranslation(to_dispatch, DispatchBehavior::kFlush);
}

bool LiveCaptionSpeechRecognitionHost::DispatchTranscription(
    const media::SpeechRecognitionResult& result) {
  LiveCaptionController* live_caption_controller = GetLiveCaptionController();
  if (!live_caption_controller) {
    return false;
  }
  bool success = live_caption_controller->DispatchTranscription(
      &render_frame_host(), context_.get(),
      media::SpeechRecognitionResult(
          GetTextForDispatch(result.transcription, result.is_final),
          result.is_final, result.timing_information));
  stop_transcriptions_ = !success;
  return success;
}

void LiveCaptionSpeechRecognitionHost::StopTranslationGate() {
  translation_gate_timer_.Stop();
  gated_partial_result_.reset();
}

bool LiveCaptionSpeechRecognitionHost::IsLiveTranslateActive() const {
  return media::IsLiveTranslateEnabled() &&
         prefs_->GetBoolean(prefs::kLiveTranslateEnabled) &&
         prefs_->GetLanguageTag(prefs::kLiveTranslateTargetLanguageCode)
                 .language_subtag() !=
             base::i18n::GetLanguageSubtagUsingLanguageTag(source_language_);
}

}  // namespace captions

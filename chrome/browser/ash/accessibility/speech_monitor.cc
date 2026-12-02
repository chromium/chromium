// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/accessibility/speech_monitor.h"

#include <algorithm>
#include <cstdint>
#include <string_view>

#include "ash/constants/ash_extension_constants.h"
#include "base/auto_reset.h"
#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/strings/pattern.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "base/time/time.h"
#include "chrome/browser/extensions/api/braille_display_private/stub_braille_controller.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/tts_controller.h"
#include "content/public/browser/tts_utterance.h"
#include "content/public/test/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {
namespace test {
namespace {

using ::extensions::api::braille_display_private::BrailleController;
using ::extensions::api::braille_display_private::BrailleObserver;
using ::extensions::api::braille_display_private::DisplayState;
using ::extensions::api::braille_display_private::KeyEvent;

constexpr base::TimeDelta kPrintExpectationDelay = base::Seconds(3);

bool IsValidCellHex(std::string_view hex) {
  if (hex.empty() || hex.size() % 2 != 0) {
    return false;
  }
  return std::ranges::all_of(hex, [](unsigned char ch) {
    return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
  });
}

std::string CellsToHex(const std::vector<uint8_t>& cells) {
  return base::ToLowerASCII(base::HexEncode(cells));
}

std::string HexToUnicodeBraille(std::string_view hex) {
  std::vector<uint8_t> bytes;
  std::string out;
  if (!base::HexStringToBytes(hex, &bytes)) {
    return out;
  }
  for (uint8_t byte : bytes) {
    base::WriteUnicodeCharacter(0x2800 + byte, &out);
  }
  return out;
}

bool ContainsCellAlignedHex(std::string_view haystack,
                            std::string_view needle) {
  if (needle.empty()) {
    return false;
  }
  size_t pos = haystack.find(needle);
  while (pos != std::string_view::npos) {
    if (pos % 2 == 0) {
      return true;
    }
    pos = haystack.find(needle, pos + 1);
  }
  return false;
}

std::string FormatBrailleSegments(
    const std::vector<SpeechMonitor::BrailleSegment>& segments) {
  std::vector<std::string> parts;
  parts.reserve(segments.size());
  for (const auto& segment : segments) {
    CHECK(!segment.label.empty()) << "BrailleSegment label must not be empty";
    CHECK(IsValidCellHex(segment.hex)) << "Invalid braille hex in segment '"
                                       << segment.label << "': " << segment.hex;
    parts.push_back("\"" + segment.label + "\"=" + segment.hex);
  }
  return base::JoinString(parts, " ");
}

}  // namespace

SpeechMonitor::Expectation::Expectation(const std::string& text)
    : text_(text) {}
SpeechMonitor::Expectation::~Expectation() = default;
SpeechMonitor::Expectation::Expectation(const Expectation&) = default;

base::circular_deque<SpeechMonitorUtterance>::const_iterator
SpeechMonitor::Expectation::Matches(
    const base::circular_deque<SpeechMonitorUtterance>& queue) const {
  std::vector<std::string> all_text;
  for (auto it = queue.begin(); it != queue.end(); it++) {
    if (std::ranges::contains(disallowed_text_, it->text)) {
      break;
    }

    all_text.push_back(it->text);
    std::string joined_all_text = base::JoinString(all_text, " ");
    bool text_match = as_pattern_
                          ? (base::MatchPattern(it->text, text_) ||
                             base::MatchPattern(joined_all_text, "*" + text_))
                          : (it->text == text_ ||
                             joined_all_text.find(text_) != std::string::npos);
    if (!text_match) {
      continue;
    }

    bool locale_match = !locale_ || it->lang == locale_;
    if (!locale_match) {
      continue;
    }

    return it;
  }
  return queue.end();
}

std::string SpeechMonitor::Expectation::ToString() const {
  std::string ret = "\"" + text_ + "\"";
  std::string options = OptionsToString();
  if (!options.empty()) {
    ret += " {" + options + "}";
  }
  return ret;
}

std::string SpeechMonitor::Expectation::OptionsToString() const {
  std::vector<std::string> option_str;
  if (as_pattern_) {
    option_str.push_back("pattern: true");
  }
  if (locale_) {
    option_str.push_back("locale: " + locale_.value());
  }
  if (disallowed_text_.size() > 0) {
    option_str.push_back("disallowed: [" +
                         base::JoinString(disallowed_text_, ", ") + "]");
  }
  return base::JoinString(option_str, ", ");
}

SpeechMonitor::SpeechMonitor() {
  weak_this_ = weak_factory_.GetWeakPtr();
  content::TtsController::SkipAddNetworkChangeObserverForTests(true);
  content::TtsController::GetInstance()->SetTtsPlatform(this);
  BrailleController::SetInstanceForTesting(this);  // IN-TEST
}

SpeechMonitor::~SpeechMonitor() {
  BrailleController::SetInstanceForTesting(nullptr);  // IN-TEST
  content::TtsController::GetInstance()->SetTtsPlatform(
      content::TtsPlatform::GetInstance());
  if (!replay_queue_.empty() || !replayed_queue_.empty()) {
    CHECK(replay_called_) << "Expectation was made, but Replay() not called.";
  }
}

bool SpeechMonitor::PlatformImplSupported() {
  return true;
}

bool SpeechMonitor::PlatformImplInitialized() {
  return true;
}

void SpeechMonitor::Speak(int utterance_id,
                          const std::string& utterance,
                          const std::string& lang,
                          const content::VoiceData& voice,
                          const content::UtteranceContinuousParameters& params,
                          base::OnceCallback<void(bool)> on_speak_finished) {
  CHECK(!utterance.empty())
      << "If you're deliberately speaking the "
         "empty string in a test, that's probably not the correct way to "
         "achieve stopping speech. If it is unintended, it indicates a deeper "
         "underlying issue.";
  text_params_[utterance] = params;
  content::TtsController::GetInstance()->OnTtsEvent(
      utterance_id, content::TTS_EVENT_START, 0,
      static_cast<int>(utterance.size()), std::string());

  utterance_ = utterance;
  utterance_id_ = utterance_id;
  on_speak_finished_ = std::move(on_speak_finished);
  if (!send_word_events_and_wait_to_finish_) {
    // finish immediately.
    FinishSpeech();
    return;
  }

  std::size_t space = utterance.find(" ");
  while (space != std::string::npos) {
    // Send word events. This supports some Select-to-Speak tests.
    std::size_t next_space = utterance.find(" ", space + 1);
    int length =
        (next_space == std::string::npos ? utterance.size() : next_space) -
        space;
    content::TtsController::GetInstance()->OnTtsEvent(
        utterance_id, content::TTS_EVENT_WORD, space, length, std::string());
    base::RunLoop().RunUntilIdle();
    space = next_space;
  }
}

void SpeechMonitor::FinishSpeech() {
  CHECK(utterance_id_ != -1)
      << "Cannot FinishSpeech as Speak has not yet been called.";
  content::TtsController::GetInstance()->OnTtsEvent(
      utterance_id_, content::TTS_EVENT_END,
      static_cast<int>(utterance_.size()), 0, std::string());
  std::move(on_speak_finished_).Run(true);
  utterance_ = "";
  utterance_id_ = -1;
  on_speak_finished_.Reset();

  time_of_last_utterance_ = base::TimeTicks::Now();
}

bool SpeechMonitor::StopSpeaking() {
  ++stop_count_;
  return true;
}

bool SpeechMonitor::IsSpeaking() {
  return false;
}

void SpeechMonitor::GetVoices(std::vector<content::VoiceData>* out_voices) {
  out_voices->push_back(content::VoiceData());
  content::VoiceData& voice = out_voices->back();
  voice.native = true;
  voice.name = "SpeechMonitor";
  voice.engine_id = extension_misc::kGoogleSpeechSynthesisExtensionId;
  voice.events.insert(content::TTS_EVENT_END);
}

void SpeechMonitor::WillSpeakUtteranceWithVoice(
    content::TtsUtterance* utterance,
    const content::VoiceData& voice_data) {
  if (!utterance_queue_.empty() &&
      utterance_queue_.back().text == utterance->GetText() &&
      !std::ranges::contains(repeated_speech_, utterance->GetText())) {
    repeated_speech_.push_back(utterance->GetText());
  }

  utterance_queue_.emplace_back(utterance->GetText(), utterance->GetLang());
  delay_for_last_utterance_ = base::TimeTicks::Now() - time_of_last_utterance_;
  MaybeContinueReplay();
}

void SpeechMonitor::LoadBuiltInTtsEngine(
    content::BrowserContext* browser_context) {}

std::string SpeechMonitor::GetError() {
  return error_;
}

void SpeechMonitor::ClearError() {
  error_ = std::string();
}

void SpeechMonitor::SetError(const std::string& error) {
  error_ = error;
}

void SpeechMonitor::Shutdown() {}

void SpeechMonitor::FinalizeVoiceOrdering(
    std::vector<content::VoiceData>& voices) {}

void SpeechMonitor::RefreshVoices() {}

void SpeechMonitor::SetBrailleDisplayConnected(bool available,
                                               unsigned int cols,
                                               unsigned int rows,
                                               unsigned int cell_size) {
  {
    base::AutoLock lock(braille_lock_);
    braille_available_ = available;
    braille_cols_ = available ? cols : 0;
    braille_rows_ = available ? rows : 0;
    braille_cell_size_ = available ? cell_size : 0;
  }
  BrailleController::NotifyDisplayStateChangedForTesting(  // IN-TEST
      *GetDisplayState());
}

void SpeechMonitor::SendBrailleKeyEvent(const KeyEvent& event) {
  BrailleController::NotifyKeyEventForTesting(event);  // IN-TEST
}

void SpeechMonitor::ClearBrailleWrites() {
  braille_queue_.clear();
  last_matched_braille_.reset();
}

std::unique_ptr<DisplayState> SpeechMonitor::GetDisplayState() {
  auto state = std::make_unique<DisplayState>();
  base::AutoLock lock(braille_lock_);
  state->available = braille_available_;
  if (braille_available_) {
    state->text_column_count = braille_cols_;
    state->text_row_count = braille_rows_;
    state->cell_size = braille_cell_size_;
  }
  return state;
}

void SpeechMonitor::WriteDots(const std::vector<uint8_t>& cells,
                              unsigned int cols,
                              unsigned int rows) {
  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE, base::BindOnce(&SpeechMonitor::OnBrailleWriteOnUI, weak_this_,
                                cells, cols, rows));
}

void SpeechMonitor::AddObserver(BrailleObserver* observer) {
  extensions::api::braille_display_private::StubBrailleController::GetInstance()
      ->AddObserver(observer);
}

void SpeechMonitor::RemoveObserver(BrailleObserver* observer) {
  extensions::api::braille_display_private::StubBrailleController::GetInstance()
      ->RemoveObserver(observer);
}

void SpeechMonitor::OnBrailleWriteOnUI(std::vector<uint8_t> cells,
                                       unsigned int cols,
                                       unsigned int rows) {
  braille_queue_.push_back({CellsToHex(cells), cols, rows});
  time_of_last_utterance_ = base::TimeTicks::Now();
  MaybeContinueReplay();
}

void SpeechMonitor::ExpectSpeech(const Expectation& expectation,
                                 const base::Location& location) {
  CHECK(!replay_loop_runner_.get());
  replay_queue_.push_back(
      {[this, expectation]() {
         auto itr = expectation.Matches(utterance_queue_);
         if (itr != utterance_queue_.end()) {
           // Erase all utterances that came before the
           // match as well as the match itself.
           utterance_queue_.erase(utterance_queue_.begin(), itr + 1);
           return true;
         }
         return false;
       },
       "ExpectSpeech(" + expectation.ToString() + ") " + location.ToString()});
}

void SpeechMonitor::ExpectSpeech(const std::string& text,
                                 const base::Location& location) {
  ExpectSpeech(Expectation(text), location);
}

void SpeechMonitor::ExpectSpeechPattern(const std::string& pattern,
                                        const base::Location& location) {
  ExpectSpeech(Expectation(pattern).AsPattern(), location);
}

void SpeechMonitor::ExpectNextSpeechIsNot(const std::string& text,
                                          const base::Location& location) {
  CHECK(!replay_loop_runner_.get());
  replay_queue_.push_back(
      {[this, text]() {
         if (utterance_queue_.empty()) {
           return false;
         }

         return text != utterance_queue_.front().text;
       },
       "ExpectNextSpeechIsNot(\"" + text + "\") " + location.ToString()});
}

void SpeechMonitor::ExpectNextSpeechIsNotPattern(
    const std::string& pattern,
    const base::Location& location) {
  CHECK(!replay_loop_runner_.get());
  replay_queue_.push_back({[this, pattern]() {
                             if (utterance_queue_.empty()) {
                               return false;
                             }

                             return !base::MatchPattern(
                                 utterance_queue_.front().text, pattern);
                           },
                           "ExpectNextSpeechIsNotPattern(\"" + pattern +
                               "\") " + location.ToString()});
}

void SpeechMonitor::ExpectHadNoRepeatedSpeech(const base::Location& location) {
  CHECK(!replay_loop_runner_.get());
  replay_queue_.push_back(
      {[this]() { return repeated_speech_.empty(); },
       "ExpectHadNoRepeatedSpeech() " + location.ToString()});
}

void SpeechMonitor::Call(std::function<void()> func,
                         const base::Location& location) {
  CHECK(!replay_loop_runner_.get());
  replay_queue_.push_back({[func]() {
                             func();
                             return true;
                           },
                           "Call() " + location.ToString()});
}

void SpeechMonitor::WaitForBraille(std::vector<BrailleSegment> segments,
                                   const base::Location& location) {
  CHECK(!replay_loop_runner_.get());
  CHECK(!segments.empty());

  std::string description = FormatBrailleSegments(segments);
  std::string expected_hex;
  for (const BrailleSegment& segment : segments) {
    expected_hex += segment.hex;
  }

  replay_queue_.push_back(
      {[this, expected_hex]() {
         auto itr = std::ranges::find_if(
             braille_queue_,
             [&expected_hex](const SpeechMonitorBrailleWrite& write) {
               return ContainsCellAlignedHex(write.hex, expected_hex);
             });
         if (itr != braille_queue_.end()) {
           last_matched_braille_ = *itr;
           braille_queue_.erase(braille_queue_.begin(), itr + 1);
           return true;
         }
         return false;
       },
       "WaitForBraille(" + description + ") " + location.ToString()});
}

void SpeechMonitor::ExpectLastBrailleExcludes(
    std::vector<BrailleSegment> forbidden_segments,
    const base::Location& location) {
  CHECK(!replay_loop_runner_.get());
  CHECK(!forbidden_segments.empty());

  std::string description = FormatBrailleSegments(forbidden_segments);
  replay_queue_.push_back(
      {[this, forbidden = std::move(forbidden_segments), location]() {
         const SpeechMonitorBrailleWrite* target =
             last_matched_braille_.has_value()
                 ? &*last_matched_braille_
                 : (braille_queue_.empty() ? nullptr : &braille_queue_.back());
         if (!target) {
           ADD_FAILURE_AT(location.file_name(), location.line_number())
               << "Expected a recorded braille write before checking "
                  "exclusions.";
           return true;
         }
         for (const BrailleSegment& segment : forbidden) {
           if (ContainsCellAlignedHex(target->hex, segment.hex)) {
             ADD_FAILURE_AT(location.file_name(), location.line_number())
                 << "Unexpected braille segment '" << segment.label << "' ("
                 << segment.hex << " / " << HexToUnicodeBraille(segment.hex)
                 << ") in write: " << target->hex << " ("
                 << HexToUnicodeBraille(target->hex) << ")";
             return true;
           }
         }
         return true;
       },
       "ExpectLastBrailleExcludes(" + description + ") " +
           location.ToString()});
}

void SpeechMonitor::Replay() {
  replay_called_ = true;
  MaybeContinueReplay();
}

void SpeechMonitor::MaybeContinueReplay() {
  // This method can be called prior to Replay() being called, or re-entrantly
  // if a replay step pumps a nested message loop (e.g. WaitForBraille RunJS).
  if (!replay_called_ || in_continue_replay_step_) {
    return;
  }

  {
    base::AutoReset<bool> step_guard(&in_continue_replay_step_, true);
    auto it = replay_queue_.begin();
    while (it != replay_queue_.end()) {
      ReplayArgs current = *it;
      it = replay_queue_.erase(it);
      if (current.first()) {
        // Careful here; the above callback may have triggered more speech
        // which appended to |utterance_queue_| for the next iteration.
        if (replay_queue_.empty()) {
          break;
        }

        replayed_queue_.push_back(current.second);
        it = replay_queue_.begin();
      } else {
        replay_queue_.insert(replay_queue_.begin(), current);
        it = replay_queue_.begin();
        break;
      }
    }
  }

  if (!replay_queue_.empty()) {
    content::GetUIThreadTaskRunner({})->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&SpeechMonitor::MaybePrintExpectations,
                       weak_factory_.GetWeakPtr()),
        kPrintExpectationDelay);

    if (!replay_loop_runner_.get()) {
      replay_loop_runner_ = new content::MessageLoopRunner();
      replay_loop_runner_->Run();
    }
  } else if (replay_queue_.empty() && replay_loop_runner_.get()) {
    replay_loop_runner_->Quit();
  }
}

void SpeechMonitor::MaybePrintExpectations() {
  if ((base::TimeTicks::Now() - time_of_last_utterance_) <
          kPrintExpectationDelay ||
      replay_queue_.empty()) {
    return;
  }

  if (last_replay_queue_size_ == replay_queue_.size()) {
    return;
  }

  last_replay_queue_size_ = replay_queue_.size();
  std::vector<std::string> replay_queue_descriptions;
  for (const auto& pair : replay_queue_) {
    replay_queue_descriptions.push_back(pair.second);
  }

  std::vector<std::string> utterance_queue_descriptions;
  for (const auto& item : utterance_queue_) {
    utterance_queue_descriptions.push_back("\"" + item.text + "\"");
  }

  std::stringstream output;
  output << "Still waiting for expectation(s).\n";
  if (!replay_queue_descriptions.empty()) {
    output << "Unsatisfied expectations...\n"
           << base::JoinString(replay_queue_descriptions, "\n");
  }
  if (!utterance_queue_descriptions.empty()) {
    output << "\n\npending speech utterances...\n"
           << base::JoinString(utterance_queue_descriptions, "\n");
  }
  if (!braille_queue_.empty()) {
    std::vector<std::string> braille_descriptions;
    for (const auto& write : braille_queue_) {
      braille_descriptions.push_back(write.hex + " (" +
                                     HexToUnicodeBraille(write.hex) + ")");
    }
    output << "\n\npending braille writes...\n"
           << base::JoinString(braille_descriptions, "\n");
  }
  if (!replayed_queue_.empty()) {
    output << "\n\nSatisfied expectations...\n"
           << base::JoinString(replayed_queue_, "\n");
  }
  if (!repeated_speech_.empty()) {
    output << "\n\nRepeated speech...\n"
           << base::JoinString(repeated_speech_, "\n");
  }

  LOG(ERROR) << output.str();
}

std::optional<content::UtteranceContinuousParameters>
SpeechMonitor::GetParamsForPreviouslySpokenTextPattern(
    const std::string& pattern) {
  for (const auto& [text, params] : text_params_) {
    if (base::MatchPattern(text, pattern)) {
      return params;
    }
  }
  return std::nullopt;
}

}  // namespace test
}  // namespace ash

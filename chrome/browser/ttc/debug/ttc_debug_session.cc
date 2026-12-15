// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/debug/ttc_debug_session.h"

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <utility>
#include <variant>

#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/time/tick_clock.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/ttc/app/public/session_journal.h"

namespace ttc {

namespace {

using Stream = TtcSessionAudioRecorder::Stream;

// U+2026, marks truncated text.
constexpr std::string_view kEllipsis = "\xE2\x80\xA6";

float Rms(base::span<const int16_t> pcm) {
  if (pcm.empty()) {
    return 0;
  }
  double sum = 0;
  for (int16_t sample : pcm) {
    const double v = sample / 32768.0;
    sum += v * v;
  }
  return static_cast<float>(std::sqrt(sum / pcm.size()));
}

bool Within(const std::optional<double>& t,
            double now,
            base::TimeDelta window) {
  return t && now - *t <= window.InMillisecondsF();
}

std::string FormatAge(const std::optional<double>& t, double now) {
  if (!t) {
    return "never";
  }
  return base::StringPrintf("%.1f s ago", (now - *t) / 1000.0);
}

std::string NoResponseKey(int turn_index) {
  return base::StrCat({"no_response:", base::NumberToString(turn_index)});
}

}  // namespace

TtcDebugSession::Snapshot::Snapshot() = default;
TtcDebugSession::Snapshot::Snapshot(const Snapshot&) = default;
TtcDebugSession::Snapshot& TtcDebugSession::Snapshot::operator=(
    const Snapshot&) = default;
TtcDebugSession::Snapshot::~Snapshot() = default;

TtcDebugSession::Update::Update() = default;
TtcDebugSession::Update::Update(const Update&) = default;
TtcDebugSession::Update& TtcDebugSession::Update::operator=(const Update&) =
    default;
TtcDebugSession::Update::~Update() = default;

TtcDebugSession::TtcDebugSession(SessionJournal* journal,
                                 size_t audio_cap_bytes,
                                 const base::TickClock* clock)
    : journal_(journal),
      clock_(clock),
      start_time_(clock->NowTicks()),
      watchdog_(clock),
      detector_timer_(clock),
      recorder_(audio_cap_bytes),
      flush_timer_(clock) {
  AddEvent(EventKind::kSessionStarted);
  LogToJournal("TtcDebugSessionStarted", "");
  MaybeStartDetectorTimer();
}

TtcDebugSession::~TtcDebugSession() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

// static
std::string TtcDebugSession::Truncate(std::string_view text,
                                      size_t max_length) {
  if (text.size() <= max_length) {
    return std::string(text);
  }
  return base::StrCat(
      {base::TruncateUTF8ToByteSize(text, max_length - kEllipsis.size()),
       kEllipsis});
}

// static
void TtcDebugSession::TruncateInPlace(std::string& text, size_t max_length) {
  if (text.size() > max_length) {
    text = Truncate(text, max_length);
  }
}

bool TtcDebugSession::TextBudget::Take(size_t bytes) {
  if (bytes > capacity_ - used_) {
    return false;
  }
  used_ += bytes;
  return true;
}

void TtcDebugSession::TextBudget::Release(size_t bytes) {
  CHECK_LE(bytes, used_);
  used_ -= bytes;
}

// static
std::string_view TtcDebugSession::StageName(Stage stage) {
  switch (stage) {
    case Stage::kMic:
      return "Mic";
    case Stage::kEncode:
      return "Encode";
    case Stage::kSend:
      return "Send";
    case Stage::kServer:
      return "Server";
    case Stage::kReceive:
      return "Receive";
    case Stage::kSpeaker:
      return "Speaker";
  }
}

// static
std::string_view TtcDebugSession::HealthName(Health health) {
  switch (health) {
    case Health::kIdle:
      return "idle";
    case Health::kOk:
      return "ok";
    case Health::kWarning:
      return "warning";
    case Health::kError:
      return "error";
  }
}

// static
std::string_view TtcDebugSession::EventKindName(EventKind kind) {
  switch (kind) {
    case EventKind::kMicLevel:
      return "mic_level";
    case EventKind::kChunkSent:
      return "chunk_sent";
    case EventKind::kFrameDropped:
      return "frame_dropped";
    case EventKind::kServerFrame:
      return "server_frame";
    case EventKind::kOutputLevel:
      return "output_level";
    case EventKind::kPlayback:
      return "playback";
    case EventKind::kSpeechStart:
      return "speech_start";
    case EventKind::kSpeechEnd:
      return "speech_end";
    case EventKind::kTranscriptIn:
      return "transcript_in";
    case EventKind::kTranscriptOut:
      return "transcript_out";
    case EventKind::kTurnComplete:
      return "turn_complete";
    case EventKind::kInterrupted:
      return "interrupted";
    case EventKind::kNoResponseSuspected:
      return "no_response_suspected";
    case EventKind::kTransport:
      return "transport";
    case EventKind::kCaptureMuted:
      return "capture_muted";
    case EventKind::kError:
      return "error";
    case EventKind::kSessionWarning:
      return "session_warning";
    case EventKind::kSessionStarted:
      return "session_started";
    case EventKind::kAudioCapReached:
      return "audio_cap_reached";
    case EventKind::kItemsTruncated:
      return "items_truncated";
    case EventKind::kSessionEnded:
      return "session_ended";
    case EventKind::kToolStart:
      return "tool_start";
    case EventKind::kToolEnd:
      return "tool_end";
    case EventKind::kIssue:
      return "issue";
    case EventKind::kActor:
      return "actor";
    case EventKind::kServerJournal:
      return "server_journal";
    case EventKind::kContextSent:
      return "context_sent";
  }
}

// static
bool TtcDebugSession::IsFrequentEvent(EventKind kind) {
  return kind == EventKind::kMicLevel || kind == EventKind::kOutputLevel ||
         kind == EventKind::kChunkSent || kind == EventKind::kPlayback;
}

// static
std::string_view TtcDebugSession::TurnStatusName(TurnStatus status) {
  switch (status) {
    case TurnStatus::kOpen:
      return "open";
    case TurnStatus::kOk:
      return "ok";
    case TurnStatus::kNoAudio:
      return "no_audio";
    case TurnStatus::kInterrupted:
      return "interrupted";
    case TurnStatus::kNoResponse:
      return "no_response";
  }
}

void TtcDebugSession::End() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ended_) {
    return;
  }
  Turn* turn = OpenTurn();
  CloseOpenTurn(turn && turn->first_audio_ms ? TurnStatus::kOk
                                             : TurnStatus::kNoAudio);
  // Tool calls cut off by the end of the session would otherwise look like
  // they're still running.
  for (ToolCall& tool_call : tool_calls_) {
    const bool in_flight = tool_call.status == ToolStatus::kPending ||
                           tool_call.status == ToolStatus::kRunning;
    const bool checking = tool_call.effect == ToolEffect::kChecking;
    if (in_flight) {
      tool_call.status = ToolStatus::kInterrupted;
    }
    if (checking) {
      tool_call.effect = ToolEffect::kNotChecked;
      SetToolCallText(tool_call, tool_call.effect_detail,
                      "The session ended before the effect was seen.");
    }
    if (in_flight || checking) {
      MarkToolCallChanged(tool_call);
    }
  }
  // Last, so that it stays the last event: closing the turn and the tool calls
  // can add events, e.g. when the effect note spends a text budget.
  AddEvent(EventKind::kSessionEnded);
  ended_ = true;
  ended_ms_ = NowMs();
  watchdog_.Stop();
  detector_timer_.Stop();
  journal_ = nullptr;
  Flush();
}

base::TimeDelta TtcDebugSession::Elapsed() const {
  return clock_->NowTicks() - start_time_;
}

double TtcDebugSession::NowMs() const {
  return Elapsed().InMillisecondsF();
}

void TtcDebugSession::AddEvent(EventKind kind, float value, std::string label) {
  if (ended_) {
    return;
  }
  const bool frequent = IsFrequentEvent(kind);
  const size_t count =
      frequent ? frequent_events_ : events_.size() - frequent_events_;
  // The end of the session is always recorded.
  if (kind != EventKind::kSessionEnded &&
      (count >= (frequent ? kMaxFrequentEvents : kMaxOtherEvents) ||
       event_label_bytes_ >= kMaxEventLabelBytes)) {
    (frequent ? frequent_events_truncated_ : events_truncated_) = true;
    return;
  }
  if (frequent) {
    ++frequent_events_;
  }
  TruncateInPlace(label);
  event_label_bytes_ += label.size();
  events_.push_back({NowMs(), kind, value, std::move(label)});
  MaybeStartFlushTimer();
}

void TtcDebugSession::LogToJournal(std::string_view name, std::string detail) {
  if (!journal_) {
    return;
  }
  actor::JournalDetailsBuilder builder;
  if (!detail.empty()) {
    builder.Add("detail", detail);
  }
  journal_->Log(name, std::move(builder).Build());
}

TtcDebugSession::Turn* TtcDebugSession::OpenTurn() {
  if (turns_.empty() || turns_.back().status != TurnStatus::kOpen) {
    return nullptr;
  }
  return &turns_.back();
}

TtcDebugSession::Turn* TtcDebugSession::EnsureOpenTurn(double speech_end_ms) {
  if (Turn* turn = OpenTurn()) {
    return turn;
  }
  if (turns_.size() >= kMaxTurns) {
    if (!dropping_turn_) {
      dropping_turn_ = true;
      DropItem("turns");
    }
    return nullptr;
  }
  Turn turn;
  turn.index = static_cast<int>(turns_.size()) + 1;
  turn.speech_end_ms = speech_end_ms;
  if (speaking_ || last_speech_end_ms_) {
    turn.speech_start_ms = speech_start_ms_;
  }
  turns_.push_back(std::move(turn));
  MarkTurnChanged(turns_.back());
  return &turns_.back();
}

void TtcDebugSession::CloseOpenTurn(TurnStatus status) {
  // A turn dropped because of kMaxTurns ends here too.
  dropping_turn_ = false;
  Turn* turn = OpenTurn();
  if (!turn) {
    return;
  }
  turn->status = status;
  MarkTurnChanged(*turn);
  LogToJournal(
      "TtcDebugTurn",
      base::StringPrintf(
          "turn=%d status=%s transcript=%s audio=%s", turn->index,
          std::string(TurnStatusName(status)).c_str(),
          turn->first_transcript_ms
              ? base::NumberToString(*turn->first_transcript_ms -
                                     turn->speech_end_ms)
                    .c_str()
              : "none",
          turn->first_audio_ms ? base::NumberToString(*turn->first_audio_ms -
                                                      turn->speech_end_ms)
                                     .c_str()
                               : "none"));
}

void TtcDebugSession::AppendTranscript(Turn& turn,
                                       std::string& transcript,
                                       std::string_view text) {
  if (turn.text_dropped) {
    return;
  }
  // The transcript stays within kMaxTranscriptLength, with an ellipsis once
  // that is reached. The budget is checked before the transcript grows, so
  // text that doesn't fit allocates nothing.
  const size_t limit = kMaxTranscriptLength - kEllipsis.size();
  if (transcript.size() >= limit) {
    return;
  }
  const bool fits_turn = text.size() <= limit - transcript.size();
  const std::string_view piece =
      fits_turn ? text
                : base::TruncateUTF8ToByteSize(text, limit - transcript.size());
  const size_t added = piece.size() + (fits_turn ? 0 : kEllipsis.size());
  if (!transcript_text_.Take(added)) {
    turn.text_dropped = true;
    DropItem("transcripts");
    return;
  }
  transcript.append(piece);
  if (!fits_turn) {
    transcript.append(kEllipsis);
  }
}

void TtcDebugSession::MarkTurnChanged(const Turn& turn) {
  // Observers fetch the full state when they start observing.
  if (observers_.empty()) {
    return;
  }
  changed_turns_.insert(turn.index);
  MaybeStartFlushTimer();
}

void TtcDebugSession::DropItem(std::string_view what) {
  ++dropped_items_;
  if (!items_truncated_reported_) {
    items_truncated_reported_ = true;
    AddEvent(EventKind::kItemsTruncated, 0,
             base::StrCat({"limit reached, dropping new ", what}));
  }
  MaybeStartFlushTimer();
}

void TtcDebugSession::OnServerActivity() {
  watchdog_.Stop();
  if (no_response_suspected_) {
    // A late reply. Unless the user has spoken again since, it belongs to the
    // turn the watchdog gave up on, so reopen that turn instead of starting a
    // new one.
    no_response_suspected_ = false;
    no_response_detail_.clear();
    ResolveIssue(NoResponseKey(no_response_turn_));
    if (!turns_.empty() && turns_.back().index == no_response_turn_ &&
        turns_.back().status == TurnStatus::kNoResponse) {
      turns_.back().status = TurnStatus::kOpen;
      MarkTurnChanged(turns_.back());
    }
    no_response_turn_ = 0;
  }
  // The model reacted to the last tool response.
  if (awaiting_follow_up_) {
    ToolCall& tool_call = tool_calls_[*awaiting_follow_up_ - 1];
    tool_call.model_followed_up = true;
    MarkToolCallChanged(tool_call);
    ResolveIssue(ToolIssueKey("model_silent_after_tool", tool_call.id));
    awaiting_follow_up_.reset();
  }
}

void TtcDebugSession::ArmWatchdog() {
  watchdog_.Start(FROM_HERE, kNoResponseTimeout,
                  base::BindOnce(&TtcDebugSession::OnWatchdogFired,
                                 base::Unretained(this)));
}

void TtcDebugSession::OnWatchdogFired() {
  if (ended_) {
    return;
  }
  const double now = NowMs();
  Turn* turn = OpenTurn();
  no_response_turn_ = turn ? turn->index : 0;
  no_response_suspected_ = true;
  no_response_detail_ = base::StringPrintf(
      "Speech ended %.1f s ago with no reply. Chunks sent: %" PRId64
      ". Transport %s. Last server frame: %s.",
      last_speech_end_ms_ ? (now - *last_speech_end_ms_) / 1000.0 : 0.0,
      chunks_sent_, transport_connected_ ? "connected" : "disconnected",
      FormatAge(last_server_frame_ms_, now).c_str());
  AddEvent(EventKind::kNoResponseSuspected, 0, no_response_detail_);
  LogToJournal("TtcNoResponseSuspected", no_response_detail_);
  RaiseIssue(
      NoResponseKey(no_response_turn_),
      {.severity = IssueSeverity::kError,
       .category = IssueCategory::kModel,
       .title = "No response after speech",
       .detail = base::StringPrintf(
           "You stopped speaking and nothing came back from the server "
           "within %lld s: no transcript, audio, tool call or turn "
           "completion.",
           static_cast<long long>(kNoResponseTimeout.InSeconds())),
       .evidence = {
           {"chunks_sent", base::NumberToString(chunks_sent_)},
           {"transport", transport_connected_ ? "connected" : "disconnected"},
           {"last_server_frame", FormatAge(last_server_frame_ms_, now)}}});
  CloseOpenTurn(TurnStatus::kNoResponse);
}

void TtcDebugSession::OnCaptureFormat(const CaptureFormat& format) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ended_) {
    return;
  }
  capture_format_ = format;
  MaybeStartFlushTimer();
}

void TtcDebugSession::OnCaptureMuted(bool muted) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ended_) {
    return;
  }
  capture_muted_ = muted;
  AddEvent(EventKind::kCaptureMuted, muted ? 1.0f : 0.0f);
}

void TtcDebugSession::OnMicLevel(float rms) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ended_) {
    return;
  }
  const double now = NowMs();
  last_mic_level_ms_ = now;
  last_mic_level_ = rms;
  consecutive_silent_chunks_ =
      rms < kDigitalSilenceLevel ? consecutive_silent_chunks_ + 1 : 0;
  AddEvent(EventKind::kMicLevel, rms);

  if (!speaking_) {
    speech_on_run_ = rms >= kSpeechOnLevel ? speech_on_run_ + 1 : 0;
    if (speech_on_run_ >= kSpeechOnChunks) {
      speaking_ = true;
      speech_off_run_ = 0;
      // The run started kSpeechOnChunks chunks ago.
      speech_start_ms_ =
          now - (kSpeechOnChunks - 1) * kChunkDuration.InMillisecondsF();
      AddEvent(EventKind::kSpeechStart);
      watchdog_.Stop();
    }
    return;
  }

  speech_off_run_ = rms < kSpeechOffLevel ? speech_off_run_ + 1 : 0;
  if (speech_off_run_ >= kSpeechOffChunks) {
    speaking_ = false;
    speech_on_run_ = 0;
    const double speech_end =
        now - (kSpeechOffChunks - 1) * kChunkDuration.InMillisecondsF();
    last_speech_end_ms_ = speech_end;
    AddEvent(EventKind::kSpeechEnd);
    Turn* turn = EnsureOpenTurn(speech_end);
    if (turn && !turn->first_transcript_ms && !turn->first_audio_ms) {
      // Re-anchor a turn that has seen no server activity yet to the latest
      // speech, e.g. if the user spoke twice.
      turn->speech_start_ms = speech_start_ms_;
      turn->speech_end_ms = speech_end;
      MarkTurnChanged(*turn);
    }
    ArmWatchdog();
  }
}

void TtcDebugSession::OnOutputVolume(bool muted, std::optional<float> level) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ended_) {
    return;
  }
  output_muted_ = muted;
  output_level_ = level;
}

void TtcDebugSession::OnClientFrame(const ClientFrame& frame) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ended_) {
    return;
  }
  // The other frames aren't recorded yet.
  if (const auto* audio = std::get_if<AudioInput>(&frame)) {
    const base::TimeDelta now = Elapsed();
    ++chunks_sent_;
    bytes_sent_ += audio->pcm.size() * sizeof(int16_t);
    last_chunk_sent_ms_ = now.InMillisecondsF();
    AddEvent(EventKind::kChunkSent, static_cast<float>(audio->pcm.size()));
    recorder_.Append(Stream::kInput, now, audio->pcm);
    MaybeReportCapReached();
  } else if (const auto* status = std::get_if<PlaybackStatus>(&frame)) {
    if (status->playback_progress.is_positive()) {
      const double now = NowMs();
      ++audio_chunks_played_;
      last_playback_ms_ = now;
      AddEvent(EventKind::kPlayback,
               static_cast<float>(status->playback_progress.InMillisecondsF()));
      // Playback lags behind the server, so the turn may have closed already.
      if (!turns_.empty()) {
        Turn& turn = turns_.back();
        if (turn.first_audio_ms && !turn.first_playback_ms) {
          turn.first_playback_ms = now;
          MarkTurnChanged(turn);
        }
      }
    }
  } else if (const auto* context = std::get_if<ContextUpdate>(&frame)) {
    HandleContextUpdate(*context);
  } else if (const auto* response = std::get_if<ToolCallResponse>(&frame)) {
    // Client frames are only reported once they are sent.
    OnToolResponseSent(response->call_id, /*sent=*/true,
                       response->response_json);
  }
}

void TtcDebugSession::MaybeReportCapReached() {
  if (recorder_.cap_reached() && !cap_reported_) {
    cap_reported_ = true;
    AddEvent(EventKind::kAudioCapReached);
    LogToJournal("TtcDebugAudioCapReached", "");
  }
}

void TtcDebugSession::OnFrameDropped() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ended_) {
    return;
  }
  ++frames_dropped_;
  last_frame_dropped_ms_ = NowMs();
  AddEvent(EventKind::kFrameDropped);
  RaiseIssue(
      "frames_dropped",
      {.severity = IssueSeverity::kError,
       .category = IssueCategory::kTransport,
       .title = "Frames dropped: no session",
       .detail = "The client tried to send to the server without a "
                 "streaming session, so the data was lost.",
       .evidence = {{"total_dropped", base::NumberToString(frames_dropped_)}}});
}

void TtcDebugSession::OnTransportStateChanged(bool connected) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ended_) {
    return;
  }
  transport_connected_ = connected;
  ever_connected_ |= connected;
  AddEvent(EventKind::kTransport, connected ? 1.0f : 0.0f,
           connected ? "connected" : "disconnected");
  if (connected) {
    ResolveIssue("transport_lost");
  }
}

void TtcDebugSession::OnServerFrame(const ServerFrame& frame) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ended_) {
    return;
  }
  ++server_frames_;
  last_server_frame_ms_ = NowMs();
  std::visit([this](const auto& typed_frame) { HandleFrame(typed_frame); },
             frame);
}

void TtcDebugSession::AddServerFrameEvent(std::string_view kind,
                                          std::string_view detail) {
  AddEvent(
      EventKind::kServerFrame, 0,
      detail.empty() ? std::string(kind) : base::StrCat({kind, ":", detail}));
}

void TtcDebugSession::HandleFrame(const SessionStatus& status) {
  AddServerFrameEvent("session_status", status.state);
  server_session_id_ = Truncate(status.server_session_id);
  if (status.state.empty() || status.state == "STATE_CONNECTED" ||
      status.state == "STATE_UNSPECIFIED") {
    return;
  }
  // The title stays the same for every occurrence; what changes goes into the
  // detail.
  RaiseIssue("session_rejected",
             {.severity = IssueSeverity::kError,
              .category = IssueCategory::kServer,
              .title = "Session not connected",
              .detail = base::StrCat(
                  {"The server didn't accept the session (", status.state, ")",
                   status.diagnostic.empty() ? "." : ": ", status.diagnostic}),
              .evidence = {{"state", status.state},
                           {"diagnostic", status.diagnostic}}});
}

void TtcDebugSession::HandleFrame(const AudioOutput& audio) {
  const base::TimeDelta elapsed = Elapsed();
  const double now = elapsed.InMillisecondsF();
  OnServerActivity();
  ++audio_chunks_received_;
  last_audio_received_ms_ = now;
  AddEvent(EventKind::kOutputLevel, Rms(audio.pcm));
  std::optional<TtcSessionAudioRecorder::Placement> placement =
      recorder_.Append(Stream::kOutput, elapsed, audio.pcm);
  MaybeReportCapReached();

  Turn* turn = EnsureOpenTurn(last_speech_end_ms_.value_or(now));
  if (!turn) {
    return;
  }
  if (!turn->first_audio_ms) {
    turn->first_audio_ms = now;
  }
  if (placement) {
    if (!turn->audio_out_start_ms) {
      turn->audio_out_start_ms = placement->start.InMillisecondsF();
    }
    turn->audio_out_end_ms = placement->end.InMillisecondsF();
  }
  MarkTurnChanged(*turn);
}

void TtcDebugSession::HandleFrame(const Transcript& transcript) {
  AddServerFrameEvent("transcript", transcript.is_input ? "input" : "output");
  OnServerActivity();
  const double now = NowMs();
  AddEvent(transcript.is_input ? EventKind::kTranscriptIn
                               : EventKind::kTranscriptOut,
           0, transcript.text);
  if (transcript.is_input) {
    Turn* turn = EnsureOpenTurn(last_speech_end_ms_.value_or(now));
    if (!turn) {
      return;
    }
    if (!turn->first_transcript_ms) {
      turn->first_transcript_ms = now;
    }
    AppendTranscript(*turn, turn->input_transcript, transcript.text);
    MarkTurnChanged(*turn);
  } else if (Turn* turn = OpenTurn()) {
    AppendTranscript(*turn, turn->output_transcript, transcript.text);
    MarkTurnChanged(*turn);
  }
}

void TtcDebugSession::HandleFrame(const TurnComplete& turn_complete) {
  AddServerFrameEvent("turn_complete");
  OnServerActivity();
  AddEvent(EventKind::kTurnComplete);
  Turn* turn = OpenTurn();
  CloseOpenTurn(turn && turn->first_audio_ms ? TurnStatus::kOk
                                             : TurnStatus::kNoAudio);
}

void TtcDebugSession::HandleFrame(const Interrupted& interrupted) {
  AddServerFrameEvent("interrupted");
  OnServerActivity();
  last_interrupted_ms_ = NowMs();
  AddEvent(EventKind::kInterrupted);
  // Playback stops now, so the rest of the reply was never heard.
  const base::TimeDelta now = Elapsed();
  recorder_.DiscardAfter(Stream::kOutput, now);
  if (Turn* turn = OpenTurn();
      turn && turn->audio_out_end_ms &&
      *turn->audio_out_end_ms > now.InMillisecondsF()) {
    turn->audio_out_end_ms =
        std::max(now.InMillisecondsF(), turn->audio_out_start_ms.value_or(0));
  }
  CloseOpenTurn(TurnStatus::kInterrupted);
}

void TtcDebugSession::HandleFrame(const DebugSink::ToolCall& frame) {
  AddServerFrameEvent("tool_call", frame.name);
  OnServerActivity();
  ToolCall* tool_call = FindOrCreateToolCall(frame.call_id, frame.name);
  if (!tool_call) {
    return;
  }
  SetToolCallText(*tool_call, tool_call->arguments_json, frame.arguments_json);
  AddEvent(EventKind::kToolStart, static_cast<float>(tool_call->id),
           base::StrCat({tool_call->name, " ", tool_call->arguments_json}));
  MarkToolCallChanged(*tool_call);
}

void TtcDebugSession::HandleFrame(const ServerError& error) {
  AddServerFrameEvent("server_error", error.code);
  last_server_error_ms_ = NowMs();
  last_error_ = Truncate(error.message.empty()
                             ? error.code
                             : base::StrCat({error.code, ": ", error.message}));
  if (error.code == "MalformedAudioChunk") {
    RaiseIssue("malformed_audio",
               {.severity = IssueSeverity::kWarning,
                .category = IssueCategory::kServer,
                .title = "Malformed audio from the server",
                .detail = "An audio chunk wasn't a whole number of PCM16 "
                          "samples and was discarded.",
                .evidence = {{"detail", error.message}}});
    return;
  }
  RaiseIssue(base::StrCat({"server_error:", error.code}),
             {.severity = IssueSeverity::kError,
              .category = IssueCategory::kServer,
              .title = base::StrCat({"Server error: ", error.code}),
              .detail = error.message.empty()
                            ? std::string("The server reported an error.")
                            : error.message,
              .evidence = {{"code", error.code}, {"message", error.message}}});
}

void TtcDebugSession::HandleFrame(const GoAway& go_away) {
  AddServerFrameEvent("go_away");
  RaiseIssue("go_away",
             {.severity = IssueSeverity::kWarning,
              .category = IssueCategory::kServer,
              .title = "Server is ending the session",
              .detail = base::StringPrintf(
                  "The server asked the client to "
                  "disconnect within %lld ms.",
                  static_cast<long long>(go_away.time_left_ms)),
              .evidence = {{"time_left_ms",
                            base::NumberToString(go_away.time_left_ms)}}});
}

void TtcDebugSession::HandleFrame(const ServerJournalEvent& event) {
  AddServerFrameEvent("journal", event.name);
  std::string details;
  for (const ServerJournalEvent::Details& detail : event.details) {
    if (!details.empty()) {
      details += "; ";
    }
    base::StrAppend(&details, {detail.key, "=", detail.value});
  }
  AddEvent(
      EventKind::kServerJournal, 0,
      details.empty() ? event.name : base::StrCat({event.name, ": ", details}));
}

void TtcDebugSession::HandleFrame(const ModelTurnState& state) {
  AddServerFrameEvent("model_turn", state.state);
  // The model is working on a reply.
  OnServerActivity();
}

void TtcDebugSession::HandleFrame(const UserTurnState& state) {
  AddServerFrameEvent("user_turn", state.state);
}

void TtcDebugSession::HandleFrame(const UnknownFrame& frame) {
  AddServerFrameEvent("other");
}

void TtcDebugSession::OnRenderError() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ended_) {
    return;
  }
  last_render_error_ms_ = NowMs();
  last_error_ = "audio render error";
  AddEvent(EventKind::kError, 0, last_error_);
  RaiseIssue("playback_render_error",
             {.severity = IssueSeverity::kError,
              .category = IssueCategory::kAudio,
              .title = "Audio output device error",
              .detail = "The playback device reported an error, so the reply "
                        "may not be audible.",
              .evidence = {{"audio_chunks_received",
                            base::NumberToString(audio_chunks_received_)},
                           {"audio_chunks_played",
                            base::NumberToString(audio_chunks_played_)}}});
}

void TtcDebugSession::OnError(std::string_view error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ended_) {
    return;
  }
  last_error_ = Truncate(error);
  AddEvent(EventKind::kError, 0, last_error_);
  RaiseIssue(base::StrCat({"session_error:", error}),
             {.severity = IssueSeverity::kError,
              .category = IssueCategory::kServer,
              .title = base::StrCat({"Session error: ", error}),
              .detail = "The TTC session reported an error.",
              .evidence = {{"error", last_error_}}});
}

void TtcDebugSession::OnWarning(std::string_view warning) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ended_) {
    return;
  }
  AddEvent(EventKind::kSessionWarning, 0, std::string(warning));
}

TtcDebugSession::Snapshot TtcDebugSession::GetSnapshot() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Snapshot snapshot;
  // An ended session's time stops at its end, so that it keeps showing how
  // long it lasted.
  snapshot.now_ms = ended_ms_.value_or(NowMs());
  snapshot.ended = ended_;
  snapshot.transport_connected = transport_connected_;
  snapshot.server_session_id = server_session_id_;
  snapshot.chunks_sent = chunks_sent_;
  snapshot.bytes_sent = bytes_sent_;
  snapshot.frames_dropped = frames_dropped_;
  snapshot.server_frames = server_frames_;
  snapshot.audio_chunks_received = audio_chunks_received_;
  snapshot.audio_chunks_played = audio_chunks_played_;
  snapshot.speaking = speaking_;
  snapshot.no_response_suspected = no_response_suspected_;
  snapshot.no_response_detail = no_response_detail_;
  snapshot.last_error = last_error_;
  snapshot.audio_bytes = recorder_.bytes();
  snapshot.audio_cap_bytes = recorder_.cap_bytes();
  snapshot.audio_cap_reached = recorder_.cap_reached();
  snapshot.dropped_items = dropped_items_;
  snapshot.frequent_events_truncated = frequent_events_truncated_;
  snapshot.events_truncated = events_truncated_;
  for (const Issue& issue : issues_) {
    if (issue.resolved) {
      continue;
    }
    snapshot.open_errors += issue.severity == IssueSeverity::kError;
    snapshot.open_warnings += issue.severity == IssueSeverity::kWarning;
  }
  ComputeStages(snapshot);
  return snapshot;
}

void TtcDebugSession::ComputeStages(Snapshot& snapshot) const {
  const double now = snapshot.now_ms;
  auto& stages = snapshot.stages;
  auto set = [&](Stage stage, Health health, std::string detail) {
    stages[static_cast<size_t>(stage)] = {health, std::move(detail)};
  };
  const bool live = !ended_;
  const bool mic_active = Within(last_mic_level_ms_, now, kActivityWindow);

  // Mic.
  if (!capture_format_ && !last_mic_level_ms_) {
    set(Stage::kMic, Health::kIdle, "not capturing");
  } else {
    std::string detail =
        capture_format_
            ? base::StringPrintf(
                  "%d Hz x%d, %s", capture_format_->sample_rate,
                  capture_format_->channels,
                  capture_format_->processing ? "processed" : "converted")
            : std::string("format unknown");
    base::StrAppend(&detail,
                    {base::StringPrintf(", level %.3f", last_mic_level_)});
    Health health = Health::kOk;
    if (capture_muted_) {
      health = Health::kWarning;
      base::StrAppend(&detail, {", muted"});
    } else if (live && !mic_active) {
      // No audio at all is worse than silent audio.
      health = Health::kError;
      base::StrAppend(&detail,
                      {", last audio ", FormatAge(last_mic_level_ms_, now)});
    } else if (consecutive_silent_chunks_ >= kMicSilenceIssueChunks) {
      health = Health::kWarning;
      base::StrAppend(&detail, {", digital silence"});
    }
    set(Stage::kMic, health, std::move(detail));
  }

  // Encode.
  set(Stage::kEncode, mic_active ? Health::kOk : Health::kIdle,
      base::StringPrintf("PCM16 %d kHz mono",
                         TtcSessionAudioRecorder::kInputSampleRate / 1000));

  // Send.
  {
    std::string detail = base::StringPrintf(
        "%lld chunks, %lld KB", static_cast<long long>(chunks_sent_),
        static_cast<long long>(bytes_sent_ / 1024));
    Health health = Health::kIdle;
    if (Within(last_frame_dropped_ms_, now, kFrameDropWindow)) {
      health = Health::kError;
      base::StrAppend(&detail, {base::StringPrintf(
                                   ", %lld dropped (no session)",
                                   static_cast<long long>(frames_dropped_))});
    } else if (Within(last_chunk_sent_ms_, now, kActivityWindow)) {
      health = Health::kOk;
    } else if (live && mic_active) {
      health = Health::kWarning;
      base::StrAppend(&detail, {", mic active but nothing sent"});
    }
    set(Stage::kSend, health, std::move(detail));
  }

  // Server.
  {
    std::string detail =
        base::StrCat({transport_connected_ ? "connected" : "disconnected",
                      ", last frame ", FormatAge(last_server_frame_ms_, now)});
    Health health = Health::kIdle;
    if (Within(last_server_error_ms_, now, kErrorWindow)) {
      health = Health::kError;
      base::StrAppend(&detail, {", ", last_error_});
    } else if (live && ever_connected_ && !transport_connected_) {
      health = Health::kError;
    } else if (no_response_suspected_) {
      health = Health::kWarning;
      base::StrAppend(&detail, {", no response"});
    } else if (transport_connected_) {
      health = Health::kOk;
    }
    set(Stage::kServer, health, std::move(detail));
  }

  // Receive.
  {
    std::string detail =
        base::StringPrintf("%lld audio chunks, last %s",
                           static_cast<long long>(audio_chunks_received_),
                           FormatAge(last_audio_received_ms_, now).c_str());
    set(Stage::kReceive,
        Within(last_audio_received_ms_, now, kReceiveWindow) ? Health::kOk
                                                             : Health::kIdle,
        std::move(detail));
  }

  // Speaker.
  {
    std::string detail = base::StringPrintf(
        "%lld chunks played", static_cast<long long>(audio_chunks_played_));
    Health health = Health::kIdle;
    if (Within(last_render_error_ms_, now, kErrorWindow)) {
      health = Health::kError;
      base::StrAppend(&detail, {", render error"});
    } else if (live && HasUnplayedAudio() &&
               now - *last_audio_received_ms_ >
                   kPlaybackStallTimeout.InMillisecondsF()) {
      health = Health::kWarning;
      base::StrAppend(&detail, {", audio received but not played"});
    } else if (output_muted_) {
      health = Health::kWarning;
      base::StrAppend(&detail, {", muted"});
    } else if (Within(last_playback_ms_, now, kActivityWindow)) {
      health = Health::kOk;
    }
    set(Stage::kSpeaker, health, std::move(detail));
  }
}

base::DictValue TtcDebugSession::ToValue() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Snapshot snapshot = GetSnapshot();
  base::DictValue dict;
  base::DictValue snap;
  snap.Set("now_ms", snapshot.now_ms);
  snap.Set("ended", snapshot.ended);
  snap.Set("transport_connected", snapshot.transport_connected);
  snap.Set("server_session_id", snapshot.server_session_id);
  snap.Set("chunks_sent", static_cast<double>(snapshot.chunks_sent));
  snap.Set("bytes_sent", static_cast<double>(snapshot.bytes_sent));
  snap.Set("frames_dropped", static_cast<double>(snapshot.frames_dropped));
  snap.Set("server_frames", static_cast<double>(snapshot.server_frames));
  snap.Set("audio_chunks_received",
           static_cast<double>(snapshot.audio_chunks_received));
  snap.Set("audio_chunks_played",
           static_cast<double>(snapshot.audio_chunks_played));
  snap.Set("speaking", snapshot.speaking);
  snap.Set("no_response_suspected", snapshot.no_response_suspected);
  snap.Set("no_response_detail", snapshot.no_response_detail);
  snap.Set("last_error", snapshot.last_error);
  snap.Set("audio_bytes", static_cast<double>(snapshot.audio_bytes));
  snap.Set("audio_cap_bytes", static_cast<double>(snapshot.audio_cap_bytes));
  snap.Set("audio_cap_reached", snapshot.audio_cap_reached);
  snap.Set("open_errors", snapshot.open_errors);
  snap.Set("open_warnings", snapshot.open_warnings);
  snap.Set("dropped_items", static_cast<double>(snapshot.dropped_items));
  base::ListValue stages;
  for (size_t i = 0; i < kStageCount; ++i) {
    stages.Append(base::DictValue()
                      .Set("stage", StageName(static_cast<Stage>(i)))
                      .Set("health", HealthName(snapshot.stages[i].health))
                      .Set("detail", snapshot.stages[i].detail));
  }
  snap.Set("stages", std::move(stages));
  dict.Set("snapshot", std::move(snap));

  base::ListValue events;
  for (const TimelineEvent& event : events_) {
    if (IsFrequentEvent(event.kind)) {
      continue;  // Too verbose for a bug attachment.
    }
    events.Append(base::DictValue()
                      .Set("t_ms", event.t_ms)
                      .Set("kind", EventKindName(event.kind))
                      .Set("label", event.label));
  }
  dict.Set("events", std::move(events));
  dict.Set("events_truncated", events_truncated_);
  dict.Set("frequent_events_truncated", frequent_events_truncated_);

  base::ListValue turns;
  for (const Turn& turn : turns_) {
    base::DictValue t;
    t.Set("index", turn.index);
    t.Set("status", TurnStatusName(turn.status));
    if (turn.speech_start_ms) {
      t.Set("speech_start_ms", *turn.speech_start_ms);
    }
    t.Set("speech_end_ms", turn.speech_end_ms);
    if (turn.first_transcript_ms) {
      t.Set("first_transcript_ms", *turn.first_transcript_ms);
    }
    if (turn.first_audio_ms) {
      t.Set("first_audio_ms", *turn.first_audio_ms);
    }
    if (turn.first_playback_ms) {
      t.Set("first_playback_ms", *turn.first_playback_ms);
    }
    if (turn.audio_out_start_ms) {
      t.Set("audio_out_start_ms", *turn.audio_out_start_ms);
    }
    if (turn.audio_out_end_ms) {
      t.Set("audio_out_end_ms", *turn.audio_out_end_ms);
    }
    t.Set("input_transcript", turn.input_transcript);
    t.Set("output_transcript", turn.output_transcript);
    t.Set("text_dropped", turn.text_dropped);
    turns.Append(std::move(t));
  }
  dict.Set("turns", std::move(turns));
  AppendProblemsToValue(dict);
  return dict;
}

void TtcDebugSession::AddObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (observers_.empty()) {
    // Observers fetch the current state first (see Observer); only send what
    // happens from now on.
    first_unflushed_event_ = events_.size();
    changed_turns_.clear();
    changed_tool_calls_.clear();
    changed_issues_.clear();
  } else {
    // Sends the others what they haven't had yet, so that the new observer's
    // first update doesn't repeat what it fetched with the state.
    Flush();
  }
  observers_.AddObserver(observer);
  MaybeStartFlushTimer();
}

void TtcDebugSession::RemoveObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observers_.RemoveObserver(observer);
  if (observers_.empty()) {
    flush_timer_.Stop();
  }
}

void TtcDebugSession::MaybeStartFlushTimer() {
  if (observers_.empty() || flush_timer_.IsRunning()) {
    return;
  }
  flush_timer_.Start(
      FROM_HERE, kFlushInterval,
      base::BindRepeating(&TtcDebugSession::Flush, base::Unretained(this)));
}

void TtcDebugSession::Flush() {
  if (observers_.empty()) {
    first_unflushed_event_ = events_.size();
    changed_turns_.clear();
    changed_tool_calls_.clear();
    changed_issues_.clear();
    return;
  }
  Update update;
  update.first_event_index = std::min(first_unflushed_event_, events_.size());
  update.new_events.assign(events_.begin() + update.first_event_index,
                           events_.end());
  first_unflushed_event_ = events_.size();
  for (int index : changed_turns_) {
    update.changed_turns.push_back(turns_[index - 1]);
  }
  changed_turns_.clear();
  for (int id : changed_tool_calls_) {
    update.changed_tool_calls.push_back(tool_calls_[id - 1]);
  }
  changed_tool_calls_.clear();
  for (int id : changed_issues_) {
    update.changed_issues.push_back(issues_[id - 1]);
  }
  changed_issues_.clear();

  update.snapshot = GetSnapshot();
  for (Observer& observer : observers_) {
    observer.OnDebugUpdate(update);
  }
  // Keep ticking while live so that ages and stage health stay current.
  if (ended_) {
    flush_timer_.Stop();
  }
}

}  // namespace ttc

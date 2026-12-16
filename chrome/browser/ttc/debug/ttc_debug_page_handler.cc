// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/debug/ttc_debug_page_handler.h"

#include <stdint.h>

#include <cmath>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/json/json_writer.h"
#include "base/time/time.h"
#include "chrome/browser/ttc/debug/ttc_session_audio_recorder.h"
#include "mojo/public/cpp/base/big_buffer.h"

namespace ttc {

namespace {

using Stream = TtcSessionAudioRecorder::Stream;

ttc_debug::mojom::Health HealthToMojo(TtcDebugSession::Health health) {
  switch (health) {
    case TtcDebugSession::Health::kIdle:
      return ttc_debug::mojom::Health::kIdle;
    case TtcDebugSession::Health::kOk:
      return ttc_debug::mojom::Health::kOk;
    case TtcDebugSession::Health::kWarning:
      return ttc_debug::mojom::Health::kWarning;
    case TtcDebugSession::Health::kError:
      return ttc_debug::mojom::Health::kError;
  }
}

ttc_debug::mojom::IssueSeverity SeverityToMojo(
    TtcDebugSession::IssueSeverity severity) {
  switch (severity) {
    case TtcDebugSession::IssueSeverity::kInfo:
      return ttc_debug::mojom::IssueSeverity::kInfo;
    case TtcDebugSession::IssueSeverity::kWarning:
      return ttc_debug::mojom::IssueSeverity::kWarning;
    case TtcDebugSession::IssueSeverity::kError:
      return ttc_debug::mojom::IssueSeverity::kError;
  }
}

ttc_debug::mojom::IssueCategory CategoryToMojo(
    TtcDebugSession::IssueCategory category) {
  switch (category) {
    case TtcDebugSession::IssueCategory::kTool:
      return ttc_debug::mojom::IssueCategory::kTool;
    case TtcDebugSession::IssueCategory::kServer:
      return ttc_debug::mojom::IssueCategory::kServer;
    case TtcDebugSession::IssueCategory::kTransport:
      return ttc_debug::mojom::IssueCategory::kTransport;
    case TtcDebugSession::IssueCategory::kAudio:
      return ttc_debug::mojom::IssueCategory::kAudio;
    case TtcDebugSession::IssueCategory::kPageContext:
      return ttc_debug::mojom::IssueCategory::kPageContext;
    case TtcDebugSession::IssueCategory::kModel:
      return ttc_debug::mojom::IssueCategory::kModel;
    case TtcDebugSession::IssueCategory::kActor:
      return ttc_debug::mojom::IssueCategory::kActor;
  }
}

ttc_debug::mojom::TurnStatus TurnStatusToMojo(
    TtcDebugSession::TurnStatus status) {
  switch (status) {
    case TtcDebugSession::TurnStatus::kOpen:
      return ttc_debug::mojom::TurnStatus::kOpen;
    case TtcDebugSession::TurnStatus::kOk:
      return ttc_debug::mojom::TurnStatus::kOk;
    case TtcDebugSession::TurnStatus::kNoAudio:
      return ttc_debug::mojom::TurnStatus::kNoAudio;
    case TtcDebugSession::TurnStatus::kInterrupted:
      return ttc_debug::mojom::TurnStatus::kInterrupted;
    case TtcDebugSession::TurnStatus::kNoResponse:
      return ttc_debug::mojom::TurnStatus::kNoResponse;
  }
}

Stream ToStream(ttc_debug::mojom::AudioStream stream) {
  switch (stream) {
    case ttc_debug::mojom::AudioStream::kInput:
      return Stream::kInput;
    case ttc_debug::mojom::AudioStream::kOutput:
      return Stream::kOutput;
  }
}

template <typename T>
auto ToMojoArray(const std::vector<T>& items) {
  return base::ToVector(
      items, [](const T& item) { return TtcDebugPageHandler::ToMojo(item); });
}

ttc_debug::mojom::SnapshotPtr EmptySnapshot() {
  auto snapshot = ttc_debug::mojom::Snapshot::New();
  snapshot->has_session = false;
  return snapshot;
}

}  // namespace

TtcDebugPageHandler::TtcDebugPageHandler(
    TtcDebugToolsService& service,
    mojo::PendingRemote<ttc_debug::mojom::Page> page,
    mojo::PendingReceiver<ttc_debug::mojom::PageHandler> receiver)
    : service_(service.GetWeakPtr()),
      page_(std::move(page)),
      receiver_(this, std::move(receiver)) {
  // Unretained is safe: subscriptions are destroyed with this object.
  update_subscription_ = service.AddUpdateCallback(base::BindRepeating(
      &TtcDebugPageHandler::OnDebugUpdate, base::Unretained(this)));
  session_subscription_ = service.AddSessionChangedCallback(base::BindRepeating(
      &TtcDebugPageHandler::OnSessionChanged, base::Unretained(this)));
}

TtcDebugPageHandler::~TtcDebugPageHandler() = default;

// static
ttc_debug::mojom::SnapshotPtr TtcDebugPageHandler::ToMojo(
    const TtcDebugSession::Snapshot& snapshot) {
  auto result = ttc_debug::mojom::Snapshot::New();
  result->has_session = true;
  result->now_ms = snapshot.now_ms;
  result->ended = snapshot.ended;
  result->transport_connected = snapshot.transport_connected;
  result->server_session_id = snapshot.server_session_id;
  result->chunks_sent = snapshot.chunks_sent;
  result->bytes_sent = snapshot.bytes_sent;
  result->frames_dropped = snapshot.frames_dropped;
  result->server_frames = snapshot.server_frames;
  result->audio_chunks_received = snapshot.audio_chunks_received;
  result->audio_chunks_played = snapshot.audio_chunks_played;
  result->speaking = snapshot.speaking;
  result->no_response_suspected = snapshot.no_response_suspected;
  result->no_response_detail = snapshot.no_response_detail;
  result->last_error = snapshot.last_error;
  result->audio_bytes = snapshot.audio_bytes;
  result->audio_cap_bytes = snapshot.audio_cap_bytes;
  result->audio_cap_reached = snapshot.audio_cap_reached;
  result->open_errors = snapshot.open_errors;
  result->open_warnings = snapshot.open_warnings;
  result->dropped_items = snapshot.dropped_items;
  result->frequent_events_truncated = snapshot.frequent_events_truncated;
  result->events_truncated = snapshot.events_truncated;
  for (size_t i = 0; i < TtcDebugSession::kStageCount; ++i) {
    result->stages.push_back(ttc_debug::mojom::Stage::New(
        std::string(
            TtcDebugSession::StageName(static_cast<TtcDebugSession::Stage>(i))),
        HealthToMojo(snapshot.stages[i].health), snapshot.stages[i].detail));
  }
  return result;
}

// static
ttc_debug::mojom::TimelineEventPtr TtcDebugPageHandler::ToMojo(
    const TtcDebugSession::TimelineEvent& event) {
  return ttc_debug::mojom::TimelineEvent::New(
      event.t_ms, std::string(TtcDebugSession::EventKindName(event.kind)),
      event.value, event.label);
}

// static
ttc_debug::mojom::TurnPtr TtcDebugPageHandler::ToMojo(
    const TtcDebugSession::Turn& turn) {
  auto result = ttc_debug::mojom::Turn::New();
  result->index = turn.index;
  result->status = TurnStatusToMojo(turn.status);
  result->speech_start_ms = turn.speech_start_ms;
  result->speech_end_ms = turn.speech_end_ms;
  result->first_transcript_ms = turn.first_transcript_ms;
  result->first_audio_ms = turn.first_audio_ms;
  result->first_playback_ms = turn.first_playback_ms;
  if (turn.audio_out_start_ms && turn.audio_out_end_ms) {
    result->audio_out = ttc_debug::mojom::AudioSegment::New(
        *turn.audio_out_start_ms, *turn.audio_out_end_ms);
  }
  result->input_transcript = turn.input_transcript;
  result->output_transcript = turn.output_transcript;
  result->text_dropped = turn.text_dropped;
  return result;
}

// static
ttc_debug::mojom::IssuePtr TtcDebugPageHandler::ToMojo(
    const TtcDebugSession::Issue& issue) {
  auto result = ttc_debug::mojom::Issue::New();
  result->id = issue.id;
  result->key = issue.key;
  result->severity = SeverityToMojo(issue.severity);
  result->category = CategoryToMojo(issue.category);
  result->title = issue.title;
  result->detail = issue.detail;
  for (const auto& [key, value] : issue.evidence) {
    result->evidence.push_back(ttc_debug::mojom::EvidenceItem::New(key, value));
  }
  result->first_ms = issue.first_ms;
  result->last_ms = issue.last_ms;
  result->count = issue.count;
  result->turn_index = issue.turn_index;
  result->tool_call_id = issue.tool_call_id;
  result->resolved_ms = issue.resolved_ms;
  result->text_dropped = issue.text_dropped;
  return result;
}

TtcDebugSession* TtcDebugPageHandler::GetSession() {
  if (!service_) {
    return nullptr;
  }
  return service_->current_session();
}

void TtcDebugPageHandler::RequestState() {
  auto state = ttc_debug::mojom::State::New();
  if (TtcDebugSession* session = GetSession()) {
    state->snapshot = ToMojo(session->GetSnapshot());
    state->events = ToMojoArray(session->events());
    state->turns = ToMojoArray(session->turns());
    state->tool_calls = session->tool_calls();
    state->issues = ToMojoArray(session->issues());
  } else {
    state->snapshot = EmptySnapshot();
  }
  page_->OnState(std::move(state));
}

void TtcDebugPageHandler::GetAudio(ttc_debug::mojom::AudioStream stream,
                                   ttc_debug::mojom::AudioSegmentPtr range,
                                   GetAudioCallback callback) {
  // The page only asks for times within the session. The recorder trims the
  // range to what was recorded.
  const double start_ms = range->start_ms;
  const double end_ms = range->end_ms;
  if (!std::isfinite(start_ms) || !std::isfinite(end_ms) || start_ms < 0 ||
      end_ms < 0) {
    receiver_.ReportBadMessage(
        "GetAudio() times must be finite and not negative");
    return;
  }
  const Stream recorder_stream = ToStream(stream);
  const int sample_rate = TtcSessionAudioRecorder::SampleRate(recorder_stream);
  TtcDebugSession* session = GetSession();
  if (!session) {
    std::move(callback).Run(mojo_base::BigBuffer(), sample_rate);
    return;
  }
  std::vector<int16_t> samples = session->recorder().GetRange(
      recorder_stream, base::Milliseconds(start_ms),
      base::Milliseconds(end_ms));
  std::move(callback).Run(mojo_base::BigBuffer(base::as_byte_span(samples)),
                          sample_rate);
}

void TtcDebugPageHandler::GetAudioSegments(ttc_debug::mojom::AudioStream stream,
                                           GetAudioSegmentsCallback callback) {
  std::vector<ttc_debug::mojom::AudioSegmentPtr> result;
  if (TtcDebugSession* session = GetSession()) {
    for (const TtcSessionAudioRecorder::Placement& range :
         session->recorder().SegmentRanges(ToStream(stream))) {
      result.push_back(ttc_debug::mojom::AudioSegment::New(
          range.start.InMillisecondsF(), range.end.InMillisecondsF()));
    }
  }
  std::move(callback).Run(std::move(result));
}

void TtcDebugPageHandler::ExportSession(ExportSessionCallback callback) {
  TtcDebugSession* session = GetSession();
  if (!session) {
    std::move(callback).Run("{}");
    return;
  }
  std::move(callback).Run(
      base::WriteJsonWithOptions(session->ToValue(),
                                 base::JSONWriter::OPTIONS_PRETTY_PRINT)
          .value_or("{}"));
}

void TtcDebugPageHandler::OnDebugUpdate(const TtcDebugSession::Update& update) {
  page_->OnUpdate(ToMojo(update.snapshot), update.first_event_index,
                  ToMojoArray(update.new_events),
                  ToMojoArray(update.changed_turns), update.changed_tool_calls,
                  ToMojoArray(update.changed_issues));
}

void TtcDebugPageHandler::OnSessionChanged() {
  page_->OnSessionChanged();
}

}  // namespace ttc

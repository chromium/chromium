// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/debug/ttc_debug_page_handler.h"

#include <stdint.h>

#include <algorithm>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/ttc/debug/ttc_debug.mojom.h"
#include "chrome/browser/ttc/debug/ttc_debug_session.h"
#include "chrome/browser/ttc/debug/ttc_debug_tools_service.h"
#include "chrome/browser/ttc/debug/ttc_session_audio_recorder.h"
#include "components/ttc/app/public/debug_sink.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ttc {
namespace {

using ttc_debug::mojom::AudioSegment;
using ttc_debug::mojom::AudioStream;

// Records what the handler sends to the page.
class FakePage : public ttc_debug::mojom::Page {
 public:
  struct UpdateRecord {
    uint64_t first_event_index = 0;
    size_t new_events = 0;
    std::vector<ttc_debug::mojom::TurnPtr> changed_turns;
    std::vector<TtcDebugSession::ToolCall> changed_tool_calls;
    std::vector<ttc_debug::mojom::IssuePtr> changed_issues;
  };

  mojo::PendingRemote<ttc_debug::mojom::Page> BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  // Delivers the messages sent so far.
  void Flush() { receiver_.FlushForTesting(); }

  // ttc_debug::mojom::Page:
  void OnSessionChanged() override { ++session_changes; }
  void OnState(ttc_debug::mojom::StatePtr state) override {
    states.push_back(std::move(state));
  }
  void OnUpdate(
      ttc_debug::mojom::SnapshotPtr snapshot,
      uint64_t first_event_index,
      std::vector<ttc_debug::mojom::TimelineEventPtr> new_events,
      std::vector<ttc_debug::mojom::TurnPtr> changed_turns,
      const std::vector<TtcDebugSession::ToolCall>& changed_tool_calls,
      std::vector<ttc_debug::mojom::IssuePtr> changed_issues) override {
    updates.push_back({first_event_index, new_events.size(),
                       std::move(changed_turns), changed_tool_calls,
                       std::move(changed_issues)});
  }

  int session_changes = 0;
  std::vector<ttc_debug::mojom::StatePtr> states;
  std::vector<UpdateRecord> updates;

 private:
  mojo::Receiver<ttc_debug::mojom::Page> receiver_{this};
};

class TtcDebugPageHandlerTest : public testing::Test {
 protected:
  TtcDebugPageHandlerTest() {
    service_.SetTickClockForTesting(task_environment_.GetMockTickClock());
  }

  ~TtcDebugPageHandlerTest() override {
    handler_.reset();
    service_.Shutdown();
  }

  void CreateHandler() {
    handler_ = std::make_unique<TtcDebugPageHandler>(
        service_, page_.BindNewPipeAndPassRemote(),
        handler_remote_.BindNewPipeAndPassReceiver());
  }

  // Delivers pending session updates to the page.
  void FlushUpdates() {
    task_environment_.FastForwardBy(TtcDebugSession::kFlushInterval);
    page_.Flush();
  }

  // Requests the state over the PageHandler pipe and returns what the handler
  // sends back to the page.
  ttc_debug::mojom::StatePtr RequestState() {
    page_.states.clear();
    handler_remote_->RequestState();
    handler_remote_.FlushForTesting();
    page_.Flush();
    EXPECT_EQ(page_.states.size(), 1u);
    return page_.states.empty() ? nullptr : std::move(page_.states.back());
  }

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TtcDebugToolsService service_;
  FakePage page_;
  mojo::Remote<ttc_debug::mojom::PageHandler> handler_remote_;
  std::unique_ptr<TtcDebugPageHandler> handler_;
};

TEST_F(TtcDebugPageHandlerTest, RequestStateWithoutSession) {
  CreateHandler();
  ttc_debug::mojom::StatePtr state = RequestState();
  ASSERT_TRUE(state);
  ASSERT_TRUE(state->snapshot);
  EXPECT_FALSE(state->snapshot->has_session);
  EXPECT_TRUE(state->events.empty());
  EXPECT_TRUE(state->turns.empty());
  EXPECT_TRUE(state->tool_calls.empty());
  EXPECT_TRUE(state->issues.empty());
}

TEST_F(TtcDebugPageHandlerTest, RequestStateSendsFullState) {
  TtcDebugSession* session = service_.BeginSession(/*journal=*/nullptr);
  session->OnTransportStateChanged(true);
  session->OnError("boom");
  session->OnServerFrame(
      DebugSink::Transcript{.is_input = true, .text = "hello"});
  session->OnServerFrame(DebugSink::ToolCall{
      .call_id = "call-1", .name = "navigate", .arguments_json = "{}"});
  CreateHandler();

  ttc_debug::mojom::StatePtr state = RequestState();
  ASSERT_TRUE(state);
  ASSERT_TRUE(state->snapshot);
  EXPECT_TRUE(state->snapshot->has_session);
  EXPECT_TRUE(state->snapshot->transport_connected);
  EXPECT_EQ(state->snapshot->last_error, "boom");
  // The error is also an open issue.
  EXPECT_EQ(state->snapshot->open_errors, 1);
  EXPECT_EQ(state->snapshot->open_warnings, 0);
  EXPECT_EQ(state->snapshot->dropped_items, 0);
  EXPECT_EQ(state->events.size(), session->events().size());
  auto error = std::ranges::find_if(
      state->events, [](const auto& event) { return event->kind == "error"; });
  ASSERT_NE(error, state->events.end());
  EXPECT_EQ((*error)->label, "boom");
  // The transcript started a turn.
  ASSERT_EQ(state->turns.size(), 1u);
  EXPECT_EQ(state->turns[0]->input_transcript, "hello");
  // The tool call arrived in that turn.
  ASSERT_EQ(state->tool_calls.size(), 1u);
  EXPECT_EQ(state->tool_calls[0].name, "navigate");
  EXPECT_EQ(state->tool_calls[0].turn_index, state->turns[0]->index);
  EXPECT_EQ(state->issues.size(), session->issues().size());
  EXPECT_FALSE(state->issues.empty());
}

// The handler passes the session's event index through, so that the page can
// line updates up with the state it fetched.
TEST_F(TtcDebugPageHandlerTest, UpdatesCarryTheirFirstEventIndex) {
  TtcDebugSession* session = service_.BeginSession(/*journal=*/nullptr);
  session->OnTransportStateChanged(true);
  CreateHandler();
  const size_t first_new_event = session->events().size();

  session->OnTransportStateChanged(false);
  session->OnError("boom");
  FlushUpdates();
  session->OnTransportStateChanged(true);
  FlushUpdates();

  ASSERT_FALSE(page_.updates.empty());
  EXPECT_EQ(page_.updates[0].first_event_index, first_new_event);
  uint64_t next = first_new_event;
  for (const FakePage::UpdateRecord& update : page_.updates) {
    EXPECT_EQ(update.first_event_index, next);
    next = update.first_event_index + update.new_events;
  }
  EXPECT_EQ(next, session->events().size());
}

// The handler passes the session's changed issues through, so that the page
// learns of problems raised after it fetched the state.
TEST_F(TtcDebugPageHandlerTest, UpdatesCarryChangedIssues) {
  TtcDebugSession* session = service_.BeginSession(/*journal=*/nullptr);
  CreateHandler();

  session->OnError("boom");
  FlushUpdates();

  ASSERT_EQ(session->issues().size(), 1u);
  auto with_issue = std::ranges::find_if(
      page_.updates, [](const FakePage::UpdateRecord& update) {
        return !update.changed_issues.empty();
      });
  ASSERT_NE(with_issue, page_.updates.end());
  ASSERT_EQ(with_issue->changed_issues.size(), 1u);
  EXPECT_EQ(with_issue->changed_issues[0]->id, session->issues()[0].id);
  EXPECT_EQ(with_issue->changed_issues[0]->title, "Session error: boom");
}

// The handler passes the session's changed turns through, so that the page
// learns of turns that start or change after it fetched the state.
TEST_F(TtcDebugPageHandlerTest, UpdatesCarryChangedTurns) {
  TtcDebugSession* session = service_.BeginSession(/*journal=*/nullptr);
  CreateHandler();

  session->OnServerFrame(
      DebugSink::Transcript{.is_input = true, .text = "hello"});
  FlushUpdates();

  ASSERT_EQ(session->turns().size(), 1u);
  auto with_turn = std::ranges::find_if(
      page_.updates, [](const FakePage::UpdateRecord& update) {
        return !update.changed_turns.empty();
      });
  ASSERT_NE(with_turn, page_.updates.end());
  ASSERT_EQ(with_turn->changed_turns.size(), 1u);
  EXPECT_EQ(with_turn->changed_turns[0]->index, session->turns()[0].index);
  EXPECT_EQ(with_turn->changed_turns[0]->input_transcript, "hello");
}

// The handler passes the session's changed tool calls through, so that the
// page learns of calls that arrive or progress after it fetched the state.
TEST_F(TtcDebugPageHandlerTest, UpdatesCarryChangedToolCalls) {
  TtcDebugSession* session = service_.BeginSession(/*journal=*/nullptr);
  CreateHandler();

  session->OnServerFrame(DebugSink::ToolCall{
      .call_id = "call-1", .name = "navigate", .arguments_json = "{}"});
  FlushUpdates();

  ASSERT_EQ(session->tool_calls().size(), 1u);
  auto with_call = std::ranges::find_if(
      page_.updates, [](const FakePage::UpdateRecord& update) {
        return !update.changed_tool_calls.empty();
      });
  ASSERT_NE(with_call, page_.updates.end());
  ASSERT_EQ(with_call->changed_tool_calls.size(), 1u);
  EXPECT_EQ(with_call->changed_tool_calls[0].id, session->tool_calls()[0].id);
  EXPECT_EQ(with_call->changed_tool_calls[0].name, "navigate");
}

TEST_F(TtcDebugPageHandlerTest, NoSessionAnswersEmpty) {
  CreateHandler();

  base::test::TestFuture<mojo_base::BigBuffer, int32_t> audio;
  handler_->GetAudio(AudioStream::kInput, AudioSegment::New(0, 1000),
                     audio.GetCallback());
  auto [pcm16, sample_rate] = audio.Take();
  EXPECT_EQ(pcm16.size(), 0u);
  EXPECT_EQ(sample_rate, TtcSessionAudioRecorder::kInputSampleRate);

  base::test::TestFuture<std::vector<ttc_debug::mojom::AudioSegmentPtr>>
      segments;
  handler_->GetAudioSegments(AudioStream::kOutput, segments.GetCallback());
  EXPECT_TRUE(segments.Take().empty());

  base::test::TestFuture<std::string> json;
  handler_->ExportSession(json.GetCallback<const std::string&>());
  EXPECT_EQ(json.Get(), "{}");
}

// The export is the session's record, as JSON.
TEST_F(TtcDebugPageHandlerTest, ExportsTheSession) {
  TtcDebugSession* session = service_.BeginSession(/*journal=*/nullptr);
  session->OnError("boom");
  CreateHandler();

  base::test::TestFuture<std::string> json;
  handler_->ExportSession(json.GetCallback<const std::string&>());
  EXPECT_NE(json.Get(), "{}");
  EXPECT_NE(json.Get().find("boom"), std::string::npos);
}

TEST_F(TtcDebugPageHandlerTest, ServesRecordedAudio) {
  TtcDebugSession* session = service_.BeginSession(/*journal=*/nullptr);
  CreateHandler();
  task_environment_.FastForwardBy(base::Seconds(1));
  const std::vector<int16_t> pcm(1600, 100);
  session->OnClientFrame(DebugSink::AudioInput{.pcm = pcm});

  base::test::TestFuture<std::vector<ttc_debug::mojom::AudioSegmentPtr>>
      segments_future;
  handler_->GetAudioSegments(AudioStream::kInput,
                             segments_future.GetCallback());
  std::vector<ttc_debug::mojom::AudioSegmentPtr> segments =
      segments_future.Take();
  ASSERT_EQ(segments.size(), 1u);
  EXPECT_DOUBLE_EQ(segments[0]->end_ms - segments[0]->start_ms, 100.0);

  base::test::TestFuture<mojo_base::BigBuffer, int32_t> audio;
  handler_->GetAudio(AudioStream::kInput, segments[0].Clone(),
                     audio.GetCallback());
  auto [pcm16, sample_rate] = audio.Take();
  EXPECT_EQ(pcm16.size(), pcm.size() * sizeof(int16_t));
  EXPECT_EQ(sample_rate, TtcSessionAudioRecorder::kInputSampleRate);

  base::test::TestFuture<std::string> json;
  handler_->ExportSession(json.GetCallback<const std::string&>());
  EXPECT_NE(json.Get(), "{}");
}

// A range that asks for more than was recorded, or for nothing, is answered
// with the audio there is.
TEST_F(TtcDebugPageHandlerTest, GetAudioTrimsTheRange) {
  TtcDebugSession* session = service_.BeginSession(/*journal=*/nullptr);
  CreateHandler();
  task_environment_.FastForwardBy(base::Seconds(1));
  // 100 ms of audio, recorded from 900 ms to 1000 ms.
  const std::vector<int16_t> pcm(1600, 100);
  session->OnClientFrame(DebugSink::AudioInput{.pcm = pcm});
  const size_t recorded_bytes = pcm.size() * sizeof(int16_t);

  const struct {
    const char* name;
    double start_ms;
    double end_ms;
    size_t expected_bytes;
  } cases[] = {
      {"past the end", 900, 5000, recorded_bytes},
      {"far past the end", 900, 1e12, recorded_bytes},
      {"largest finite end", 900, std::numeric_limits<double>::max(),
       recorded_bytes},
      {"reversed", 1000, 900, 0},
      {"empty", 900, 900, 0},
      {"after the recorded audio", 2000, 3000, 0},
      {"before the recorded audio", 0, 500, 0},
  };
  for (const auto& test_case : cases) {
    SCOPED_TRACE(test_case.name);
    base::test::TestFuture<mojo_base::BigBuffer, int32_t> audio;
    handler_->GetAudio(AudioStream::kInput,
                       AudioSegment::New(test_case.start_ms, test_case.end_ms),
                       audio.GetCallback());
    auto [pcm16, sample_rate] = audio.Take();
    EXPECT_EQ(pcm16.size(), test_case.expected_bytes);
    EXPECT_EQ(sample_rate, TtcSessionAudioRecorder::kInputSampleRate);
  }
}

// GetAudio() returns the samples recorded on each stream, as bytes, with the
// stream's sample rate.
TEST_F(TtcDebugPageHandlerTest, GetAudioReturnsRecordedSamples) {
  using Stream = TtcSessionAudioRecorder::Stream;
  TtcDebugSession* session = service_.BeginSession(/*journal=*/nullptr);
  CreateHandler();
  task_environment_.FastForwardBy(base::Seconds(1));
  // 100 ms of each stream.
  const std::vector<int16_t> sent(1600, 0x0102);
  const std::vector<int16_t> received(2400, 0x0304);
  session->OnClientFrame(DebugSink::AudioInput{.pcm = sent});
  session->OnServerFrame(DebugSink::AudioOutput{.pcm = received});

  const auto expect_audio = [&](AudioStream stream, Stream recorded,
                                const std::vector<int16_t>& expected) {
    SCOPED_TRACE(recorded == Stream::kInput ? "input" : "output");
    const std::vector<TtcSessionAudioRecorder::Placement> segments =
        session->recorder().SegmentRanges(recorded);
    ASSERT_EQ(segments.size(), 1u);
    base::test::TestFuture<mojo_base::BigBuffer, int32_t> audio;
    handler_->GetAudio(stream,
                       AudioSegment::New(segments[0].start.InMillisecondsF(),
                                         segments[0].end.InMillisecondsF()),
                       audio.GetCallback());
    auto [pcm16, sample_rate] = audio.Take();
    EXPECT_EQ(sample_rate, TtcSessionAudioRecorder::SampleRate(recorded));
    ASSERT_EQ(pcm16.size(), expected.size() * sizeof(int16_t));
    std::vector<int16_t> samples(expected.size());
    base::as_writable_byte_span(samples).copy_from(base::span(pcm16));
    EXPECT_EQ(samples, expected);
  };
  expect_audio(AudioStream::kInput, Stream::kInput, sent);
  expect_audio(AudioStream::kOutput, Stream::kOutput, received);
}

// The page only asks for times within the session. A time that can't be one is
// a bad message, which also disconnects the page.
TEST_F(TtcDebugPageHandlerTest, GetAudioRejectsInvalidTimes) {
  service_.BeginSession(/*journal=*/nullptr);
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const double infinity = std::numeric_limits<double>::infinity();
  const std::pair<double, double> kInvalidRanges[] = {
      {nan, 1000},       {0, nan},       {infinity, 1000}, {0, infinity},
      {-infinity, 1000}, {0, -infinity}, {-1, 1000},       {0, -1},
  };
  for (const auto& [start_ms, end_ms] : kInvalidRanges) {
    SCOPED_TRACE(testing::Message() << start_ms << " to " << end_ms);
    FakePage page;
    mojo::Remote<ttc_debug::mojom::PageHandler> remote;
    TtcDebugPageHandler handler(service_, page.BindNewPipeAndPassRemote(),
                                remote.BindNewPipeAndPassReceiver());
    mojo::test::BadMessageObserver bad_message_observer;
    remote->GetAudio(AudioStream::kInput, AudioSegment::New(start_ms, end_ms),
                     base::DoNothing());
    EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
              "GetAudio() times must be finite and not negative");
    remote.FlushForTesting();
    EXPECT_FALSE(remote.is_connected());
  }
}

// Every field reaches the page, with the record's names for its states.
TEST_F(TtcDebugPageHandlerTest, ConvertsEveryField) {
  using mojo::test::SerializeAndDeserialize;

  TtcDebugSession::TabSnapshot tab;
  tab.tab_id = 7;
  tab.url = "https://example.com/";
  tab.title = "Example";
  tab.visible = true;
  tab.active_in_window = true;

  TtcDebugSession::ToolCall tool_call;
  tool_call.id = 3;
  tool_call.call_id = "call-3";
  tool_call.name = "navigate";
  tool_call.arguments_json = "{}";
  tool_call.turn_index = 2;
  tool_call.received_time = base::Milliseconds(10);
  tool_call.dispatched_time = base::Milliseconds(11);
  tool_call.finished_time = base::Milliseconds(12);
  tool_call.response_sent_time = base::Milliseconds(13);
  tool_call.status = TtcDebugSession::ToolStatus::kRejected;
  tool_call.effect = TtcDebugSession::ToolEffect::kNoEffect;
  tool_call.effect_detail = "no navigation";
  tool_call.target_before = tab;
  tool_call.result_code = "kExecutorBusy";
  tool_call.result_message = "busy";
  tool_call.response_json = "{\"error\":1}";
  tool_call.response_dropped = true;
  tool_call.actor_steps = {"step 1", "step 2"};
  tool_call.model_followed_up = true;
  tool_call.text_dropped = true;
  TtcDebugSession::ToolCall call;
  ASSERT_TRUE(
      SerializeAndDeserialize<ttc_debug::mojom::ToolCall>(tool_call, call));
  EXPECT_EQ(call.id, 3);
  EXPECT_EQ(call.call_id, "call-3");
  EXPECT_EQ(call.name, "navigate");
  EXPECT_EQ(call.arguments_json, "{}");
  EXPECT_EQ(call.turn_index, 2);
  EXPECT_EQ(call.received_time, base::Milliseconds(10));
  EXPECT_EQ(call.dispatched_time, base::Milliseconds(11));
  EXPECT_EQ(call.finished_time, base::Milliseconds(12));
  EXPECT_EQ(call.response_sent_time, base::Milliseconds(13));
  EXPECT_EQ(call.status, TtcDebugSession::ToolStatus::kRejected);
  EXPECT_EQ(call.effect, TtcDebugSession::ToolEffect::kNoEffect);
  EXPECT_EQ(call.effect_detail, "no navigation");
  ASSERT_TRUE(call.target_before);
  EXPECT_EQ(call.target_before->tab_id, 7);
  EXPECT_EQ(call.target_before->url, "https://example.com/");
  EXPECT_EQ(call.target_before->title, "Example");
  EXPECT_TRUE(call.target_before->visible);
  EXPECT_TRUE(call.target_before->active_in_window);
  EXPECT_FALSE(call.target_after);
  EXPECT_EQ(call.result_code, "kExecutorBusy");
  EXPECT_EQ(call.result_message, "busy");
  EXPECT_EQ(call.response_json, "{\"error\":1}");
  EXPECT_TRUE(call.response_dropped);
  EXPECT_EQ(call.actor_steps, tool_call.actor_steps);
  EXPECT_TRUE(call.model_followed_up);
  EXPECT_TRUE(call.text_dropped);

  // A tab without an id keeps having none.
  TtcDebugSession::TabSnapshot tab_without_id;
  TtcDebugSession::TabSnapshot received_tab = tab;
  ASSERT_TRUE(SerializeAndDeserialize<ttc_debug::mojom::TabSnapshot>(
      tab_without_id, received_tab));
  EXPECT_FALSE(received_tab.tab_id);

  TtcDebugSession::Issue issue;
  issue.id = 4;
  issue.key = "page_context_blocked";
  issue.severity = TtcDebugSession::IssueSeverity::kError;
  issue.category = TtcDebugSession::IssueCategory::kPageContext;
  issue.title = "Title";
  issue.detail = "Detail";
  issue.evidence = {{"key", "value"}};
  issue.first_ms = 20;
  issue.last_ms = 21;
  issue.count = 2;
  issue.turn_index = 1;
  issue.tool_call_id = 3;
  issue.resolved = true;
  issue.resolved_ms = 22;
  issue.text_dropped = true;
  ttc_debug::mojom::IssuePtr problem = TtcDebugPageHandler::ToMojo(issue);
  EXPECT_EQ(problem->id, 4);
  EXPECT_EQ(problem->key, "page_context_blocked");
  EXPECT_EQ(problem->severity, ttc_debug::mojom::IssueSeverity::kError);
  EXPECT_EQ(problem->category, ttc_debug::mojom::IssueCategory::kPageContext);
  EXPECT_EQ(problem->title, "Title");
  EXPECT_EQ(problem->detail, "Detail");
  ASSERT_EQ(problem->evidence.size(), 1u);
  EXPECT_EQ(problem->evidence[0]->key, "key");
  EXPECT_EQ(problem->evidence[0]->value, "value");
  EXPECT_EQ(problem->first_ms, 20);
  EXPECT_EQ(problem->last_ms, 21);
  EXPECT_EQ(problem->count, 2);
  EXPECT_EQ(problem->turn_index, 1);
  EXPECT_EQ(problem->tool_call_id, 3);
  EXPECT_EQ(problem->resolved_ms, 22);
  EXPECT_TRUE(problem->text_dropped);

  TtcDebugSession::Turn turn;
  turn.index = 1;
  turn.status = TtcDebugSession::TurnStatus::kNoResponse;
  turn.speech_start_ms = 1;
  turn.speech_end_ms = 2;
  turn.first_transcript_ms = 3;
  turn.first_audio_ms = 4;
  turn.first_playback_ms = 5;
  turn.audio_out_start_ms = 6;
  turn.audio_out_end_ms = 7;
  turn.input_transcript = "in";
  turn.output_transcript = "out";
  turn.text_dropped = true;
  ttc_debug::mojom::TurnPtr result = TtcDebugPageHandler::ToMojo(turn);
  EXPECT_EQ(result->index, 1);
  EXPECT_EQ(result->status, ttc_debug::mojom::TurnStatus::kNoResponse);
  EXPECT_EQ(result->speech_start_ms, 1);
  EXPECT_EQ(result->speech_end_ms, 2);
  EXPECT_EQ(result->first_transcript_ms, 3);
  EXPECT_EQ(result->first_audio_ms, 4);
  EXPECT_EQ(result->first_playback_ms, 5);
  ASSERT_TRUE(result->audio_out);
  EXPECT_EQ(result->audio_out->start_ms, 6);
  EXPECT_EQ(result->audio_out->end_ms, 7);
  EXPECT_EQ(result->input_transcript, "in");
  EXPECT_EQ(result->output_transcript, "out");
  EXPECT_TRUE(result->text_dropped);
  // A turn without recorded reply audio has no range.
  EXPECT_FALSE(TtcDebugPageHandler::ToMojo(TtcDebugSession::Turn())->audio_out);

  TtcDebugSession::Snapshot snapshot;
  snapshot.now_ms = 30;
  snapshot.ended = true;
  snapshot.transport_connected = true;
  snapshot.server_session_id = "srv-1";
  snapshot.chunks_sent = 1;
  snapshot.bytes_sent = 2;
  snapshot.frames_dropped = 3;
  snapshot.server_frames = 4;
  snapshot.audio_chunks_received = 5;
  snapshot.audio_chunks_played = 6;
  snapshot.speaking = true;
  snapshot.no_response_suspected = true;
  snapshot.no_response_detail = "no reply";
  snapshot.last_error = "boom";
  snapshot.audio_bytes = 7;
  snapshot.audio_cap_bytes = 8;
  snapshot.audio_cap_reached = true;
  snapshot.open_errors = 9;
  snapshot.open_warnings = 10;
  snapshot.dropped_items = 11;
  snapshot.frequent_events_truncated = true;
  snapshot.events_truncated = true;
  snapshot.stages[0].health = TtcDebugSession::Health::kWarning;
  snapshot.stages[0].detail = "quiet";
  snapshot.stages[1].health = TtcDebugSession::Health::kOk;
  snapshot.stages[2].health = TtcDebugSession::Health::kError;
  snapshot.stages[3].health = TtcDebugSession::Health::kIdle;
  ttc_debug::mojom::SnapshotPtr state = TtcDebugPageHandler::ToMojo(snapshot);
  EXPECT_TRUE(state->has_session);
  EXPECT_EQ(state->now_ms, 30);
  EXPECT_TRUE(state->ended);
  EXPECT_TRUE(state->transport_connected);
  EXPECT_EQ(state->server_session_id, "srv-1");
  EXPECT_EQ(state->chunks_sent, 1);
  EXPECT_EQ(state->bytes_sent, 2);
  EXPECT_EQ(state->frames_dropped, 3);
  EXPECT_EQ(state->server_frames, 4);
  EXPECT_EQ(state->audio_chunks_received, 5);
  EXPECT_EQ(state->audio_chunks_played, 6);
  EXPECT_TRUE(state->speaking);
  EXPECT_TRUE(state->no_response_suspected);
  EXPECT_EQ(state->no_response_detail, "no reply");
  EXPECT_EQ(state->last_error, "boom");
  EXPECT_EQ(state->audio_bytes, 7u);
  EXPECT_EQ(state->audio_cap_bytes, 8u);
  EXPECT_TRUE(state->audio_cap_reached);
  EXPECT_EQ(state->open_errors, 9);
  EXPECT_EQ(state->open_warnings, 10);
  EXPECT_EQ(state->dropped_items, 11);
  EXPECT_TRUE(state->frequent_events_truncated);
  EXPECT_TRUE(state->events_truncated);
  ASSERT_EQ(state->stages.size(), TtcDebugSession::kStageCount);
  EXPECT_EQ(state->stages[0]->name, "Mic");
  EXPECT_EQ(state->stages[0]->health, ttc_debug::mojom::Health::kWarning);
  EXPECT_EQ(state->stages[0]->detail, "quiet");
  EXPECT_EQ(state->stages[1]->name, "Encode");
  EXPECT_EQ(state->stages[1]->health, ttc_debug::mojom::Health::kOk);
  EXPECT_EQ(state->stages[2]->name, "Send");
  EXPECT_EQ(state->stages[2]->health, ttc_debug::mojom::Health::kError);
  EXPECT_EQ(state->stages[3]->name, "Server");
  EXPECT_EQ(state->stages[3]->health, ttc_debug::mojom::Health::kIdle);

  TtcDebugSession::TimelineEvent event;
  event.t_ms = 40;
  event.kind = TtcDebugSession::EventKind::kFrameDropped;
  event.value = 0.5f;
  event.label = "dropped";
  ttc_debug::mojom::TimelineEventPtr timeline_event =
      TtcDebugPageHandler::ToMojo(event);
  EXPECT_EQ(timeline_event->t_ms, 40);
  EXPECT_EQ(timeline_event->kind, "frame_dropped");
  EXPECT_EQ(timeline_event->value, 0.5f);
  EXPECT_EQ(timeline_event->label, "dropped");
}

TEST_F(TtcDebugPageHandlerTest, RequestStateWithSession) {
  CreateHandler();
  service_.BeginSession(/*journal=*/nullptr);
  ttc_debug::mojom::StatePtr state = RequestState();
  ASSERT_TRUE(state);
  ASSERT_TRUE(state->snapshot);
  EXPECT_TRUE(state->snapshot->has_session);
}

TEST_F(TtcDebugPageHandlerTest, RequestStateAfterShutdown) {
  CreateHandler();
  service_.BeginSession(/*journal=*/nullptr);
  service_.Shutdown();
  ttc_debug::mojom::StatePtr state = RequestState();
  ASSERT_TRUE(state);
  ASSERT_TRUE(state->snapshot);
  EXPECT_FALSE(state->snapshot->has_session);
}

TEST_F(TtcDebugPageHandlerTest, ObservesNewSessions) {
  CreateHandler();
  TtcDebugSession* session = service_.BeginSession(/*journal=*/nullptr);
  page_.Flush();
  EXPECT_EQ(page_.session_changes, 1);

  session->OnError("boom");
  FlushUpdates();
  ASSERT_FALSE(page_.updates.empty());
  EXPECT_GT(
      page_.updates.back().first_event_index + page_.updates.back().new_events,
      0u);

  // Ending the session is announced too, and the record stays available.
  service_.EndSession(session);
  page_.Flush();
  EXPECT_EQ(page_.session_changes, 2);
  ttc_debug::mojom::StatePtr state = RequestState();
  ASSERT_TRUE(state);
  EXPECT_TRUE(state->snapshot->has_session);
  EXPECT_TRUE(state->snapshot->ended);
}

}  // namespace
}  // namespace ttc

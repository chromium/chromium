// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/hotl/hotl_manager.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/observer_list.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/hotl/hotl_confirmation_args.h"
#include "chrome/browser/ttc/core/hotl/hotl_observer.h"
#include "chrome/browser/ttc/core/hotl/hotl_speech_recognizer.h"
#include "chrome/browser/ttc/core/hotl/hotl_validator.h"
#include "chrome/browser/ttc/core/session_controller.h"
#include "chrome/browser/ttc/core/session_journal_impl.h"
#include "chrome/browser/ttc/core/states.h"
#include "chrome/browser/ttc/core/test_utils.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/task_id.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/ttc/app/public/tool_types.h"
#include "content/public/test/browser_task_environment.h"
#include "media/base/audio_parameters.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/rect.h"

namespace ttc {

namespace {

using ::actor::ActorJournalRecorder;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::InSequence;
using ::testing::Mock;
using ::testing::NiceMock;
using ::testing::Pair;
using ::testing::SizeIs;

class MockHotlObserver : public HotlObserver {
 public:
  MOCK_METHOD(void,
              OnHotlConfirmationRequested,
              (const HotlConfirmationArgs&),
              (override));
  MOCK_METHOD(void, OnHotlConfirmationEnded, (), (override));
};

class FakeSessionController : public SessionController {
 public:
  FakeSessionController(Profile& profile, SessionJournal& journal)
      : profile_(profile), journal_(journal) {}
  ~FakeSessionController() override = default;

  void NotifyToolExecutionCompleted(const std::string& tool_name,
                                    const ToolResponse& response) {
    observers_.Notify(&Observer::OnToolExecutionCompleted, tool_name,
                      base::DictValue(), response);
  }

  // SessionController:
  void AddObserver(Observer* observer) override {
    observers_.AddObserver(observer);
    observer->OnSessionLifecycleChanged(lifecycle_);
  }
  void RemoveObserver(Observer* observer) override {
    observers_.RemoveObserver(observer);
  }
  void SendTextInput(const std::string& text) override {}
  void OnError(ErrorCode error) override {}
  void EndSessionAsync() override {}
  Profile* GetProfile() override { return &profile_.get(); }
  DebugSink* GetDebugSink() override { return nullptr; }
  SessionJournal& GetJournal() override { return journal_.get(); }
  SessionLifecycle GetSessionLifecycle() const override { return lifecycle_; }
  void SetSessionLifecycle(SessionLifecycle lifecycle) override {
    lifecycle_ = lifecycle;
    observers_.Notify(&Observer::OnSessionLifecycleChanged, lifecycle_);
  }
  void SetSessionId(const std::string& session_id) override {}
  void ProcessToolCallBatch(std::vector<PendingToolCall> tool_calls) override {}
  std::vector<ToolDefinition> GetToolDefinitions() override { return {}; }
  void UserAudioLevelUpdate(float audio_level) override {}
  void OnMicCaptureChanged(bool capturing) override {}
  void OnSystemMicMuteChanged(bool muted, bool at_stream_start) override {}
  void OnModelTurnStarted() override {}
  void OnModelTurnComplete() override {}
  void OnModelInterrupted() override {}
  void OnInputTranscription(const std::string& text) override {}
  void OnOutputTranscription(const std::string& text) override {}
  void OnModelAudioEnvelopeReady(const AudioEnvelope& envelope) override {}
  void OnSpeakerChanged(Speaker speaker) override {}

 private:
  const raw_ref<Profile> profile_;
  const raw_ref<SessionJournal> journal_;
  SessionLifecycle lifecycle_ = SessionLifecycle::kInitializing;
  base::ObserverList<Observer> observers_;
};

HotlManager::ValidatorFactory ButtonOnlyValidatorFactory() {
  return base::BindRepeating([](Conversation&, SessionJournal& journal,
                                HotlValidator::ResultCallback callback) {
    return std::make_unique<HotlValidator>(journal, std::move(callback));
  });
}

class HotlManagerTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingProfile profile_;
  actor::AggregatedJournal aggregated_journal_;
  ActorJournalRecorder recorder_{aggregated_journal_};
  SessionJournalImpl journal_{aggregated_journal_, actor::TaskId(1)};
  FakeSessionController session_controller_{profile_, journal_};
  NiceMock<MockConversation> conversation_;
  HotlManager manager_{session_controller_, conversation_};
};

TEST_F(HotlManagerTest, ConfirmationApproveDenyAndTimeoutNotifyObservers) {
  manager_.SetValidatorFactoryForTesting(ButtonOnlyValidatorFactory());
  NiceMock<MockHotlObserver> hotl_observer;
  base::ScopedObservation<HotlManager, HotlObserver> hotl_observation{
      &hotl_observer};
  hotl_observation.Observe(&manager_);

  const HotlConfirmationArgs args{.target_bounds = gfx::Rect(10, 20, 30, 40)};
  base::test::TestFuture<HotlValidator::Outcome> approved;
  EXPECT_CALL(hotl_observer, OnHotlConfirmationRequested(args)).Times(3);
  EXPECT_CALL(hotl_observer, OnHotlConfirmationEnded()).Times(3);
  manager_.RequestConfirmation(args, approved.GetCallback());

  manager_.AnswerConfirmationAsync(/*approved=*/true);
  EXPECT_FALSE(approved.IsReady());
  EXPECT_EQ(
      approved.Get(),
      (HotlValidator::Outcome{.result = HotlValidator::Result::kApproved}));

  base::test::TestFuture<HotlValidator::Outcome> timed_out;
  std::optional<HotlValidator::Outcome> denied_outcome;
  manager_.RequestConfirmation(
      args, base::BindLambdaForTesting([&](HotlValidator::Outcome outcome) {
        denied_outcome = std::move(outcome);
        manager_.RequestConfirmation(args, timed_out.GetCallback());
      }));
  manager_.AnswerConfirmationAsync(/*approved=*/false);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(denied_outcome,
            (HotlValidator::Outcome{.result = HotlValidator::Result::kDenied}));

  task_environment_.FastForwardBy(kHotlConfirmationTimeout.Get());
  EXPECT_EQ(
      timed_out.Get(),
      (HotlValidator::Outcome{.result = HotlValidator::Result::kTimedOut}));
  EXPECT_THAT(recorder_.GetEntries("TtcHotlConfirmationRequested"), SizeIs(3));
}

TEST_F(HotlManagerTest, CancelledConfirmationIgnoresStaleAsyncAnswer) {
  bool recognizer_destroyed = false;
  NiceMock<MockHotlObserver> hotl_observer;
  base::ScopedObservation<HotlManager, HotlObserver> hotl_observation{
      &hotl_observer};
  hotl_observation.Observe(&manager_);

  const HotlConfirmationArgs first_args{.target_bounds = gfx::Rect(1, 2, 3, 4)};
  const HotlConfirmationArgs second_args{.target_bounds =
                                             gfx::Rect(5, 6, 7, 8)};
  class TrackingRecognizer : public HotlSpeechRecognizer {
   public:
    explicit TrackingRecognizer(bool* destroyed) : destroyed_(destroyed) {}
    ~TrackingRecognizer() override { *destroyed_ = true; }
    void Start(std::string_view locale,
               TranscriptCallback on_transcript,
               ErrorCallback on_error) override {}
    void Stop() override {}
    void PushAudioChunk(base::span<const int16_t> pcm_data,
                        const media::AudioParameters& params) override {}

   private:
    raw_ptr<bool> destroyed_;
  };
  manager_.SetValidatorFactoryForTesting(base::BindLambdaForTesting(
      [&recognizer_destroyed](Conversation& conversation,
                              SessionJournal& journal,
                              HotlValidator::ResultCallback callback) {
        return std::make_unique<HotlValidator>(
            journal, std::move(callback),
            HotlValidator::RecognizerOptions(
                conversation,
                std::make_unique<TrackingRecognizer>(&recognizer_destroyed),
                "en-US"));
      }));

  base::test::TestFuture<HotlValidator::Outcome> first;
  base::test::TestFuture<HotlValidator::Outcome> second;

  manager_.RequestConfirmation(first_args, first.GetCallback());
  EXPECT_FALSE(recognizer_destroyed);
  manager_.AnswerConfirmationAsync(/*approved=*/false);
  // Queuing an answer stops speech immediately and latches the first answer.
  EXPECT_TRUE(recognizer_destroyed);
  manager_.AnswerConfirmationAsync(/*approved=*/true);

  // Cancel the first confirmation before the posted async answer runs, then
  // start a second confirmation so the stale task targets an old id.
  {
    InSequence seq;
    EXPECT_CALL(hotl_observer, OnHotlConfirmationEnded()).Times(1);
    EXPECT_CALL(hotl_observer, OnHotlConfirmationRequested(second_args))
        .Times(1);
  }
  session_controller_.NotifyToolExecutionCompleted(
      "unknown_tool",
      ToolResponse::Error(actor::mojom::ActionResultCode::kToolUnknown));
  recognizer_destroyed = false;
  manager_.RequestConfirmation(second_args, second.GetCallback());
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(first.IsReady());
  EXPECT_FALSE(second.IsReady());
  EXPECT_FALSE(recognizer_destroyed);
  EXPECT_TRUE(manager_.HasPendingConfirmation());

  // Latching applies to the second confirmation too: the first queued answer
  // wins over any subsequent call before the posted task runs.
  Mock::VerifyAndClearExpectations(&hotl_observer);
  EXPECT_CALL(hotl_observer, OnHotlConfirmationEnded()).Times(1);
  manager_.AnswerConfirmationAsync(/*approved=*/false);
  EXPECT_TRUE(recognizer_destroyed);
  manager_.AnswerConfirmationAsync(/*approved=*/true);
  EXPECT_EQ(second.Get(),
            (HotlValidator::Outcome{.result = HotlValidator::Result::kDenied}));
}

TEST_F(HotlManagerTest,
       ToolCompletionAndSessionLifecycleCancelPendingConfirmation) {
  manager_.SetValidatorFactoryForTesting(ButtonOnlyValidatorFactory());
  NiceMock<MockHotlObserver> hotl_observer;
  base::ScopedObservation<HotlManager, HotlObserver> hotl_observation{
      &hotl_observer};
  hotl_observation.Observe(&manager_);
  const HotlConfirmationArgs args{.target_bounds = gfx::Rect(1, 1, 10, 10)};

  base::test::TestFuture<HotlValidator::Outcome> on_tool_done;
  manager_.RequestConfirmation(args, on_tool_done.GetCallback());

  EXPECT_CALL(hotl_observer, OnHotlConfirmationEnded()).Times(1);
  session_controller_.NotifyToolExecutionCompleted(
      "unknown_tool",
      ToolResponse::Error(actor::mojom::ActionResultCode::kToolUnknown));
  EXPECT_FALSE(on_tool_done.IsReady());
  Mock::VerifyAndClearExpectations(&hotl_observer);

  // Non-finished lifecycle transitions keep the pending confirmation active.
  base::test::TestFuture<HotlValidator::Outcome> on_finished;
  manager_.RequestConfirmation(args, on_finished.GetCallback());
  EXPECT_CALL(hotl_observer, OnHotlConfirmationEnded()).Times(0);
  session_controller_.SetSessionLifecycle(SessionLifecycle::kLive);
  EXPECT_TRUE(manager_.HasPendingConfirmation());
  Mock::VerifyAndClearExpectations(&hotl_observer);

  EXPECT_CALL(hotl_observer, OnHotlConfirmationEnded()).WillOnce([&] {
    EXPECT_EQ(session_controller_.GetSessionLifecycle(),
              SessionLifecycle::kFinished);
  });
  session_controller_.SetSessionLifecycle(SessionLifecycle::kFinished);
  EXPECT_FALSE(on_finished.IsReady());
  EXPECT_THAT(recorder_.GetEntries("TtcHotlConfirmationCancelled"),
              ElementsAre(Field(&ActorJournalRecorder::Entry::details,
                                Contains(Pair("reason", "tool_completed"))),
                          Field(&ActorJournalRecorder::Entry::details,
                                Contains(Pair("reason", "session_finished")))));
  EXPECT_THAT(recorder_.GetEntries("TtcHotlConfirmation"), SizeIs(4));
}

TEST_F(HotlManagerTest, EndSessionCancelsAndRejectsNewConfirmations) {
  NiceMock<MockHotlObserver> hotl_observer;
  base::ScopedObservation<HotlManager, HotlObserver> hotl_observation{
      &hotl_observer};
  hotl_observation.Observe(&manager_);
  const HotlConfirmationArgs args{.target_bounds = gfx::Rect(1, 1, 10, 10)};

  manager_.AnswerConfirmationAsync(/*approved=*/true);
  base::test::TestFuture<HotlValidator::Outcome> pending;
  manager_.RequestConfirmation(args, pending.GetCallback());
  EXPECT_CALL(hotl_observer, OnHotlConfirmationEnded()).Times(1);
  session_controller_.SetSessionLifecycle(SessionLifecycle::kFinished);
  manager_.AnswerConfirmationAsync(/*approved=*/true);
  EXPECT_FALSE(pending.IsReady());

  base::test::TestFuture<HotlValidator::Outcome> after_end;
  EXPECT_CALL(hotl_observer, OnHotlConfirmationRequested).Times(0);
  manager_.RequestConfirmation(args, after_end.GetCallback());
  EXPECT_EQ(after_end.Get(),
            (HotlValidator::Outcome{.result = HotlValidator::Result::kDenied}));
  EXPECT_THAT(recorder_.GetEntries("TtcHotlConfirmationRejected"), SizeIs(1));
}

TEST_F(HotlManagerTest, ForwardsSpokenOutcomeTranscriptAndNotifiesObservers) {
  NiceMock<MockHotlObserver> hotl_observer;
  base::ScopedObservation<HotlManager, HotlObserver> hotl_observation{
      &hotl_observer};
  hotl_observation.Observe(&manager_);

  HotlValidator::ResultCallback pending_callback;
  manager_.SetValidatorFactoryForTesting(base::BindLambdaForTesting(
      [&pending_callback](Conversation&, SessionJournal& journal,
                          HotlValidator::ResultCallback callback) {
        pending_callback = std::move(callback);
        return std::make_unique<HotlValidator>(journal, base::DoNothing());
      }));
  base::ScopedClosureRunner reset_factory(base::BindLambdaForTesting([this] {
    manager_.SetValidatorFactoryForTesting(HotlManager::ValidatorFactory());
  }));

  const HotlConfirmationArgs args{.target_bounds = gfx::Rect(1, 2, 3, 4)};
  base::test::TestFuture<HotlValidator::Outcome> denied;
  EXPECT_CALL(hotl_observer, OnHotlConfirmationRequested(args)).Times(1);
  manager_.RequestConfirmation(args, denied.GetCallback());
  ASSERT_TRUE(pending_callback);
  EXPECT_TRUE(manager_.HasPendingConfirmation());

  EXPECT_CALL(hotl_observer, OnHotlConfirmationEnded()).Times(1);
  const HotlValidator::Outcome expected{
      .result = HotlValidator::Result::kDenied, .transcript = "no thanks"};
  std::move(pending_callback).Run(expected);

  EXPECT_FALSE(manager_.HasPendingConfirmation());
  EXPECT_EQ(denied.Get(), expected);

  base::test::TestFuture<HotlValidator::Outcome> ambiguous;
  EXPECT_CALL(hotl_observer, OnHotlConfirmationRequested(args)).Times(1);
  manager_.RequestConfirmation(args, ambiguous.GetCallback());
  ASSERT_TRUE(pending_callback);
  EXPECT_TRUE(manager_.HasPendingConfirmation());

  EXPECT_CALL(hotl_observer, OnHotlConfirmationEnded()).Times(1);
  const HotlValidator::Outcome expected_ambiguous{
      .result = HotlValidator::Result::kAmbiguous,
      .transcript = "actually click the second one"};
  std::move(pending_callback).Run(expected_ambiguous);

  EXPECT_FALSE(manager_.HasPendingConfirmation());
  EXPECT_EQ(ambiguous.Get(), expected_ambiguous);
}

}  // namespace

}  // namespace ttc

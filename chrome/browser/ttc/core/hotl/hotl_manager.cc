// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/hotl/hotl_manager.h"

#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/ttc/core/states.h"
#include "chrome/services/speech/buildflags/buildflags.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/ttc/app/public/session_journal.h"
#include "components/ttc/app/public/tool_types.h"

#if BUILDFLAG(ENABLE_SPEECH_SERVICE)
#include "chrome/browser/ttc/core/hotl/soda_hotl_installer.h"
#endif

namespace ttc {

HotlManager::HotlManager(SessionController& session_controller,
                         Conversation& conversation)
    : session_controller_(session_controller), conversation_(conversation) {
  session_observation_.Observe(&session_controller);
#if BUILDFLAG(ENABLE_SPEECH_SERVICE)
  hotl::PrecacheSodaForHotl(CHECK_DEREF(session_controller_->GetProfile()));
#endif
}

HotlManager::~HotlManager() = default;

void HotlManager::AddObserver(HotlObserver* observer) {
  observers_.AddObserver(observer);
}

void HotlManager::RemoveObserver(HotlObserver* observer) {
  observers_.RemoveObserver(observer);
}

void HotlManager::RequestConfirmation(const HotlConfirmationArgs& args,
                                      HotlValidator::ResultCallback callback) {
  if (session_controller_->GetSessionLifecycle() ==
      SessionLifecycle::kFinished) {
    session_controller_->GetJournal().Log("TtcHotlConfirmationRejected",
                                          actor::JournalDetailsBuilder()
                                              .Add("reason", "session_finished")
                                              .Build());
    std::move(callback).Run(HotlValidator::Result::kDenied);
    return;
  }
  CHECK(!validator_);
  ++confirmation_id_;
  answer_queued_ = false;
  session_controller_->GetJournal().Log(
      "TtcHotlConfirmationRequested",
      actor::JournalDetailsBuilder()
          .Add("tab_id", args.tab.raw_value())
          .Add("target_bounds", args.target_bounds.ToString())
          .Build());
  validator_ = CreateValidator(
      base::BindOnce(&HotlManager::OnConfirmationResolved,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
  for (HotlObserver& observer : observers_) {
    observer.OnHotlConfirmationRequested(args);
    // Observers must not synchronously resolve or cancel the confirmation.
    CHECK(HasPendingConfirmation());
  }
}

void HotlManager::AnswerConfirmationAsync(bool approved) {
  if (!validator_ || answer_queued_) {
    return;
  }
  answer_queued_ = true;
  validator_->StopListening();
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&HotlManager::AnswerConfirmation,
                                weak_ptr_factory_.GetWeakPtr(),
                                confirmation_id_, approved));
}

void HotlManager::OnSessionLifecycleChanged(SessionLifecycle lifecycle) {
  if (lifecycle == SessionLifecycle::kFinished) {
    CancelPendingConfirmation("session_finished");
  }
}

void HotlManager::OnToolExecutionCompleted(const std::string& tool_name,
                                           const base::DictValue& arguments,
                                           const ToolResponse& response) {
  // A kExecutorBusy response means ToolController rejected an overlapping batch
  // without running it because another call is still in flight.
  if (!response.Ok() &&
      response.error().code == actor::mojom::ActionResultCode::kExecutorBusy) {
    return;
  }
  CancelPendingConfirmation("tool_completed");
}

void HotlManager::SetValidatorFactoryForTesting(ValidatorFactory factory) {
  CancelPendingConfirmation("replaced_for_testing");
  validator_factory_for_testing_ = std::move(factory);
}

std::unique_ptr<HotlValidator> HotlManager::CreateValidator(
    HotlValidator::ResultCallback callback) {
  if (validator_factory_for_testing_) {
    return validator_factory_for_testing_.Run(
        *conversation_, session_controller_->GetJournal(), std::move(callback));
  }
  std::optional<HotlValidator::RecognizerOptions> recognizer_options;
#if BUILDFLAG(ENABLE_SPEECH_SERVICE)
  recognizer_options = hotl::MaybeCreateSodaRecognizerOptions(
      CHECK_DEREF(session_controller_->GetProfile()), *conversation_);
#endif
  return std::make_unique<HotlValidator>(session_controller_->GetJournal(),
                                         std::move(callback),
                                         std::move(recognizer_options));
}

void HotlManager::AnswerConfirmation(uint64_t confirmation_id, bool approved) {
  if (!validator_ || confirmation_id_ != confirmation_id) {
    return;
  }
  validator_->Answer(approved);
}

void HotlManager::OnConfirmationResolved(HotlValidator::ResultCallback callback,
                                         HotlValidator::Result result) {
  answer_queued_ = false;
  validator_.reset();
  observers_.Notify(&HotlObserver::OnHotlConfirmationEnded);
  std::move(callback).Run(result);
}

void HotlManager::CancelPendingConfirmation(std::string_view reason) {
  if (!validator_) {
    return;
  }
  answer_queued_ = false;
  session_controller_->GetJournal().Log(
      "TtcHotlConfirmationCancelled",
      actor::JournalDetailsBuilder().Add("reason", reason).Build());
  validator_.reset();
  observers_.Notify(&HotlObserver::OnHotlConfirmationEnded);
}

}  // namespace ttc

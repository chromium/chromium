// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_HOTL_HOTL_MANAGER_H_
#define CHROME_BROWSER_TTC_CORE_HOTL_HOTL_MANAGER_H_

#include <stdint.h>

#include <memory>
#include <string>
#include <string_view>

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/scoped_observation.h"
#include "base/values.h"
#include "chrome/browser/ttc/core/hotl/hotl_confirmation_args.h"
#include "chrome/browser/ttc/core/hotl/hotl_observer.h"
#include "chrome/browser/ttc/core/hotl/hotl_validator.h"
#include "chrome/browser/ttc/core/session_controller.h"
#include "chrome/browser/ttc/core/states.h"

namespace ttc {

class Conversation;
class SessionJournal;
class ToolResponse;

// Owns Human-on-the-Loop (HOTL) confirmation state and its observer list for
// one TTC session.
class HotlManager : public SessionController::Observer {
 public:
  using ValidatorFactory =
      base::RepeatingCallback<std::unique_ptr<HotlValidator>(
          Conversation&,
          SessionJournal&,
          HotlValidator::ResultCallback)>;

  HotlManager(SessionController& session_controller,
              Conversation& conversation);
  HotlManager(const HotlManager&) = delete;
  HotlManager& operator=(const HotlManager&) = delete;
  ~HotlManager() override;

  void AddObserver(HotlObserver* observer);
  void RemoveObserver(HotlObserver* observer);

  // Asks the user to confirm `args` before an action runs, and invokes
  // `callback` with the outcome. Must not be called while another confirmation
  // is pending.
  void RequestConfirmation(const HotlConfirmationArgs& args,
                           HotlValidator::ResultCallback callback);

  // Resolves the pending confirmation asynchronously. Stops speech listening
  // immediately and ignores subsequent calls until a new confirmation starts.
  void AnswerConfirmationAsync(bool approved);

  bool HasPendingConfirmation() const { return validator_ != nullptr; }

  void SetValidatorFactoryForTesting(ValidatorFactory factory);

 private:
  // SessionController::Observer:
  void OnSessionLifecycleChanged(SessionLifecycle lifecycle) override;
  void OnToolExecutionCompleted(const std::string& tool_name,
                                const base::DictValue& arguments,
                                const ToolResponse& response) override;

  std::unique_ptr<HotlValidator> CreateValidator(
      HotlValidator::ResultCallback callback);
  void AnswerConfirmation(uint64_t confirmation_id, bool approved);
  void OnConfirmationResolved(HotlValidator::ResultCallback callback,
                              HotlValidator::Outcome outcome);
  void CancelPendingConfirmation(std::string_view reason);

  const raw_ref<SessionController> session_controller_;
  const raw_ref<Conversation> conversation_;

  base::ObserverList<HotlObserver> observers_;

  ValidatorFactory validator_factory_for_testing_;
  std::unique_ptr<HotlValidator> validator_;
  uint64_t confirmation_id_ = 0;
  bool answer_queued_ = false;

  base::ScopedObservation<SessionController, SessionController::Observer>
      session_observation_{this};
  base::WeakPtrFactory<HotlManager> weak_ptr_factory_{this};
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_HOTL_HOTL_MANAGER_H_

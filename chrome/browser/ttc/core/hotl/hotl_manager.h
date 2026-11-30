// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_HOTL_HOTL_MANAGER_H_
#define CHROME_BROWSER_TTC_CORE_HOTL_HOTL_MANAGER_H_

#include <stdint.h>

#include <memory>
#include <string_view>

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/types/pass_key.h"
#include "chrome/browser/ttc/core/hotl/hotl_confirmation_args.h"
#include "chrome/browser/ttc/core/hotl/hotl_validator.h"

namespace ttc {

class Conversation;
class SessionControllerImpl;
class SessionJournal;
class ToolResponse;

// Owns Human-on-the-Loop (HOTL) confirmation state for one TTC session.
class HotlManager {
 public:
  using ValidatorFactory =
      base::RepeatingCallback<std::unique_ptr<HotlValidator>(
          Conversation&,
          SessionJournal&,
          HotlValidator::ResultCallback)>;

  explicit HotlManager(SessionControllerImpl& session_controller);
  HotlManager(const HotlManager&) = delete;
  HotlManager& operator=(const HotlManager&) = delete;
  ~HotlManager();

  // Asks the user to confirm `args` before an action runs, and invokes
  // `callback` with the outcome. Must not be called while another confirmation
  // is pending.
  void RequestConfirmation(const HotlConfirmationArgs& args,
                           HotlValidator::ResultCallback callback);

  // Resolves the pending confirmation asynchronously. Does nothing if no
  // confirmation is pending.
  void AnswerConfirmationAsync(bool approved);

  bool HasPendingConfirmation() const { return validator_ != nullptr; }

  void OnSessionFinished(base::PassKey<SessionControllerImpl>);
  void OnToolExecutionCompleted(base::PassKey<SessionControllerImpl>,
                                const ToolResponse& response);

  void SetValidatorFactoryForTesting(ValidatorFactory factory);

 private:
  std::unique_ptr<HotlValidator> CreateValidator(
      HotlValidator::ResultCallback callback);
  void AnswerConfirmation(uint64_t confirmation_id, bool approved);
  void OnConfirmationResolved(HotlValidator::ResultCallback callback,
                              HotlValidator::Result result);
  void CancelPendingConfirmation(std::string_view reason);

  const raw_ref<SessionControllerImpl> session_controller_;

  ValidatorFactory validator_factory_for_testing_;
  std::unique_ptr<HotlValidator> validator_;
  uint64_t confirmation_id_ = 0;

  base::WeakPtrFactory<HotlManager> weak_ptr_factory_{this};
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_HOTL_HOTL_MANAGER_H_

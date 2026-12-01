// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_PAGE_ACTION_CHIP_SELECTOR_H_
#define CHROME_BROWSER_UI_PAGE_ACTION_CHIP_SELECTOR_H_

#include <memory>
#include <optional>
#include <set>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "components/user_education/product_messaging/product_messaging_controller.h"
#include "components/user_education/product_messaging/product_messaging_types.h"
#include "ui/actions/action_id.h"

namespace page_actions {

struct SuggestionChipConfig;
struct AnchoredMessageConfig;
enum class PageActionPriorityCategory;

// ChipSelector is an interface for the logic handling showing and hiding of
// suggestion chips and anchored messages.
class ChipSelector {
 public:
  ChipSelector() = default;
  virtual ~ChipSelector() = default;
  virtual void RequestChipShow(actions::ActionId page_action_id,
                               const SuggestionChipConfig& config) = 0;
  virtual void RequestChipHide(actions::ActionId page_action_id) = 0;
  virtual void RequestAnchoredMessageShow(
      actions::ActionId page_action_id,
      const AnchoredMessageConfig& config) = 0;
  virtual void RequestAnchoredMessageHide(actions::ActionId page_action_id) = 0;
  virtual void OnTabActiveChanged(bool is_tab_active) = 0;
  virtual void DowngradeQueuedAnchoredMessageRequests() = 0;
  virtual void ReevaluateAfterSuppressionChange() = 0;
};

// CreateChipSelector returns the appropriate implementation of the
// ChipSelector. The choice will be controlled by a Finch flag.
std::unique_ptr<ChipSelector> CreateChipSelector(
    base::RepeatingCallback<bool(actions::ActionId)> is_suppressed_callback,
    base::RepeatingCallback<void(actions::ActionId,
                                 const SuggestionChipConfig&)>
        show_chip_callback,
    base::RepeatingCallback<void(actions::ActionId)> hide_chip_callback,
    base::RepeatingCallback<void(actions::ActionId,
                                 const AnchoredMessageConfig&)>
        show_anchored_message_callback,
    base::RepeatingCallback<void(actions::ActionId)>
        hide_anchored_message_callback,
    user_education::ProductMessagingController* product_messaging_controller =
        nullptr);

namespace internal {

// The default implementation of the ChipSelector, which accepts all
// show and hide requests for suggestion chips and implements a FIFO queue for
// anchored messages. Also ensures exactly one of suggestion chip and/or
// anchored message is shown for a given page action. Ignores the priority level
// of chips and anchored messages.
class DefaultChipSelector : public ChipSelector {
 public:
  DefaultChipSelector(
      base::RepeatingCallback<void(actions::ActionId,
                                   const SuggestionChipConfig&)>
          show_chip_callback,
      base::RepeatingCallback<void(actions::ActionId)> hide_chip_callback,
      base::RepeatingCallback<void(actions::ActionId,
                                   const AnchoredMessageConfig&)>
          show_anchored_message_callback,
      base::RepeatingCallback<void(actions::ActionId)>
          hide_anchored_message_callback);
  ~DefaultChipSelector() override;

  // ChipSelector:
  void RequestChipShow(actions::ActionId page_action_id,
                       const SuggestionChipConfig& config) override;
  void RequestChipHide(actions::ActionId page_action_id) override;
  void RequestAnchoredMessageShow(actions::ActionId page_action_id,
                                  const AnchoredMessageConfig& config) override;
  void RequestAnchoredMessageHide(actions::ActionId page_action_id) override;
  void OnTabActiveChanged(bool is_tab_active) override;
  void DowngradeQueuedAnchoredMessageRequests() override;
  void ReevaluateAfterSuppressionChange() override;

 private:
  const base::RepeatingCallback<void(actions::ActionId,
                                     const SuggestionChipConfig&)>
      show_chip_callback_;
  const base::RepeatingCallback<void(actions::ActionId)> hide_chip_callback_;
  const base::RepeatingCallback<void(actions::ActionId,
                                     const AnchoredMessageConfig&)>
      show_anchored_message_callback_;
  const base::RepeatingCallback<void(actions::ActionId)>
      hide_anchored_message_callback_;
  std::set<actions::ActionId> active_chips_;
  std::vector<actions::ActionId> anchored_message_queue_;
};

// Priority based ChipSelector implementation. For priorities other than
// security/trust/permissions, only allows a single anchored message or
// suggestion chip to be shown. For security/trust/permissions, allows a single
// anchored message and any number of suggestion chips.
//
// Prioritization logic:
// * Higher priority suggestion chips / anchored messages always win
// * At every level except security/trust/permissions, a single suggestion chip
// or anchored message can be shown at once with first one to request winning
// * At security/trust/permissions, we can show any number of suggestion chips
// and at most one anchored message, with any further anchored message requests
// downgraded to suggestion chips if one is already showing
class PriorityChipSelector : public ChipSelector {
 public:
  static constexpr base::TimeDelta kPmcTimeout = base::Seconds(10);

  DECLARE_CLASS_PRODUCT_MESSAGE_KEY(
      kAnchoredMessageId,
      user_education::ProductMessageType::kAnchoredMessage);

  PriorityChipSelector(
      base::RepeatingCallback<bool(actions::ActionId)> is_suppressed_callback,
      base::RepeatingCallback<void(actions::ActionId,
                                   const SuggestionChipConfig&)>
          show_chip_callback,
      base::RepeatingCallback<void(actions::ActionId)> hide_chip_callback,
      base::RepeatingCallback<void(actions::ActionId,
                                   const AnchoredMessageConfig&)>
          show_anchored_message_callback,
      base::RepeatingCallback<void(actions::ActionId)>
          hide_anchored_message_callback,
      user_education::ProductMessagingController* product_messaging_controller =
          nullptr);
  ~PriorityChipSelector() override;

  // ChipSelector:
  void RequestChipShow(actions::ActionId page_action_id,
                       const SuggestionChipConfig& config) override;
  void RequestChipHide(actions::ActionId page_action_id) override;
  void RequestAnchoredMessageShow(actions::ActionId page_action_id,
                                  const AnchoredMessageConfig& config) override;
  void RequestAnchoredMessageHide(actions::ActionId page_action_id) override;
  void OnTabActiveChanged(bool is_tab_active) override;
  void DowngradeQueuedAnchoredMessageRequests() override;
  void ReevaluateAfterSuppressionChange() override;

 private:
  struct PendingAnchoredMessage;

  void ReevaluateAfterChange();
  void HideChip(actions::ActionId page_action_id);

  void HideAllActive();
  void MaybeResetActivePriority();
  bool IsPendingAnchoredMessage(actions::ActionId page_action_id) const;
  bool IsActiveOrPendingAnchoredMessage(actions::ActionId page_action_id) const;
  void ShowChip(actions::ActionId page_action_id,
                const SuggestionChipConfig& config);
  void ShowAnchoredMessage(actions::ActionId page_action_id,
                           const AnchoredMessageConfig& config);
  bool ShouldUsePmc(const AnchoredMessageConfig& config) const;
  void MaybeShowOrQueueAnchoredMessage(actions::ActionId page_action_id,
                                       const AnchoredMessageConfig& config);
  void QueueAnchoredMessage(actions::ActionId page_action_id,
                            const AnchoredMessageConfig& config);
  void CancelPendingAnchoredMessage();
  void OnPmcPermissionGranted(actions::ActionId page_action_id,
                              user_education::ProductMessagingHandle handle);
  void OnPmcTimeout(actions::ActionId page_action_id);

  const base::RepeatingCallback<bool(actions::ActionId)>
      is_suppressed_callback_;
  const base::RepeatingCallback<void(actions::ActionId,
                                     const SuggestionChipConfig&)>
      show_chip_callback_;
  const base::RepeatingCallback<void(actions::ActionId)> hide_chip_callback_;
  const base::RepeatingCallback<void(actions::ActionId,
                                     const AnchoredMessageConfig&)>
      show_anchored_message_callback_;
  const base::RepeatingCallback<void(actions::ActionId)>
      hide_anchored_message_callback_;
  bool is_tab_active_ = true;
  const raw_ptr<user_education::ProductMessagingController>
      product_messaging_controller_;
  std::set<actions::ActionId> active_chips_;
  // Chips that were requested to show, but might not have succeeded due to
  // priority. This is in the order they were requested, since that's part of
  // their priority.
  std::vector<std::pair<actions::ActionId, SuggestionChipConfig>>
      requested_chips_;
  std::optional<actions::ActionId> active_anchored_message_;
  std::optional<PageActionPriorityCategory> active_priority_;

  std::unique_ptr<PendingAnchoredMessage> pending_anchored_message_;
  base::OneShotTimer pmc_timeout_timer_;
  user_education::ProductMessagingHandle pmc_handle_;

  base::WeakPtrFactory<PriorityChipSelector> weak_ptr_factory_{this};
};
}  // namespace internal

}  // namespace page_actions

#endif  // CHROME_BROWSER_UI_PAGE_ACTION_CHIP_SELECTOR_H_

// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ASH_LOGIN_UI_PIN_STATUS_MESSAGE_VIEW_H_
#define ASH_LOGIN_UI_PIN_STATUS_MESSAGE_VIEW_H_

#include <string_view>

#include "ash/ash_export.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "components/account_id/account_id.h"
#include "ui/views/controls/label.h"
#include "ui/views/view.h"

namespace ash {

// The message that can be shown to the user when the PIN is soft-locked.
class PinStatusMessageView : public views::View {
 public:
  class ASH_EXPORT TestApi {
   public:
    explicit TestApi(PinStatusMessageView* view);
    ~TestApi();

    std::u16string_view GetPinStatusMessageContent() const;

   private:
    const raw_ptr<PinStatusMessageView> view_;
  };

  using OnPinUnlock = base::RepeatingCallback<void(const AccountId&)>;

  explicit PinStatusMessageView(OnPinUnlock on_pin_unlocked);

  PinStatusMessageView(const PinStatusMessageView&) = delete;
  PinStatusMessageView& operator=(const PinStatusMessageView&) = delete;

  ~PinStatusMessageView() override;

  // Set the relevant PIN information (account ID, pin available time, if pin
  // the only auth factor) to be shown in the message. Does not run
  // `on_pin_unlock_` synchronously, even if `available_at` is in the past.
  void SetPinInfo(const AccountId& user,
                  base::Time available_at,
                  bool is_pin_only);

  // views::View:
  void RequestFocus() override;

 private:
  // Called periodically while the PIN is locked. Refreshes the message, or
  // reports that the PIN is available again.
  void UpdateUI();

  // Shows the latest remaining time in the message.
  void UpdateMessage();

  raw_ptr<views::Label> message_;

  OnPinUnlock on_pin_unlock_;
  AccountId user_;
  bool is_pin_only_;
  base::Time available_at_;
  base::MetronomeTimer timer_;
};

}  // namespace ash

#endif  // ASH_LOGIN_UI_PIN_STATUS_MESSAGE_VIEW_H_

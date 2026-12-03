// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/login/screens/family_link_notice_screen.h"

#include <string_view>

#include "base/check_deref.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ash/login/wizard_context.h"
#include "chrome/browser/ui/webui/ash/login/family_link_notice_screen_handler.h"
#include "chromeos/ash/components/osauth/public/auth_session_storage.h"
#include "components/user_manager/user.h"
#include "google_apis/gaia/gaia_auth_util.h"

namespace ash {
namespace {

constexpr char kUserActionContinue[] = "continue";

}  // namespace

std::string FamilyLinkNoticeScreen::GetResultString(Result result) {
  // LINT.IfChange(UsageMetrics)
  switch (result) {
    case Result::kDone:
      return "Done";
    case Result::kSkipped:
      return BaseScreen::kNotApplicable;
  }
  // LINT.ThenChange(//tools/metrics/histograms/metadata/oobe/histograms.xml)
}

FamilyLinkNoticeScreen::FamilyLinkNoticeScreen(
    base::WeakPtr<FamilyLinkNoticeView> view,
    const ScreenExitCallback& exit_callback)
    : BaseScreen(FamilyLinkNoticeView::kScreenId, OobeScreenPriority::DEFAULT),
      view_(std::move(view)),
      exit_callback_(exit_callback) {}

FamilyLinkNoticeScreen::~FamilyLinkNoticeScreen() = default;

bool FamilyLinkNoticeScreen::MaybeSkip(WizardContext& context) {
  if (!context.skip_post_login_screens_for_tests && context.sign_in_as_child &&
      !CHECK_DEREF(context.onboarding_user.get()).IsChild()) {
    return false;
  }
  exit_callback_.Run(Result::kSkipped);
  return true;
}

void FamilyLinkNoticeScreen::ShowImpl() {
  if (!view_)
    return;
  const user_manager::User& user =
      CHECK_DEREF(context()->onboarding_user.get());
  // The policy status is known by post-login OOBE. If it isn't, show the
  // unmanaged notice, matching ProfileUserManagerController's default.
  if (user.is_managed().value_or(false) && !user.IsChild()) {
    std::string display_email = user.GetDisplayEmail();
    view_->SetDisplayEmail(display_email);
    view_->SetDomain(gaia::ExtractDomainName(display_email));
  } else {
    view_->SetIsNewGaiaAccount(context()->is_child_gaia_account_new);
  }
  view_->Show();

  if (context()->extra_factors_token) {
    session_refresher_ = AuthSessionStorage::Get()->KeepAlive(
        context()->extra_factors_token.value());
  }
}

void FamilyLinkNoticeScreen::HideImpl() {
  session_refresher_.reset();
}

void FamilyLinkNoticeScreen::OnUserAction(const base::ListValue& args) {
  std::string_view action_id = args[0].GetStr();
  if (action_id == kUserActionContinue) {
    exit_callback_.Run(Result::kDone);
  } else {
    BaseScreen::OnUserAction(args);
  }
}

}  // namespace ash

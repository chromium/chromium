// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/supervised_user/core/browser/supervised_user_error_page.h"

#include <string>

#include "base/check.h"
#include "base/i18n/language_tag.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/types/optional_ref.h"
#include "base/values.h"
#include "components/grit/components_resources.h"
#include "components/security_interstitials/core/utils.h"
#include "components/signin/public/base/avatar_icon_util.h"
#include "components/strings/grit/components_strings.h"
#include "components/supervised_user/core/browser/custodian.h"
#include "components/supervised_user/core/common/features.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/webui/jstemplate_builder.h"
#include "ui/base/webui/web_ui_util.h"
#include "url/gurl.h"

namespace supervised_user {

namespace {

static const int kAvatarSize1x = 36;
static const int kAvatarSize2x = 72;

std::string BuildAvatarImageUrl(const std::string& url, int size) {
  GURL gurl(url);
  if (!gurl.is_valid()) {
    return url;
  }

  GURL to_return =
      signin::GetAvatarImageURLWithOptions(gurl, size, /*no_silhouette=*/false);
  return to_return.spec();
}

}  //  namespace

int GetInterstitialMessageID(FilteringBehaviorReason reason) {
  // For the V3 interstitial, the filtering reason is included in the
  // interstitial message.
  switch (reason) {
    case FilteringBehaviorReason::DEFAULT:
      return IDS_SUPERVISED_USER_INTERSTITIAL_MESSAGE_BLOCK_ALL;
    case FilteringBehaviorReason::ASYNC_CHECKER:
      return IDS_SUPERVISED_USER_INTERSTITIAL_MESSAGE_SAFE_SITES;
    case FilteringBehaviorReason::MANUAL:
      return IDS_SUPERVISED_USER_INTERSTITIAL_MESSAGE_MANUAL;
    case FilteringBehaviorReason::FILTER_DISABLED:
      NOTREACHED() << "When filtering is disabled, nothing is blocked";
  }
}

#if BUILDFLAG(IS_ANDROID)
std::string BuildErrorPageHtmlWithoutApprovals(
    const GURL& url,
    const base::i18n::LanguageTag& app_locale) {
  base::DictValue load_time_data;
  load_time_data.Set("blockPageTitle",
                     l10n_util::GetStringUTF8(IDS_BLOCK_INTERSTITIAL_TITLE));
  load_time_data.Set("blockPageHeader",
                     l10n_util::GetStringUTF8(IDS_BLOCK_INTERSTITIAL_TITLE));
  load_time_data.Set("blockPageMessage",
                     l10n_util::FormatString(
                         l10n_util::GetStringUTF16(IDS_NO_APPROVALS_MESSAGE),
                         {base::UTF8ToUTF16(url.GetHost())}, nullptr));
  load_time_data.Set("learnMore", l10n_util::GetStringUTF8(
                                      IDS_NO_APPROVALS_LEARN_MORE_BUTTON));
  load_time_data.Set("backButton",
                     l10n_util::GetStringUTF8(IDS_NO_APPROVALS_BACK_BUTTON));

  webui::SetLoadTimeDataDefaults(app_locale, &load_time_data);

  std::string html =
      ui::ResourceBundle::GetSharedInstance().LoadDataResourceString(
          IDR_SUPERVISED_USER_BLOCK_INTERSTITIAL_NO_APPROVALS_HTML);
  webui::AppendWebUiCssTextDefaults(&html);
  std::string error_html = webui::GetI18nTemplateHtml(html, load_time_data);
  return error_html;
}
#endif  // BUILDFLAG(IS_ANDROID)

std::string BuildErrorPageHtmlWithApprovals(
    AllowAccessRequests allow_access_requests,
    base::optional_ref<const Custodian> custodian,
    base::optional_ref<const Custodian> second_custodian,
    const base::i18n::LanguageTag& app_locale,
    const ErrorPageOptions& options) {
  base::DictValue load_time_data;
  load_time_data.Set("blockPageTitle",
                     l10n_util::GetStringUTF8(IDS_BLOCK_INTERSTITIAL_TITLE));
  load_time_data.Set("allowAccessRequests", allow_access_requests.value());

  if (custodian.has_value()) {
    load_time_data.Set("custodianName", custodian->name());
    load_time_data.Set("custodianEmail", custodian->email_address());
    load_time_data.Set(
        "avatarURL1x",
        BuildAvatarImageUrl(custodian->profile_image_url(), kAvatarSize1x));
    load_time_data.Set(
        "avatarURL2x",
        BuildAvatarImageUrl(custodian->profile_image_url(), kAvatarSize2x));
  } else {
    // empty custodianName denotes no custodian, see:
    // components/supervised_user/core/browser/resources/supervised_user_block_interstitial_v3.js
    load_time_data.Set("custodianName", "");
  }

  if (second_custodian.has_value()) {
    load_time_data.Set("secondCustodianName", second_custodian->name());
    load_time_data.Set("secondCustodianEmail",
                       second_custodian->email_address());
    load_time_data.Set(
        "secondAvatarURL1x",
        BuildAvatarImageUrl(second_custodian->profile_image_url(),
                            kAvatarSize1x));
    load_time_data.Set(
        "secondAvatarURL2x",
        BuildAvatarImageUrl(second_custodian->profile_image_url(),
                            kAvatarSize2x));
  } else {
    // empty secondCustodianName denotes no second custodian, see:
    // components/supervised_user/core/browser/resources/supervised_user_block_interstitial_v3.js
    load_time_data.Set("secondCustodianName", "");
  }

  load_time_data.Set("alreadySentRemoteRequest",
                     options.already_sent_remote_request);
  load_time_data.Set("isMainFrame", options.is_main_frame);

  bool local_web_approvals_enabled =
      options.is_local_web_approvals_supported &&
      ((options.is_main_frame &&
        supervised_user::IsLocalWebApprovalsEnabled()) ||
       (!options.is_main_frame &&
        supervised_user::IsLocalWebApprovalsEnabledForSubframes()));
  load_time_data.Set("isLocalWebApprovalsEnabled", local_web_approvals_enabled);

  std::string block_page_header;
  std::string block_page_message;
  if (allow_access_requests.value()) {
    block_page_header =
        l10n_util::GetStringUTF8(IDS_CHILD_BLOCK_INTERSTITIAL_HEADER);
    block_page_message =
        l10n_util::GetStringUTF8(GetInterstitialMessageID(options.reason));
  } else {
    block_page_header = l10n_util::GetStringUTF8(
        IDS_BLOCK_INTERSTITIAL_HEADER_ACCESS_REQUESTS_DISABLED);
  }

  load_time_data.Set("blockPageHeader", block_page_header);
  load_time_data.Set("blockPageMessage", block_page_message);

  load_time_data.Set(
      "remoteApprovalsButton",
      l10n_util::GetStringUTF8(IDS_BLOCK_INTERSTITIAL_ASK_IN_A_MESSAGE_BUTTON));
  load_time_data.Set("backButton",
                     l10n_util::GetStringUTF8(IDS_REQUEST_SENT_OK));

  load_time_data.Set(
      "localApprovalsButton",
      l10n_util::GetStringUTF8(IDS_BLOCK_INTERSTITIAL_ASK_IN_PERSON_BUTTON));
  load_time_data.Set("localApprovalsRemoteRequestSentButton",
                     l10n_util::GetStringUTF8(
                         IDS_BLOCK_INTERSTITIAL_ASK_IN_PERSON_INSTEAD_BUTTON));

  std::string request_sent_message;
  std::string request_failed_message;
  std::string request_sent_description;
  request_sent_message = l10n_util::GetStringUTF8(
      IDS_CHILD_BLOCK_INTERSTITIAL_WAITING_APPROVAL_MESSAGE);
  request_sent_description = l10n_util::GetStringUTF8(
      !second_custodian.has_value()
          ? IDS_CHILD_BLOCK_INTERSTITIAL_WAITING_APPROVAL_DESCRIPTION_SINGLE_PARENT
          : IDS_CHILD_BLOCK_INTERSTITIAL_WAITING_APPROVAL_DESCRIPTION_MULTI_PARENT);
  request_failed_message = l10n_util::GetStringUTF8(
      !second_custodian.has_value()
          ? IDS_CHILD_BLOCK_INTERSTITIAL_REQUEST_FAILED_MESSAGE_SINGLE_PARENT
          : IDS_CHILD_BLOCK_INTERSTITIAL_REQUEST_FAILED_MESSAGE_MULTI_PARENT);

  load_time_data.Set("requestSentMessage", std::move(request_sent_message));
  load_time_data.Set("requestSentDescription",
                     std::move(request_sent_description));
  load_time_data.Set("requestFailedMessage", std::move(request_failed_message));
  webui::SetLoadTimeDataDefaults(app_locale, &load_time_data);

  if (options.ios_font_size_multiplier) {
    security_interstitials::AdjustFontSize(
        load_time_data, options.ios_font_size_multiplier.value());
  }

  std::string html =
      ui::ResourceBundle::GetSharedInstance().LoadDataResourceString(
          IDR_SUPERVISED_USER_BLOCK_INTERSTITIAL_V3_HTML);
  webui::AppendWebUiCssTextDefaults(&html);
  std::string error_html = webui::GetI18nTemplateHtml(html, load_time_data);
  return error_html;
}

}  //  namespace supervised_user

// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/base/signin_metrics.h"

#include <limits.h>

#include <string_view>

#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/metrics/profile_metrics_service.h"

namespace signin_metrics {

namespace {

std::string_view GetPromoActionHistogramSuffix(PromoAction promo_action) {
  switch (promo_action) {
    case PromoAction::PROMO_ACTION_WITH_DEFAULT:
      return ".WithDefault";
    case PromoAction::PROMO_ACTION_NEW_ACCOUNT_NO_EXISTING_ACCOUNT:
      return ".NewAccountNoExistingAccount";
    case PromoAction::PROMO_ACTION_NEW_ACCOUNT_EXISTING_ACCOUNT:
    case PromoAction::PROMO_ACTION_NOT_DEFAULT:
      NOTIMPLEMENTED()
          << "Those promo actions have no histogram equivalent yet, you need "
             "to implement the histogram and return the correct histogram "
             "suffix.";
      return "NOT IMPLEMENTED";
    case PromoAction::PROMO_ACTION_NO_SIGNIN_PROMO:
      NOTREACHED() << "No signin promo should not record metrics.";
  }
}

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
std::string_view WebSigninLoadingDurationResultToHistogramSuffix(
    WebSigninLoadingDurationResult result) {
  switch (result) {
    case WebSigninLoadingDurationResult::kSuccess:
      return "Success";
    case WebSigninLoadingDurationResult::kAuthError:
      return "AuthError";
    case WebSigninLoadingDurationResult::kOtherError:
      return "OtherError";
    case WebSigninLoadingDurationResult::kAborted:
      return "Aborted";
  }
  NOTREACHED();
}
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_IOS)
std::string_view ReauthFlowEventToHistogramSuffix(ReauthFlowEvent event) {
  switch (event) {
    case ReauthFlowEvent::kStarted:
      return ".Started";
    case ReauthFlowEvent::kCompleted:
      return ".Completed";
    case ReauthFlowEvent::kError:
      return ".Error";
    case ReauthFlowEvent::kCancelled:
      return ".Cancelled";
    case ReauthFlowEvent::kInterrupted:
      return ".Interrupted";
  }
}
#endif  // BUILDFLAG(IS_IOS)

// Returns the histogram suffix of the Signin.SigninFunnel histogram for
// `access_point`, or an empty string if the funnel is not supported for
// `access_point`.
// LINT.IfChange(GetSigninFunnelAccessPointName)
std::string_view GetSigninFunnelAccessPointName(AccessPoint access_point) {
  switch (access_point) {
    case AccessPoint::kStartPage:
      return "StartPage";
    case AccessPoint::kFullscreenSigninPromo:
      return "FullscreenSigninPromo";
    case AccessPoint::kForcedSignin:
      return "ForcedSignin";
    case AccessPoint::kDeepLinkDefault:
      return "DeepLinkDefault";
    case AccessPoint::kCollaborationJoinTabGroup:
      return "CollaborationJoinTabGroup";
    case AccessPoint::kBookmarkManager:
      return "BookmarkManager";
    case AccessPoint::kNtpFeedTopPromo:
      return "NtpFeedTopPromo";
    case AccessPoint::kRecentTabs:
      return "RecentTabs";
    case AccessPoint::kSettingsAutofillAndPasswords:
      return "SettingsAutofillAndPasswords";
    case AccessPoint::kSettings:
      return "Settings";
    case AccessPoint::kExtensions:
      return "Extensions";
    case AccessPoint::kWebSignin:
      return "WebSignin";
    case AccessPoint::kSafetyCheck:
      return "SafetyCheck";
    case AccessPoint::kSendTabToSelfPromo:
      return "SendTabToSelfPromo";
    case AccessPoint::kNtpSignedOutIcon:
      return "NtpSignedOutIcon";
    case AccessPoint::kNtpFeedCardMenuPromo:
      return "NtpFeedCardMenuPromo";
    case AccessPoint::kNtpFeedBottomPromo:
      return "NtpFeedBottomPromo";
    case AccessPoint::kSetUpList:
      return "SetUpList";
    case AccessPoint::kCctAccountMismatchNotification:
      return "CctAccountMismatchNotification";
    case AccessPoint::kCollaborationShareTabGroup:
      return "CollaborationShareTabGroup";
    case AccessPoint::kGlicLaunchButton:
      return "GlicLaunchButton";
    case AccessPoint::kCollaborationLeaveOrDeleteTabGroup:
      return "CollaborationLeaveOrDeleteTabGroup";
    case AccessPoint::kHistorySyncEducationalTip:
      return "HistorySyncEducationalTip";
    case AccessPoint::kAccountMenuSignedOutState:
      return "AccountMenuSignedOutState";
    case AccessPoint::kHistoryPage:
      return "HistoryPage";
    case AccessPoint::kTipsNotification:
      return "TipsNotification";
    case AccessPoint::kEnterpriseProxy:
      return "EnterpriseProxy";
    case AccessPoint::kTtcEntryPoint:
      return "TtcEntryPoint";
    default:
      return std::string_view();
  }
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/signin/histograms.xml:SigninFunnelAccessPoints)

}  // namespace

std::optional<AccessPoint> AccessPointFromInt(int value) {
  AccessPoint access_point = static_cast<AccessPoint>(value);
  switch (access_point) {
    case AccessPoint::kStartPage:
    case AccessPoint::kMenu:
    case AccessPoint::kSettings:
    case AccessPoint::kExtensionInstallBubble:
    case AccessPoint::kExtensions:
    case AccessPoint::kBookmarkBubble:
    case AccessPoint::kBookmarkManager:
    case AccessPoint::kUserManager:
    case AccessPoint::kFullscreenSigninPromo:
    case AccessPoint::kRecentTabs:
    case AccessPoint::kPasswordBubble:
    case AccessPoint::kAutofillDropdown:
    case AccessPoint::kResigninInfobar:
    case AccessPoint::kMachineLogon:
    case AccessPoint::kForcedSignin:
    case AccessPoint::kWebSignin:
    case AccessPoint::kSafetyCheck:
    case AccessPoint::kSigninInterceptFirstRunExperience:
    case AccessPoint::kSendTabToSelfPromo:
    case AccessPoint::kNtpFeedTopPromo:
    case AccessPoint::kSettingsSyncOffRow:
    case AccessPoint::kPostDeviceRestoreSigninPromo:
    case AccessPoint::kPostDeviceRestoreBackgroundSignin:
    case AccessPoint::kNtpSignedOutIcon:
    case AccessPoint::kNtpFeedCardMenuPromo:
    case AccessPoint::kNtpFeedBottomPromo:
    case AccessPoint::kDesktopSigninManager:
    case AccessPoint::kForYouFre:
    case AccessPoint::kCreatorFeedFollow:
    case AccessPoint::kReadingList:
    case AccessPoint::kAccountConsistencyService:
    case AccessPoint::kSetUpList:
    case AccessPoint::kSaveToPhotosIos:
    case AccessPoint::kChromeSigninInterceptBubble:
    case AccessPoint::kRestorePrimaryAccountOnProfileLoad:
    case AccessPoint::kSaveToDriveIos:
    case AccessPoint::kTipsNotification:
    case AccessPoint::kNotificationsOptInScreenContentToggle:
    case AccessPoint::kSigninChoiceRemembered:
    case AccessPoint::kProfileMenuSignoutConfirmationPrompt:
    case AccessPoint::kSettingsSignoutConfirmationPrompt:
    case AccessPoint::kOidcRedirectionInterception:
    case AccessPoint::kWebauthnModalDialog:
    case AccessPoint::kProfileMenuPrimaryButton:
    case AccessPoint::kAccountMenuSwitchAccount:
    case AccessPoint::kProductSpecifications:
    case AccessPoint::kAccountMenuSwitchAccountFailed:
    case AccessPoint::kAddressBubble:
    case AccessPoint::kCctAccountMismatchNotification:
    case AccessPoint::kDriveFilePickerIos:
    case AccessPoint::kCollaborationShareTabGroup:
    case AccessPoint::kGlicLaunchButton:
    case AccessPoint::kIndigo:
    case AccessPoint::kHistoryPage:
    case AccessPoint::kCollaborationJoinTabGroup:
    case AccessPoint::kHistorySyncOptinExpansionPillOnStartup:
    case AccessPoint::kWidget:
    case AccessPoint::kCollaborationLeaveOrDeleteTabGroup:
    case AccessPoint::kHistorySyncEducationalTip:
    case AccessPoint::kManagedProfileAutoSigninIos:
    case AccessPoint::kNonModalSigninPasswordPromo:
    case AccessPoint::kNonModalSigninBookmarkPromo:
    case AccessPoint::kUserManagerWithPrefilledEmail:
    case AccessPoint::kEnterpriseManagementDisclaimerAtStartup:
    case AccessPoint::kEnterpriseManagementDisclaimerAfterBrowserFocus:
    case AccessPoint::kEnterpriseManagementDisclaimerAfterSignin:
    case AccessPoint::kNtpFeaturePromo:
    case AccessPoint::kEnterpriseDialogAfterSigninInterception:
    case AccessPoint::kSettingsYourSavedInfo:
    case AccessPoint::kCredentialExchangeImport:
    case AccessPoint::kSetSyncConsentFromSyncInternals:
    case AccessPoint::kIosChromeWebView:
    case AccessPoint::kAshUserSessionManager:
    case AccessPoint::kAshChromeSessionManager:
    case AccessPoint::kAvatarPillExpandPromo:
    case AccessPoint::kSearchAIModeBubble:
    case AccessPoint::kIosAppBar:
    case AccessPoint::kIosGeminiButtonToolbar:
    case AccessPoint::kIosPageActionMenu:
    case AccessPoint::kSettingsAutofillAndPasswords:
    case AccessPoint::kDeepLinkDefault:
    case AccessPoint::kAgeMismatchSignout:
    case AccessPoint::kOverflowMenu:
    case AccessPoint::kLevelUp:
    case AccessPoint::kSignoutUndoSnackbar:
    case AccessPoint::kComposeboxDriveContextMenuOptionBubble:
    case AccessPoint::kSkills:
    case AccessPoint::kAccountMenuSignedOutState:
    case AccessPoint::kAppSwitcherAISummarization:
    case AccessPoint::kGeminiExternalAppStoreEvent:
    case AccessPoint::kPasswordManagerCard:
    case AccessPoint::kEnterpriseProxy:
    case AccessPoint::kOtherDeviceTabsMenu:
    case AccessPoint::kAccountSwitchingPromo:
    case AccessPoint::kProfileMenuSwitchAccount:
    case AccessPoint::kGeminiMagicStackTip:
    case AccessPoint::kTtcEntryPoint:
    case AccessPoint::kAppSwitcherAISummarizationV2:
    case AccessPoint::kTabsFromOtherDevicesSidePanel:
      return access_point;
  }

  return std::nullopt;
}

// These intermediate macros are necessary when we may emit to different
// histograms from the same logical place in the code. The base histogram macros
// expand in a way that can only work for a single histogram name, so these
// allow a single place in the code to fan out for multiple names.
#define INVESTIGATOR_HISTOGRAM_CUSTOM_COUNTS(name, type, sample, min, max, \
                                             bucket_count)                 \
  switch (type) {                                                          \
    case ReportingType::PERIODIC:                                          \
      UMA_HISTOGRAM_CUSTOM_COUNTS(name "_Periodic", sample, min, max,      \
                                  bucket_count);                           \
      break;                                                               \
    case ReportingType::ON_CHANGE:                                         \
      UMA_HISTOGRAM_CUSTOM_COUNTS(name "_OnChange", sample, min, max,      \
                                  bucket_count);                           \
      break;                                                               \
  }

#define INVESTIGATOR_HISTOGRAM_BOOLEAN(name, type, sample) \
  switch (type) {                                          \
    case ReportingType::PERIODIC:                          \
      UMA_HISTOGRAM_BOOLEAN(name "_Periodic", sample);     \
      break;                                               \
    case ReportingType::ON_CHANGE:                         \
      UMA_HISTOGRAM_BOOLEAN(name "_OnChange", sample);     \
      break;                                               \
  }

#define INVESTIGATOR_HISTOGRAM_ENUMERATION(name, type, sample, boundary_value) \
  switch (type) {                                                              \
    case ReportingType::PERIODIC:                                              \
      UMA_HISTOGRAM_ENUMERATION(name "_Periodic", sample, boundary_value);     \
      break;                                                                   \
    case ReportingType::ON_CHANGE:                                             \
      UMA_HISTOGRAM_ENUMERATION(name "_OnChange", sample, boundary_value);     \
      break;                                                                   \
  }

void LogSigninAccessPointStarted(AccessPoint access_point,
                                 PromoAction promo_action) {
  UMA_HISTOGRAM_ENUMERATION("Signin.SigninStartedAccessPoint", access_point);
  switch (promo_action) {
    case PromoAction::PROMO_ACTION_NO_SIGNIN_PROMO:
      break;
    case PromoAction::PROMO_ACTION_WITH_DEFAULT:
      UMA_HISTOGRAM_ENUMERATION("Signin.SigninStartedAccessPoint.WithDefault",
                                access_point);
      break;
    case PromoAction::PROMO_ACTION_NOT_DEFAULT:
      UMA_HISTOGRAM_ENUMERATION("Signin.SigninStartedAccessPoint.NotDefault",
                                access_point);
      break;
    case PromoAction::PROMO_ACTION_NEW_ACCOUNT_NO_EXISTING_ACCOUNT:
      UMA_HISTOGRAM_ENUMERATION(
          "Signin.SigninStartedAccessPoint.NewAccountNoExistingAccount",
          access_point);
      break;
    case PromoAction::PROMO_ACTION_NEW_ACCOUNT_EXISTING_ACCOUNT:
      UMA_HISTOGRAM_ENUMERATION(
          "Signin.SigninStartedAccessPoint.NewAccountExistingAccount",
          access_point);
      break;
  }
}

void LogSigninAccessPointCompleted(AccessPoint access_point,
                                   PromoAction promo_action) {
  UMA_HISTOGRAM_ENUMERATION("Signin.SigninCompletedAccessPoint", access_point);
  switch (promo_action) {
    case PromoAction::PROMO_ACTION_NO_SIGNIN_PROMO:
      break;
    case PromoAction::PROMO_ACTION_WITH_DEFAULT:
      UMA_HISTOGRAM_ENUMERATION("Signin.SigninCompletedAccessPoint.WithDefault",
                                access_point);
      break;
    case PromoAction::PROMO_ACTION_NOT_DEFAULT:
      UMA_HISTOGRAM_ENUMERATION("Signin.SigninCompletedAccessPoint.NotDefault",
                                access_point);
      break;
    case PromoAction::PROMO_ACTION_NEW_ACCOUNT_NO_EXISTING_ACCOUNT:
      UMA_HISTOGRAM_ENUMERATION(
          "Signin.SigninCompletedAccessPoint.NewAccountNoExistingAccount",
          access_point);
      break;
    case PromoAction::PROMO_ACTION_NEW_ACCOUNT_EXISTING_ACCOUNT:
      UMA_HISTOGRAM_ENUMERATION(
          "Signin.SigninCompletedAccessPoint.NewAccountExistingAccount",
          access_point);
      break;
  }
}

void LogSignInOffered(AccessPoint access_point, PromoAction promo_action) {
  static constexpr char signin_offered_base_histogram[] =
      "Signin.SignIn.Offered";

  // Log the generic offered histogram.
  base::UmaHistogramEnumeration(signin_offered_base_histogram, access_point);

  // Do not record the histogram with a promo suffix if this is invoked/recorded
  // from a non-promo context.
  if (promo_action == PromoAction::PROMO_ACTION_NO_SIGNIN_PROMO) {
    return;
  }

  // Log the specific offered histogram based on the `promo_action`.
  base::UmaHistogramEnumeration(
      base::StrCat({signin_offered_base_histogram,
                    GetPromoActionHistogramSuffix(promo_action)}),
      access_point);
}

void LogSignInStarted(AccessPoint access_point,
                      metrics::ProfileMetricsService& profile_metrics_service) {
  profile_metrics_service.UmaHistogramEnumeration("Signin.SignIn.Started",
                                                  access_point);
}

void LogSigninPendingOffered(AccessPoint access_point) {
  base::UmaHistogramEnumeration("Signin.SigninPending.Offered", access_point);
}

#if BUILDFLAG(IS_IOS)
void LogSigninWithAccountType(SigninAccountType account_type) {
  base::UmaHistogramEnumeration("Signin.AccountType.SigninConsent",
                                account_type);
}
#endif  // BUILDFLAG(IS_IOS)

void LogSyncOptInStarted(AccessPoint access_point) {
  base::UmaHistogramEnumeration("Signin.SyncOptIn.Started", access_point);
}

void LogSyncOptInOffered(AccessPoint access_point) {
  base::UmaHistogramEnumeration("Signin.SyncOptIn.Offered", access_point);
}

void LogHistorySyncOptInOffered(AccessPoint access_point) {
  base::UmaHistogramEnumeration("Signin.HistorySyncOptIn.Offered",
                                access_point);
}

void RecordAccountsPerProfile(int total_number_accounts) {
  UMA_HISTOGRAM_COUNTS_100("Profile.NumberOfAccountsPerProfile",
                           total_number_accounts);
}

void LogSigninAccountReconciliationDuration(base::TimeDelta duration,
                                            bool successful) {
  if (successful) {
    UMA_HISTOGRAM_CUSTOM_TIMES("Signin.Reconciler.Duration.UpTo3mins.Success",
                               duration, base::Milliseconds(1),
                               base::Minutes(3), 100);
  } else {
    UMA_HISTOGRAM_CUSTOM_TIMES("Signin.Reconciler.Duration.UpTo3mins.Failure",
                               duration, base::Milliseconds(1),
                               base::Minutes(3), 100);
  }
}

void LogSignout(ProfileSignout source_metric) {
  base::UmaHistogramEnumeration("Signin.SignoutProfile", source_metric);
}

void LogExternalCcResultFetches(
    bool fetches_completed,
    const base::TimeDelta& time_to_check_connections) {
  UMA_HISTOGRAM_BOOLEAN("Signin.Reconciler.AllExternalCcResultCompleted",
                        fetches_completed);
  if (fetches_completed) {
    UMA_HISTOGRAM_TIMES("Signin.Reconciler.ExternalCcResultTime.Completed",
                        time_to_check_connections);
  } else {
    UMA_HISTOGRAM_TIMES("Signin.Reconciler.ExternalCcResultTime.NotCompleted",
                        time_to_check_connections);
  }
}

void LogAuthError(const GoogleServiceAuthError& auth_error) {
  UMA_HISTOGRAM_ENUMERATION("Signin.AuthError", auth_error.state(),
                            GoogleServiceAuthError::State::NUM_STATES);
  if (auth_error.state() == GoogleServiceAuthError::INVALID_GAIA_CREDENTIALS) {
    UMA_HISTOGRAM_ENUMERATION(
        "Signin.InvalidGaiaCredentialsReason",
        auth_error.GetInvalidGaiaCredentialsReason(),
        GoogleServiceAuthError::InvalidGaiaCredentialsReason::NUM_REASONS);
  }
}

void LogAccountReconcilorStateOnGaiaResponse(AccountReconcilorState state) {
  UMA_HISTOGRAM_ENUMERATION("Signin.AccountReconcilorState.OnGaiaResponse",
                            state);
}

void LogCookieJarStableAge(const base::TimeDelta stable_age,
                           const ReportingType type) {
  INVESTIGATOR_HISTOGRAM_CUSTOM_COUNTS(
      "Signin.CookieJar.StableAge", type,
      base::saturated_cast<int>(stable_age.InSeconds()), 1,
      base::saturated_cast<int>(base::Days(365).InSeconds()), 100);
}

void LogCookieJarCounts(const int signed_in,
                        const int signed_out,
                        const int total,
                        const ReportingType type) {
  INVESTIGATOR_HISTOGRAM_CUSTOM_COUNTS("Signin.CookieJar.SignedInCount", type,
                                       signed_in, 1, 10, 10);
  INVESTIGATOR_HISTOGRAM_CUSTOM_COUNTS("Signin.CookieJar.SignedOutCount", type,
                                       signed_out, 1, 10, 10);
  INVESTIGATOR_HISTOGRAM_CUSTOM_COUNTS("Signin.CookieJar.TotalCount", type,
                                       total, 1, 10, 10);
}

void LogAccountRelation(const AccountRelation relation,
                        const ReportingType type) {
  INVESTIGATOR_HISTOGRAM_ENUMERATION(
      "Signin.CookieJar.ChromeAccountRelation2", type,
      static_cast<int>(relation),
      static_cast<int>(AccountRelation::HISTOGRAM_COUNT));
}

void LogSignedInCookiesCountsPerPrimaryAccountType(int signed_in_accounts_count,
                                                   bool primary_syncing,
                                                   bool primary_managed) {
  constexpr int kMaxBucket = 10;
  if (primary_syncing) {
    if (primary_managed) {
      base::UmaHistogramExactLinear(
          "Signin.CookieJar.SignedInCountWithPrimary.SyncEnterprise",
          signed_in_accounts_count, kMaxBucket);
    } else {
      base::UmaHistogramExactLinear(
          "Signin.CookieJar.SignedInCountWithPrimary.SyncConsumer",
          signed_in_accounts_count, kMaxBucket);
    }
  } else {
    if (primary_managed) {
      base::UmaHistogramExactLinear(
          "Signin.CookieJar.SignedInCountWithPrimary.NoSyncEnterprise",
          signed_in_accounts_count, kMaxBucket);
    } else {
      base::UmaHistogramExactLinear(
          "Signin.CookieJar.SignedInCountWithPrimary.NoSyncConsumer",
          signed_in_accounts_count, kMaxBucket);
    }
  }
}

void RecordRefreshTokenUpdatedFromSource(
    bool refresh_token_is_valid,
    SourceForRefreshTokenOperation source) {
  if (refresh_token_is_valid) {
    UMA_HISTOGRAM_ENUMERATION("Signin.RefreshTokenUpdated.ToValidToken.Source",
                              source);
  } else {
    UMA_HISTOGRAM_ENUMERATION(
        "Signin.RefreshTokenUpdated.ToInvalidToken.Source", source);
  }
}

void RecordRefreshTokenRevokedFromSource(
    SourceForRefreshTokenOperation source) {
  UMA_HISTOGRAM_ENUMERATION("Signin.RefreshTokenRevoked.Source", source);
}

#if BUILDFLAG(IS_IOS)
void RecordReauthFlowEventInSigninFlow(signin_metrics::AccessPoint access_point,
                                       ReauthFlowEvent event) {
  base::UmaHistogramEnumeration(
      base::StrCat({"Signin.Reauth.InSigninFlow",
                    ReauthFlowEventToHistogramSuffix(event)}),
      access_point);
}

void RecordReauthFlowEventInExplicitFlow(ReauthAccessPoint access_point,
                                         ReauthFlowEvent event) {
  base::UmaHistogramEnumeration(
      base::StrCat({"Signin.Reauth.InExplicitFlow",
                    ReauthFlowEventToHistogramSuffix(event)}),
      access_point);
}
#endif  // BUILDFLAG(IS_IOS)

void RecordOpenTabCountOnSignin(size_t tabs_count) {
  base::UmaHistogramCounts1000("Signin.OpenTabsCount.OnSignin", tabs_count);
}

void RecordHistoryOptInStateOnSignin(signin_metrics::AccessPoint access_point,
                                     bool opted_in) {
  base::UmaHistogramBoolean("Signin.HistoryOptInState.OnSignin", opted_in);

  if (opted_in) {
    base::UmaHistogramEnumeration(
        "Signin.HistoryAlreadyOptedInAccessPoint.OnSignin", access_point);
  }
}

// --------------------------------------------------------------
// User actions
// --------------------------------------------------------------

void RecordSigninUserActionForAccessPoint(AccessPoint access_point) {
  switch (access_point) {
    case AccessPoint::kStartPage:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromStartPage"));
      break;
    case AccessPoint::kMenu:
      base::RecordAction(base::UserMetricsAction("Signin_Signin_FromMenu"));
      break;
    case AccessPoint::kSettings:
      base::RecordAction(base::UserMetricsAction("Signin_Signin_FromSettings"));
      break;
    case AccessPoint::kSettingsYourSavedInfo:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromYourSavedInfo"));
      break;
    case AccessPoint::kExtensionInstallBubble:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromExtensionInstallBubble"));
      break;
    case AccessPoint::kExtensions:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromExtensions"));
      break;
    case AccessPoint::kSearchAIModeBubble:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromSearchAIModeBubble"));
      break;
    case AccessPoint::kBookmarkBubble:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromBookmarkBubble"));
      break;
    case AccessPoint::kBookmarkManager:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromBookmarkManager"));
      break;
    case AccessPoint::kUserManager:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromUserManager"));
      break;
    case AccessPoint::kFullscreenSigninPromo:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromSigninPromo"));
      break;
    case AccessPoint::kRecentTabs:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromRecentTabs"));
      break;
    case AccessPoint::kHistoryPage:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromHistoryPage"));
      break;
    case AccessPoint::kPasswordBubble:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromPasswordBubble"));
      break;
    case AccessPoint::kAutofillDropdown:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromAutofillDropdown"));
      break;
    case AccessPoint::kResigninInfobar:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromReSigninInfobar"));
      break;
    case AccessPoint::kMachineLogon:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromMachineLogon"));
      break;
    case AccessPoint::kSigninInterceptFirstRunExperience:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromSigninInterceptFirstRunExperience"));
      break;
    case AccessPoint::kNtpFeedTopPromo:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromNTPFeedTopPromo"));
      break;
    case AccessPoint::kForcedSignin:
    case AccessPoint::kWebSignin:
    case AccessPoint::kSaveToDriveIos:
    case AccessPoint::kSaveToPhotosIos:
    case AccessPoint::kSettingsSyncOffRow:
    case AccessPoint::kPostDeviceRestoreBackgroundSignin:
    case AccessPoint::kRestorePrimaryAccountOnProfileLoad:
    case AccessPoint::kDesktopSigninManager:
    case AccessPoint::kSigninChoiceRemembered:
    case AccessPoint::kProfileMenuSignoutConfirmationPrompt:
    case AccessPoint::kSettingsSignoutConfirmationPrompt:
    case AccessPoint::kWebauthnModalDialog:
    case AccessPoint::kCctAccountMismatchNotification:
    case AccessPoint::kDriveFilePickerIos:
    case AccessPoint::kWidget:
    case AccessPoint::kHistorySyncEducationalTip:
    case AccessPoint::kManagedProfileAutoSigninIos:
    case AccessPoint::kSetSyncConsentFromSyncInternals:
    case AccessPoint::kIosChromeWebView:
    case AccessPoint::kAshChromeSessionManager:
    case AccessPoint::kAshUserSessionManager:
    case AccessPoint::kDeepLinkDefault:
    case AccessPoint::kAgeMismatchSignout:
    case AccessPoint::kAccountMenuSignedOutState:
    case AccessPoint::kAppSwitcherAISummarization:
    case AccessPoint::kGeminiExternalAppStoreEvent:
    case AccessPoint::kEnterpriseProxy:
      NOTREACHED() << "Access point " << static_cast<int>(access_point)
                   << " is not supposed to log signin user actions.";
    case AccessPoint::kCollaborationShareTabGroup:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromCollaborationShareTabGroup"));
      break;
    case AccessPoint::kCollaborationJoinTabGroup:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromCollaborationJoinTabGroup"));
      break;
    case AccessPoint::kCollaborationLeaveOrDeleteTabGroup:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromCollaborationLeaveOrDeleteTabGroup"));
      break;
    case AccessPoint::kSafetyCheck:
      VLOG(1) << "Signin_Signin_From* user action is not recorded "
              << "for access point " << static_cast<int>(access_point);
      break;
    case AccessPoint::kSendTabToSelfPromo:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromSendTabToSelfPromo"));
      break;
    case AccessPoint::kPostDeviceRestoreSigninPromo:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromPostDeviceRestoreSigninPromo"));
      break;
    case AccessPoint::kNtpSignedOutIcon:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromNTPSignedOutIcon"));
      break;
    case AccessPoint::kNtpFeedCardMenuPromo:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromNTPFeedCardMenuSigninPromo"));
      break;
    case AccessPoint::kNtpFeedBottomPromo:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromNTPFeedBottomSigninPromo"));
      break;
    case AccessPoint::kForYouFre:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromForYouFre"));
      break;
    case AccessPoint::kCreatorFeedFollow:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromCreatorFeedFollow"));
      break;
    case AccessPoint::kReadingList:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromReadingList"));
      break;
    case signin_metrics::AccessPoint::kAccountConsistencyService:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromAccountConsistencyService"));
      break;
    case AccessPoint::kSetUpList:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromSetUpList"));
      break;
    case AccessPoint::kChromeSigninInterceptBubble:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromChromeSigninInterceptBubble"));
      break;
    case AccessPoint::kTipsNotification:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromTipsNotification"));
      break;
    case AccessPoint::kNotificationsOptInScreenContentToggle:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromNotificationsOptInScreenContentToggle"));
      break;
    case AccessPoint::kOidcRedirectionInterception:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromOidcRedirectionInterception"));
      break;
    case AccessPoint::kProfileMenuPrimaryButton:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromProfileMenuPrimaryButton"));
      break;
    case AccessPoint::kAccountMenuSwitchAccount:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromAccountMenu"));
      break;
    case AccessPoint::kProductSpecifications:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromProductSpecifications"));
      break;
    case AccessPoint::kAccountMenuSwitchAccountFailed:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromAccountMenuFailedSwitch"));
      break;
    case AccessPoint::kAddressBubble:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromAddressBubble"));
      break;
    case AccessPoint::kGlicLaunchButton:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromGlicLaunchButton"));
      break;
    case AccessPoint::kIndigo:
      base::RecordAction(base::UserMetricsAction("Signin_Signin_FromIndigo"));
      break;
    case AccessPoint::kHistorySyncOptinExpansionPillOnStartup:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromHistorySyncOptinExpansionPillOnStartup"));
      break;
    case AccessPoint::kNonModalSigninPasswordPromo:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromNonModalSigninPasswordPromo"));
      break;
    case AccessPoint::kNonModalSigninBookmarkPromo:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromNonModalSigninBookmarkPromo"));
      break;
    case AccessPoint::kUserManagerWithPrefilledEmail:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromUserManagerWithPrefilledEmail"));
      break;
    case AccessPoint::kEnterpriseManagementDisclaimerAtStartup:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromEnterpriseManagementDisclaimerAtStartup"));
      break;
    case AccessPoint::kEnterpriseManagementDisclaimerAfterBrowserFocus:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromEnterpriseManagementDisclaimerAfterBrowserFocus"));
      break;
    case AccessPoint::kEnterpriseManagementDisclaimerAfterSignin:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromEnterpriseManagementDisclaimerAfterSignin"));
      break;
    case AccessPoint::kNtpFeaturePromo:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromNtpFeaturePromo"));
      break;
    case AccessPoint::kEnterpriseDialogAfterSigninInterception:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromEnterpriseDialogAfterSigninInterception"));
      break;
    case AccessPoint::kCredentialExchangeImport:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromCredentialExchangeImport"));
      break;
    case AccessPoint::kAvatarPillExpandPromo:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromAvatarPillExpandPromo"));
      break;
    case AccessPoint::kIosAppBar:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromIOSAppBar"));
      break;
    case AccessPoint::kIosGeminiButtonToolbar:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromIOSGeminiButtonToolbar"));
      break;
    case AccessPoint::kIosPageActionMenu:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromPageActionMenu"));
      break;
    case AccessPoint::kSettingsAutofillAndPasswords:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromSettingsAutofillAndPasswords"));
      break;
    case AccessPoint::kOverflowMenu:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromOverflowMenu"));
      break;
    case AccessPoint::kLevelUp:
      base::RecordAction(base::UserMetricsAction("Signin_Signin_FromLevelUp"));
      break;
    case AccessPoint::kSignoutUndoSnackbar:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromSignoutUndoSnackbar"));
      break;
    case AccessPoint::kComposeboxDriveContextMenuOptionBubble:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromComposeboxDriveContextMenuOptionBubble"));
      break;
    case AccessPoint::kSkills:
      base::RecordAction(base::UserMetricsAction("Signin_Signin_FromSkills"));
      break;
    case AccessPoint::kPasswordManagerCard:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromPasswordManagerCard"));
      break;
    case AccessPoint::kOtherDeviceTabsMenu:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromOtherDeviceTabsMenu"));
      break;
    case AccessPoint::kAccountSwitchingPromo:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromAccountSwitchingPromo"));
      break;
    case AccessPoint::kProfileMenuSwitchAccount:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromProfileMenuSwitchAccount"));
      break;
    case AccessPoint::kGeminiMagicStackTip:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromGeminiMagicStackTip"));
      break;
    case AccessPoint::kTtcEntryPoint:
      base::RecordAction(
          base::UserMetricsAction("Signin_Signin_FromTtcEntryPoint"));
      break;
    case AccessPoint::kAppSwitcherAISummarizationV2:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromAppSwitcherAISummarizationV2"));
      break;
    case AccessPoint::kTabsFromOtherDevicesSidePanel:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Signin_FromTabsFromOtherDevicesSidePanel"));
      break;
  }
}

void RecordSigninImpressionUserActionForAccessPoint(AccessPoint access_point) {
  switch (access_point) {
    case AccessPoint::kStartPage:
      base::RecordAction(
          base::UserMetricsAction("Signin_Impression_FromStartPage"));
      break;
    case AccessPoint::kMenu:
      base::RecordAction(base::UserMetricsAction("Signin_Impression_FromMenu"));
      break;
    case AccessPoint::kSettings:
      base::RecordAction(
          base::UserMetricsAction("Signin_Impression_FromSettings"));
      break;
    case AccessPoint::kSettingsYourSavedInfo:
      base::RecordAction(
          base::UserMetricsAction("Signin_Impression_FromYourSavedInfo"));
      break;
    case AccessPoint::kExtensionInstallBubble:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Impression_FromExtensionInstallBubble"));
      break;
    case AccessPoint::kSearchAIModeBubble:
      base::RecordAction(
          base::UserMetricsAction("Signin_Impression_FromSearchAIModeBubble"));
      break;
    case AccessPoint::kBookmarkBubble:
      base::RecordAction(
          base::UserMetricsAction("Signin_Impression_FromBookmarkBubble"));
      break;
    case AccessPoint::kBookmarkManager:
      base::RecordAction(
          base::UserMetricsAction("Signin_Impression_FromBookmarkManager"));
      break;
    case AccessPoint::kFullscreenSigninPromo:
      base::RecordAction(
          base::UserMetricsAction("Signin_Impression_FromSigninPromo"));
      break;
    case AccessPoint::kRecentTabs:
      base::RecordAction(
          base::UserMetricsAction("Signin_Impression_FromRecentTabs"));
      break;
    case AccessPoint::kPasswordBubble:
      base::RecordAction(
          base::UserMetricsAction("Signin_Impression_FromPasswordBubble"));
      break;
    case AccessPoint::kAutofillDropdown:
      base::RecordAction(
          base::UserMetricsAction("Signin_Impression_FromAutofillDropdown"));
      break;
    case AccessPoint::kResigninInfobar:
      base::RecordAction(
          base::UserMetricsAction("Signin_Impression_FromReSigninInfobar"));
      break;
    case AccessPoint::kUserManager:
      base::RecordAction(
          base::UserMetricsAction("Signin_Impression_FromUserManager"));
      break;
    case AccessPoint::kSendTabToSelfPromo:
      base::RecordAction(
          base::UserMetricsAction("Signin_Impression_FromSendTabToSelfPromo"));
      break;
    case AccessPoint::kNtpFeedTopPromo:
      base::RecordAction(
          base::UserMetricsAction("Signin_Impression_FromNTPFeedTopPromo"));
      break;
    case AccessPoint::kPostDeviceRestoreSigninPromo:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Impression_FromPostDeviceRestoreSigninPromo"));
      break;
    case AccessPoint::kNtpFeedCardMenuPromo:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Impression_FromNTPFeedCardMenuSigninPromo"));
      break;
    case AccessPoint::kNtpFeedBottomPromo:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Impression_FromNTPFeedBottomSigninPromo"));
      break;
    case AccessPoint::kCreatorFeedFollow:
      base::RecordAction(
          base::UserMetricsAction("Signin_Impression_FromCreatorFeedFollow"));
      break;
    case AccessPoint::kReadingList:
      base::RecordAction(
          base::UserMetricsAction("Signin_Impression_FromReadingList"));
      break;
    case AccessPoint::kSetUpList:
      base::RecordAction(
          base::UserMetricsAction("Signin_Impression_FromSetUpList"));
      break;
    case AccessPoint::kChromeSigninInterceptBubble:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Impression_FromChromeSigninInterceptBubble"));
      break;
    case AccessPoint::kTipsNotification:
      base::RecordAction(
          base::UserMetricsAction("Signin_Impression_FromTipsNotification"));
      break;
    case AccessPoint::kNotificationsOptInScreenContentToggle:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Impression_FromNotificationsOptInScreenContentToggle"));
      break;
    case AccessPoint::kProductSpecifications:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Impression_FromProductSpecifications"));
      break;
    case AccessPoint::kAddressBubble:
      base::RecordAction(
          base::UserMetricsAction("Signin_Impression_FromAddressBubble"));
      break;
    case AccessPoint::kUserManagerWithPrefilledEmail:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Impression_FromUserManagerWithPrefilledEmail"));
      break;
    case AccessPoint::kEnterpriseDialogAfterSigninInterception:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Impression_FromEnterpriseDialogAfterSigninInterception"));
      break;
    case AccessPoint::kCredentialExchangeImport:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Impression_FromCredentialExchangeImport"));
      break;
    case AccessPoint::kIosAppBar:
      base::RecordAction(
          base::UserMetricsAction("Signin_Impression_FromIOSAppBar"));
      break;
    case AccessPoint::kIosGeminiButtonToolbar:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Impression_FromIOSGeminiButtonToolbar"));
      break;
    case AccessPoint::kSettingsAutofillAndPasswords:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Impression_FromSettingsAutofillAndPasswords"));
      break;
    case AccessPoint::kOverflowMenu:
      base::RecordAction(
          base::UserMetricsAction("Signin_Impression_FromOverflowMenu"));
      break;
    case AccessPoint::kComposeboxDriveContextMenuOptionBubble:
      base::RecordAction(base::UserMetricsAction(
          "Signin_Impression_FromComposeboxDriveContextMenuOptionBubble"));
      break;
    case AccessPoint::kPasswordManagerCard:
      base::RecordAction(
          base::UserMetricsAction("Signin_Impression_FromPasswordManagerCard"));
      break;
    case AccessPoint::kExtensions:
    case AccessPoint::kMachineLogon:
    case AccessPoint::kForcedSignin:
    case AccessPoint::kWebSignin:
    case AccessPoint::kSigninChoiceRemembered:
    case AccessPoint::kSafetyCheck:
    case AccessPoint::kSigninInterceptFirstRunExperience:
    case AccessPoint::kSettingsSyncOffRow:
    case AccessPoint::kPostDeviceRestoreBackgroundSignin:
    case AccessPoint::kNtpSignedOutIcon:
    case AccessPoint::kDesktopSigninManager:
    case AccessPoint::kForYouFre:
    case AccessPoint::kSaveToDriveIos:
    case AccessPoint::kSaveToPhotosIos:
    case AccessPoint::kAccountConsistencyService:
    case AccessPoint::kRestorePrimaryAccountOnProfileLoad:
    case AccessPoint::kProfileMenuSignoutConfirmationPrompt:
    case AccessPoint::kSettingsSignoutConfirmationPrompt:
    case AccessPoint::kOidcRedirectionInterception:
    case AccessPoint::kWebauthnModalDialog:
    case AccessPoint::kProfileMenuPrimaryButton:
    case AccessPoint::kAccountMenuSwitchAccount:
    case AccessPoint::kAccountMenuSwitchAccountFailed:
    case AccessPoint::kCctAccountMismatchNotification:
    case AccessPoint::kDriveFilePickerIos:
    case AccessPoint::kCollaborationShareTabGroup:
    case AccessPoint::kGlicLaunchButton:
    case AccessPoint::kIndigo:
    case AccessPoint::kHistoryPage:
    case AccessPoint::kCollaborationJoinTabGroup:
    case AccessPoint::kHistorySyncOptinExpansionPillOnStartup:
    case AccessPoint::kWidget:
    case AccessPoint::kCollaborationLeaveOrDeleteTabGroup:
    case AccessPoint::kHistorySyncEducationalTip:
    case AccessPoint::kManagedProfileAutoSigninIos:
    case AccessPoint::kNonModalSigninPasswordPromo:
    case AccessPoint::kNonModalSigninBookmarkPromo:
    case AccessPoint::kEnterpriseManagementDisclaimerAtStartup:
    case AccessPoint::kEnterpriseManagementDisclaimerAfterBrowserFocus:
    case AccessPoint::kEnterpriseManagementDisclaimerAfterSignin:
    case AccessPoint::kNtpFeaturePromo:
    case AccessPoint::kSetSyncConsentFromSyncInternals:
    case AccessPoint::kIosChromeWebView:
    case AccessPoint::kAshUserSessionManager:
    case AccessPoint::kAshChromeSessionManager:
    case AccessPoint::kAvatarPillExpandPromo:
    case AccessPoint::kIosPageActionMenu:
    case AccessPoint::kDeepLinkDefault:
    case AccessPoint::kAgeMismatchSignout:
    case AccessPoint::kLevelUp:
    case AccessPoint::kSignoutUndoSnackbar:
    case AccessPoint::kSkills:
    case AccessPoint::kAccountMenuSignedOutState:
    case AccessPoint::kAppSwitcherAISummarization:
    case AccessPoint::kGeminiExternalAppStoreEvent:
    case AccessPoint::kEnterpriseProxy:
    case AccessPoint::kOtherDeviceTabsMenu:
    case AccessPoint::kAccountSwitchingPromo:
    case AccessPoint::kProfileMenuSwitchAccount:
    case AccessPoint::kGeminiMagicStackTip:
    case AccessPoint::kTtcEntryPoint:
    case AccessPoint::kAppSwitcherAISummarizationV2:
    case AccessPoint::kTabsFromOtherDevicesSidePanel:
      NOTREACHED() << "Signin_Impression_From* user actions are not recorded "
                      "for access point "
                   << static_cast<int>(access_point);
  }
}

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
void RecordConsistencyPromoUserAction(AccountConsistencyPromoAction action,
                                      AccessPoint access_point) {
  base::UmaHistogramEnumeration("Signin.AccountConsistencyPromoAction", action);

  // Log to the appropriate histogram given the action.
  std::string histogram;
  switch (action) {
    case AccountConsistencyPromoAction::SUPPRESSED_NO_ACCOUNTS:
      histogram = "Signin.AccountConsistencyPromoAction.SuppressedNoAccounts";
      break;
    case AccountConsistencyPromoAction::DISMISSED_BACK:
      histogram = "Signin.AccountConsistencyPromoAction.DismissedBack";
      break;
    case AccountConsistencyPromoAction::DISMISSED_BUTTON:
      histogram = "Signin.AccountConsistencyPromoAction.DismissedButton";
      break;
    case AccountConsistencyPromoAction::DISMISSED_SCRIM:
      histogram = "Signin.AccountConsistencyPromoAction.DismissedScrim";
      break;
    case AccountConsistencyPromoAction::DISMISSED_SWIPE_DOWN:
      histogram = "Signin.AccountConsistencyPromoAction.DismissedSwipeDown";
      break;
    case AccountConsistencyPromoAction::DISMISSED_OTHER:
      histogram = "Signin.AccountConsistencyPromoAction.DismissedOther";
      break;
    case AccountConsistencyPromoAction::ADD_ACCOUNT_STARTED:
      histogram = "Signin.AccountConsistencyPromoAction.AddAccountStarted";
      break;
    case AccountConsistencyPromoAction::SIGNED_IN_WITH_DEFAULT_ACCOUNT:
      histogram =
          "Signin.AccountConsistencyPromoAction.SignedInWithDefaultAccount";
      break;
    case AccountConsistencyPromoAction::SIGNED_IN_WITH_NON_DEFAULT_ACCOUNT:
      histogram =
          "Signin.AccountConsistencyPromoAction.SignedInWithNonDefaultAccount";
      break;
    case AccountConsistencyPromoAction::SIGNED_IN_WITH_NO_DEVICE_ACCOUNT:
      histogram =
          "Signin.AccountConsistencyPromoAction.SignedInWithNoDeviceAccount";
      break;
    case AccountConsistencyPromoAction::SHOWN:
      histogram = "Signin.AccountConsistencyPromoAction.Shown";
      break;
    case AccountConsistencyPromoAction::SHOWN_WITH_NO_DEVICE_ACCOUNT:
      histogram =
          "Signin.AccountConsistencyPromoAction.ShownWithNoDeviceAccount";
      break;
    case AccountConsistencyPromoAction::SUPPRESSED_SIGNIN_NOT_ALLOWED:
      histogram =
          "Signin.AccountConsistencyPromoAction.SuppressedSigninNotAllowed";
      break;
    case AccountConsistencyPromoAction::SIGNED_IN_WITH_ADDED_ACCOUNT:
      histogram =
          "Signin.AccountConsistencyPromoAction.SignedInWithAddedAccount";
      break;
    case AccountConsistencyPromoAction::AUTH_ERROR_SHOWN:
      histogram = "Signin.AccountConsistencyPromoAction.AuthErrorShown";
      break;
    case AccountConsistencyPromoAction::GENERIC_ERROR_SHOWN:
      histogram = "Signin.AccountConsistencyPromoAction.GenericErrorShown";
      break;
    case AccountConsistencyPromoAction::ADD_ACCOUNT_COMPLETED:
      histogram = "Signin.AccountConsistencyPromoAction.AddAccountCompleted";
      break;
    case AccountConsistencyPromoAction::
        ADD_ACCOUNT_COMPLETED_WITH_NO_DEVICE_ACCOUNT:
      histogram =
          "Signin.AccountConsistencyPromoAction."
          "AddAccountCompletedWithNoDeviceAccount";
      break;
    case AccountConsistencyPromoAction::SUPPRESSED_CONSECUTIVE_DISMISSALS:
      histogram =
          "Signin.AccountConsistencyPromoAction."
          "SuppressedConsecutiveDismissals";
      break;
    case AccountConsistencyPromoAction::TIMEOUT_ERROR_SHOWN:
      histogram = "Signin.AccountConsistencyPromoAction.TimeoutErrorShown";
      break;
    case AccountConsistencyPromoAction::SUPPRESSED_ALREADY_SIGNED_IN:
      histogram =
          "Signin.AccountConsistencyPromoAction.SuppressedAlreadySignedIn";
      break;
    case AccountConsistencyPromoAction::IOS_AUTH_FLOW_CANCELLED_OR_FAILED:
      histogram = "Signin.AccountConsistencyPromoAction.SignInFailed";
      break;
    case AccountConsistencyPromoAction::
        ADD_ACCOUNT_STARTED_WITH_NO_DEVICE_ACCOUNT:
      histogram =
          "Signin.AccountConsistencyPromoAction."
          "AddAccountStartedWithNoDeviceAccount";
      break;
    case AccountConsistencyPromoAction::CONFIRM_MANAGEMENT_SHOWN:
      histogram = "Signin.AccountConsistencyPromoAction.ConfirmManagementShown";
      break;
    case AccountConsistencyPromoAction::CONFIRM_MANAGEMENT_ACCEPTED:
      histogram =
          "Signin.AccountConsistencyPromoAction.ConfirmManagementAccepted";
      break;
    case AccountConsistencyPromoAction::SIGNIN_STARTED_WITH_MANAGED_ACCOUNT:
      histogram =
          "Signin.AccountConsistencyPromoAction."
          "SigninStartedWithManagedAccount";
      break;
    case AccountConsistencyPromoAction::SIGNIN_STARTED_WITH_NON_MANAGED_ACCOUNT:
      histogram =
          "Signin.AccountConsistencyPromoAction."
          "SigninStartedWithNonManagedAccount";
      break;
  }

  base::UmaHistogramEnumeration(histogram, access_point);
}

void RecordWebSigninLoadingDialogStatus(WebSigninLoadingDialogStatus status) {
  base::UmaHistogramEnumeration(
      "Signin.ProcessMirrorHeaders.LoadingDialog.Status", status);
}

void RecordWebSigninWaitOutcome(WebSigninWaitOutcome outcome) {
  base::UmaHistogramEnumeration("Signin.ProcessMirrorHeaders.WaitOutcome",
                                outcome);
}

void RecordWebSigninLoadingDuration(WebSigninLoadingDurationResult result,
                                    base::TimeDelta duration) {
  base::UmaHistogramTimes(
      base::StrCat({"Signin.ProcessMirrorHeaders.LoadingDuration.",
                    WebSigninLoadingDurationResultToHistogramSuffix(result)}),
      duration);
}
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

void LogSigninFunnelEvent(AccessPoint access_point, SigninFunnelEvent event) {
  std::string_view access_point_name =
      GetSigninFunnelAccessPointName(access_point);
  // The funnel is only supported for access points listed in
  // `GetSigninFunnelAccessPointName()`. New callers must add their access
  // point there and to the histogram variants.
  // TODO(crbug.com/512772292): In the long run, log these events for all access
  // points.
  CHECK(!access_point_name.empty())
      << "Unsupported access point: " << static_cast<int>(access_point);

  base::UmaHistogramEnumeration(
      base::StrCat({"Signin.SigninFunnel.", access_point_name}), event);
}

}  // namespace signin_metrics

// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/contextual_tasks/public/features.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/metrics/field_trial_params.h"
#include "base/no_destructor.h"
#include "base/rand_util.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "net/base/url_util.h"
#include "ui/base/device_form_factor.h"
#include "url/gurl.h"

namespace {
// Allow runtime override of the forced embedded page host.
std::optional<contextual_tasks::HostOverride>&
GetForcedEmbeddedPageHostOverride() {
  static base::NoDestructor<std::optional<contextual_tasks::HostOverride>>
      override_host;
  return *override_host;
}

struct CachedForcedEmbeddedPageParams {
  std::string raw_params;
  base::flat_map<std::string, std::string> parsed_params;
};

CachedForcedEmbeddedPageParams& GetCachedForcedEmbeddedPageParams() {
  static base::NoDestructor<CachedForcedEmbeddedPageParams> cached_params;
  return *cached_params;
}

bool HasAsciiControlChar(std::string_view value) {
  return std::ranges::any_of(value, [](char c) {
    const auto byte = static_cast<unsigned char>(c);
    return byte < 0x20 || byte == 0x7F;
  });
}

base::flat_map<std::string, std::string> ParseForcedEmbeddedPageParams(
    std::string_view raw_params) {
  base::flat_map<std::string, std::string> params;
  std::string_view trimmed =
      base::TrimWhitespaceASCII(raw_params, base::TRIM_ALL);
  if (trimmed.empty()) {
    return params;
  }
  if (trimmed.starts_with("?")) {
    trimmed.remove_prefix(1);
  }
  GURL synthetic_url(base::StrCat({"https://example.invalid/?", trimmed}));
  for (net::QueryIterator it(synthetic_url); !it.IsAtEnd(); it.Advance()) {
    std::string key = base::UnescapeURLComponent(
        it.GetKey(),
        base::UnescapeRule::SPACES | base::UnescapeRule::PATH_SEPARATORS |
            base::UnescapeRule::URL_SPECIAL_CHARS_EXCEPT_PATH_SEPARATORS |
            base::UnescapeRule::REPLACE_PLUS_WITH_SPACE);
    std::string value = it.GetUnescapedValue();
    if (!contextual_tasks::IsValidForcedEmbeddedPageParam(key, value)) {
      continue;
    }
    params[std::move(key)] = std::move(value);
  }
  return params;
}

// Allows tests to override the conditions for having sticky conversation.
std::optional<bool> g_sticky_conversation_enabled_override;

// Whether the Search in Chrome pinning launch (the Spark Loop arm of the
// `ContextualTasks_EphemeralPinning_Desktop` study) is on by default. The
// launch is desktop-only, so Android and iOS keep the pre-launch defaults.
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
constexpr bool kIsPinningLaunched = false;
#else
constexpr bool kIsPinningLaunched = true;
#endif

// Default states for features turned on (or off) by the pinning launch.
constexpr base::FeatureState kEnabledByPinningLaunch =
    kIsPinningLaunched ? base::FEATURE_ENABLED_BY_DEFAULT
                       : base::FEATURE_DISABLED_BY_DEFAULT;
constexpr base::FeatureState kDisabledByPinningLaunch =
    kIsPinningLaunched ? base::FEATURE_DISABLED_BY_DEFAULT
                       : base::FEATURE_ENABLED_BY_DEFAULT;

}  // namespace

namespace contextual_tasks {

// Enables the contextual tasks side panel while browsing.
BASE_FEATURE(kContextualTasks, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kContextualTasksPrivateApiNoAnimation,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables the contextual tasks side panel infrastructure without full product
// capabilities.
BASE_FEATURE(kContextualTasksSidePanel,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

// Aligns the contextual tasks side panel height with the primary web contents
// below the browser toolbar.
BASE_FEATURE(kContextualTasksSidePanelContentHeight,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Aligns the contextual tasks side panel to the right hand side by default.
BASE_FEATURE(kContextualTasksSidePanelDefaultRight, kEnabledByPinningLaunch);

// Enables the branded entry point for contextual tasks.
BASE_FEATURE(kContextualTasksEphemeralBrandedEntryPoint,
             kEnabledByPinningLaunch);

// Enables updated entry points for contextual tasks.
BASE_FEATURE(kContextualTasksUpdatedEntryPoints,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables extra OAuth scopes for contextual tasks.
BASE_FEATURE(kContextualTasksExtraOauthScopes,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables the Google Drive OAuth scope for contextual tasks.
BASE_FEATURE(kContextualTasksDriveOAuthScope, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables the pin button in the toolbar for contextual tasks.
BASE_FEATURE(kEnableContextualTasksPinButtonInToolbar, kEnabledByPinningLaunch);

// Enables the pin button in the side panel header when viewing the SRP.
BASE_FEATURE(kEnableContextualTasksPinButtonOnSrp, kEnabledByPinningLaunch);

// Enables V2 pinning behavior that consolidates the pinning and ephemeral
// toolbar buttons for the new right-hand Search in Chrome (SiC) side panel.
BASE_FEATURE(kContextualTasksPinningV2, kEnabledByPinningLaunch);

// Under Pinning V2, shows the Lens toolbar button ephemerally while the Lens
// overlay is showing on the active tab or the side panel is open on the Lens
// results page, and highlights it while the overlay is showing.
// The unpinned Contextual Tasks toolbar button is hidden in those cases, and
// the Contextual Tasks toolbar button is not shown as active on the Lens
// results page.
BASE_FEATURE(kContextualTasksPinningV2LensToolbarButton,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Routes the unpinned Contextual Tasks ephemeral toolbar button through
// PinnedToolbarActions::ShowActionEphemerallyInToolbar in Pinning V2.
BASE_FEATURE(kContextualTasksEphemeralPinButtonRefactor,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Shows an active indicator (blue icon and underline pill) on the permanent
// pinned contextual tasks toolbar button when the active tab has an ongoing
// thread/session.
BASE_FEATURE(kContextualTasksPinnedButtonActiveIndicator,
             kEnabledByPinningLaunch);

const base::FeatureParam<bool>
    kContextualTasksPinnedButtonContextMenuCloseSidePanel(
        &kContextualTasksPinnedButtonActiveIndicator,
        "ContextualTasksPinnedButtonContextMenuCloseSidePanel",
        kIsPinningLaunched);

bool ShouldShowCloseSidePanelInPinnedButtonContextMenu() {
  return IsContextualTasksPinnedButtonActiveIndicatorEnabled() &&
         kContextualTasksPinnedButtonContextMenuCloseSidePanel.Get();
}

const base::FeatureParam<bool>
    kContextualTasksPinnedButtonActiveIndicatorCircleHighlight(
        &kContextualTasksPinnedButtonActiveIndicator,
        "ContextualTasksPinnedButtonActiveIndicatorCircleHighlight",
        kIsPinningLaunched);
// Keeps the ephemeral contextual tasks button visible even when the permanent
// button is pinned in the toolbar.
BASE_FEATURE(kEphemeralPinningVisibleWhenPermanentlyPinned,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables a context menu on the ephemeral contextual tasks toolbar button to
// remove it from the toolbar.
BASE_FEATURE(kContextualTasksEphemeralButtonContextMenu,
             kEnabledByPinningLaunch);

const base::FeatureParam<bool>
    kContextualTasksEphemeralButtonContextMenuCloseSidePanel(
        &kContextualTasksEphemeralButtonContextMenu,
        "ContextualTasksEphemeralButtonContextMenuCloseSidePanel",
        false);

constexpr base::FeatureParam<EphemeralButtonContextMenuOption>::Option
    kContextualTasksEphemeralButtonContextMenuOptions[] = {
        {EphemeralButtonContextMenuOption::kHideSidePanel, "hide-side-panel"},
        {EphemeralButtonContextMenuOption::kCloseSidePanel, "close-side-panel"},
        {EphemeralButtonContextMenuOption::kDismissActiveSearch,
         "dismiss-active-search"},
        {EphemeralButtonContextMenuOption::kDismissActiveSearchInTab,
         "dismiss-active-search-in-tab"},
};

const base::FeatureParam<EphemeralButtonContextMenuOption>
    kContextualTasksEphemeralButtonContextMenuOption(
        &kContextualTasksEphemeralButtonContextMenu,
        "ContextualTasksEphemeralButtonContextMenuOption",
        kIsPinningLaunched ? EphemeralButtonContextMenuOption::kCloseSidePanel
                           : EphemeralButtonContextMenuOption::kHideSidePanel,
        &kContextualTasksEphemeralButtonContextMenuOptions);

EphemeralButtonContextMenuOption GetEphemeralButtonContextMenuOption() {
  if (!base::FeatureList::IsEnabled(
          kContextualTasksEphemeralButtonContextMenu)) {
    return EphemeralButtonContextMenuOption::kHideSidePanel;
  }
  const EphemeralButtonContextMenuOption option =
      kContextualTasksEphemeralButtonContextMenuOption.Get();
  if (option != EphemeralButtonContextMenuOption::kHideSidePanel) {
    return option;
  }
  return kContextualTasksEphemeralButtonContextMenuCloseSidePanel.Get()
             ? EphemeralButtonContextMenuOption::kCloseSidePanel
             : EphemeralButtonContextMenuOption::kHideSidePanel;
}

// Automatically dismisses the ephemeral contextual tasks toolbar button and
// disassociates its task after a configurable period of inactivity (in
// minutes). Defaults to 120 minutes (2 hours).
BASE_FEATURE(kContextualTasksEphemeralButtonAutoDismiss,
             kEnabledByPinningLaunch);

const base::FeatureParam<int>
    kContextualTasksEphemeralButtonAutoDismissTimeMinutes(
        &kContextualTasksEphemeralButtonAutoDismiss,
        "ContextualTasksEphemeralButtonAutoDismissTimeMinutes",
        120);

bool IsContextualTasksEphemeralButtonAutoDismissEnabled() {
  return base::FeatureList::IsEnabled(
      kContextualTasksEphemeralButtonAutoDismiss);
}

int GetContextualTasksEphemeralButtonAutoDismissTimeMinutes() {
  if (!IsContextualTasksEphemeralButtonAutoDismissEnabled()) {
    return 0;
  }
  return kContextualTasksEphemeralButtonAutoDismissTimeMinutes.Get();
}

// Unifies the logo (Spark, Super G, or Gray Super G) used for both the SIC
// (Contextual Tasks) permanent toolbar pin button and ephemeral toolbar button.
BASE_FEATURE(kContextualTasksUnifyPinButtonLogos, kEnabledByPinningLaunch);

constexpr base::FeatureParam<UnifyPinButtonLogoOption>::Option
    kContextualTasksUnifyPinButtonLogoOptions[] = {
        {UnifyPinButtonLogoOption::kSpark, "spark"},
        {UnifyPinButtonLogoOption::kSuperG, "super-g"},
        {UnifyPinButtonLogoOption::kGraySuperG, "gray-super-g"},
};

const base::FeatureParam<UnifyPinButtonLogoOption>
    kContextualTasksUnifyPinButtonLogoOption(
        &kContextualTasksUnifyPinButtonLogos,
        "ContextualTasksUnifyPinButtonLogo",
        UnifyPinButtonLogoOption::kSpark,
        &kContextualTasksUnifyPinButtonLogoOptions);

bool ShouldUseSparkIconForPinButtons() {
  return base::FeatureList::IsEnabled(kContextualTasksUnifyPinButtonLogos) &&
         kContextualTasksUnifyPinButtonLogoOption.Get() ==
             UnifyPinButtonLogoOption::kSpark;
}

bool ShouldUseSuperGIconForPinButtons() {
  return base::FeatureList::IsEnabled(kContextualTasksUnifyPinButtonLogos) &&
         kContextualTasksUnifyPinButtonLogoOption.Get() ==
             UnifyPinButtonLogoOption::kSuperG;
}

bool ShouldUseGraySuperGIconForPinButtons() {
  return base::FeatureList::IsEnabled(kContextualTasksUnifyPinButtonLogos) &&
         kContextualTasksUnifyPinButtonLogoOption.Get() ==
             UnifyPinButtonLogoOption::kGraySuperG;
}

// Replaces "Google Search AI Mode" across Contextual Tasks pinning, tooltips,
// IPH, and tutorial strings with the selected string variant.
BASE_FEATURE(kContextualTasksPinningStringVariants, kEnabledByPinningLaunch);

// LINT.IfChange(PinningStringVariant)
constexpr base::FeatureParam<PinningStringVariant>::Option
    kContextualTasksPinningStringVariantOptions[] = {
        {PinningStringVariant::kAiMode, "ai-mode"},
        {PinningStringVariant::kSidePanel, "side-panel"},
        {PinningStringVariant::kInSidePanel, "in-side-panel"},
        {PinningStringVariant::kInChrome, "in-chrome"},
        {PinningStringVariant::kPanel, "panel"},
};
// LINT.ThenChange(
//   //chrome/browser/about_flags.cc:PinningStringVariant,
//   //components/contextual_tasks/public/features.cc:PinningStringVariantDescription,
//   //components/contextual_tasks/public/features.h:PinningStringVariant
// )

constexpr base::FeatureParam<PinningStringVariant>
    kContextualTasksPinningStringVariant(
        &kContextualTasksPinningStringVariants,
        "ContextualTasksPinningStringVariant",
        kIsPinningLaunched ? PinningStringVariant::kInChrome
                           : PinningStringVariant::kAiMode,
        &kContextualTasksPinningStringVariantOptions);

PinningStringVariant GetContextualTasksPinningStringVariant() {
  if (!base::FeatureList::IsEnabled(kContextualTasksPinningStringVariants)) {
    return PinningStringVariant::kAiMode;
  }
  return kContextualTasksPinningStringVariant.Get();
}

// Enables relevant context determination for contextual tasks.
BASE_FEATURE(kContextualTasksContext, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksSearchQuery, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables multi-turn tab relevance model for contextual tasks.
BASE_FEATURE(kContextualTasksContextMultiTurnTabRelevance,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables whether the option to enable smart tab sharing by default is enabled.
BASE_FEATURE(kContextualTasksContextSmartTabSharingDefaultOnAvailability,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables integration with the server side context library.
BASE_FEATURE(kContextualTasksContextLibrary, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables quality logging for relevant context determination for contextual
// tasks.
BASE_FEATURE(kContextualTasksContextLogging, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables context menu settings for contextual tasks.
BASE_FEATURE(kContextualTasksContextMenu, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables suggestions for contextual tasks.
BASE_FEATURE(kContextualTasksSuggestionsEnabled,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksShowOnboardingTooltip,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Bypasses the dismissed cap for contextual tasks.
BASE_FEATURE(kContextualTasksBypassDismissedCap,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Overrides the value of EntryPointEligibilitymanager::IsEligible to true.
BASE_FEATURE(kContextualTasksForceEntryPointEligibility,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Forces the country code to be US.
BASE_FEATURE(kContextualTasksForceCountryCodeUS,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksRemoveTasksWithoutThreadsOrTabAssociations,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kEnableNotifyZeroStateRenderedCapability,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksSendFullVersionListEnabled,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksStripAuthHeaderOnRedirect,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksUrlRedirectToAimUrl,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, animates the caret.
BASE_FEATURE(kContextualTasksAnimatedCaret, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables energy effect in Nextbox. This works as a killswitch for the feature.
BASE_FEATURE(kEnergyEffectInNextbox, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksEnableFileHint, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksComposeboxJumpFix,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables the use of a rounded clip-path for the composebox.
BASE_FEATURE(kContextualTasksRoundedClipPath, base::FEATURE_ENABLED_BY_DEFAULT);

// Hides the 3-dot (overflow) menu when viewing an AI page in the side
// panel. The menu is still shown for lens flows.
BASE_FEATURE(kContextualTasksHideMenuOnAiPage, kDisabledByPinningLaunch);

BASE_FEATURE(kContextualTasksUnboundedMenu, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksAccountMenuGoogleComSignOutLabel,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksSingleTabMenuItem,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksHideCloseButtonInVerticalTabs,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksVideoCitations, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksPdfCitations, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables lazy fetching of cluster info for multimodal queries.
BASE_FEATURE(kContextualTasksLazyFetchClusterInfo,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables custom UI for NLM.
BASE_FEATURE(kContextualTasksCustomNlmUi, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, the back button expands the side panel.
BASE_FEATURE(kContextualTasksBackButtonExpandsSidePanel,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, close tab actions can expand the side panel.
BASE_FEATURE(kContextualTasksCloseTabExpandsSidePanel,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables the use of APC comparison for webpages in the recontextualization
// flow.
BASE_FEATURE(kContextualTasksWebpageApcComparison,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables prefetching of cookies for contextual tasks.
BASE_FEATURE(kContextualTasksCookiePrefetch, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kAimTriggeredThreadLinks, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksWindowTracking, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksUploadChunking, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksWebUiVoiceSearchDesktopAndroid,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kABASearchJourneys, base::FEATURE_DISABLED_BY_DEFAULT);

const base::FeatureParam<base::TimeDelta> kABASearchJourneysTtl(
    &kABASearchJourneys,
    "aba_search_journeys_ttl",
    base::Minutes(30));

const base::FeatureParam<size_t> kABASearchJourneysMaxRingBufferSize(
    &kABASearchJourneys,
    "aba_search_journeys_max_ring_buffer_size",
    10);

const base::FeatureParam<size_t> kABASearchJourneysMinQueryMatchLength(
    &kABASearchJourneys,
    "aba_search_journeys_min_query_match_length",
    5);

const base::FeatureParam<bool> kABASearchJourneysAllowIntermediateTabs(
    &kABASearchJourneys,
    "aba_search_journeys_allow_intermediate_tabs",
    false);

const base::FeatureParam<size_t> kABASearchJourneysMinWordsWithoutHint(
    &kABASearchJourneys,
    "aba_search_journeys_min_words_without_hint",
    0);

const base::FeatureParam<bool> kABASearchJourneysSuppressWhenSearchTabClosed(
    &kABASearchJourneys,
    "aba_search_journeys_suppress_when_search_tab_closed",
    false);

const base::FeatureParam<base::TimeDelta> kABASearchJourneysMinSearchDwellTime(
    &kABASearchJourneys,
    "aba_search_journeys_min_search_dwell_time",
    base::TimeDelta());

bool IsABASearchJourneysEnabled() {
  return base::FeatureList::IsEnabled(kABASearchJourneys);
}

base::TimeDelta GetABASearchJourneysTtl() {
  if (!IsABASearchJourneysEnabled()) {
    return base::TimeDelta();
  }
  return kABASearchJourneysTtl.Get();
}

size_t GetABASearchJourneysMaxRingBufferSize() {
  if (!IsABASearchJourneysEnabled()) {
    return 0;
  }
  constexpr size_t kMaxRingBufferSize = 50;
  return std::min(kABASearchJourneysMaxRingBufferSize.Get(),
                  kMaxRingBufferSize);
}

size_t GetABASearchJourneysMinQueryMatchLength() {
  if (!IsABASearchJourneysEnabled()) {
    return 0;
  }
  return kABASearchJourneysMinQueryMatchLength.Get();
}

bool ShouldAllowABASearchJourneysIntermediateTabs() {
  return IsABASearchJourneysEnabled() &&
         kABASearchJourneysAllowIntermediateTabs.Get();
}

size_t GetABASearchJourneysMinWordsWithoutHint() {
  if (!IsABASearchJourneysEnabled()) {
    return 0;
  }
  return kABASearchJourneysMinWordsWithoutHint.Get();
}

bool ShouldSuppressABASearchJourneysWhenSearchTabClosed() {
  return IsABASearchJourneysEnabled() &&
         kABASearchJourneysSuppressWhenSearchTabClosed.Get();
}

base::TimeDelta GetABASearchJourneysMinSearchDwellTime() {
  if (!IsABASearchJourneysEnabled()) {
    return base::TimeDelta();
  }
  return std::max(base::TimeDelta(),
                  kABASearchJourneysMinSearchDwellTime.Get());
}

const base::FeatureParam<bool> kABASearchJourneysPartialCopyMatch(
    &kABASearchJourneys,
    "aba_search_journeys_partial_copy_match",
    false);

const base::FeatureParam<int> kABASearchJourneysPartialCopyMatchMinRatioPercent(
    &kABASearchJourneys,
    "aba_search_journeys_partial_copy_match_min_ratio_percent",
    60);

const base::FeatureParam<size_t>
    kABASearchJourneysPartialCopyMatchMaxQueryLength(
        &kABASearchJourneys,
        "aba_search_journeys_partial_copy_match_max_query_length",
        200);

bool IsABASearchJourneysPartialCopyMatchEnabled() {
  return IsABASearchJourneysEnabled() &&
         kABASearchJourneysPartialCopyMatch.Get();
}

int GetABASearchJourneysPartialCopyMatchMinRatioPercent() {
  if (!IsABASearchJourneysPartialCopyMatchEnabled()) {
    return 0;
  }
  const int value = kABASearchJourneysPartialCopyMatchMinRatioPercent.Get();
  if (value <= 0) {
    return kABASearchJourneysPartialCopyMatchMinRatioPercent.default_value;
  }
  return std::min(value, 100);
}

size_t GetABASearchJourneysPartialCopyMatchMaxQueryLength() {
  if (!IsABASearchJourneysPartialCopyMatchEnabled()) {
    return 0;
  }
  constexpr size_t kMaxQueryLength = 500;
  return std::min(kABASearchJourneysPartialCopyMatchMaxQueryLength.Get(),
                  kMaxQueryLength);
}

BASE_FEATURE(kContextualTasksEnableSpatialModelToolbarLayout,
             kEnabledByPinningLaunch);

BASE_FEATURE(kContextualTasksRearchitecture, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksSidePanelRearchitecture,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksSidePanelRearchitectureExpandToFullTab,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksSidePanelAllowWindowOpen,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksEnableStickyConversation,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksClobberActiveTab,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksSidePanelTabState,
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

const base::FeatureParam<bool> kOpenNewTabOnSidePanelLinkClick(
    &kContextualTasksSidePanelTabState,
    "open_new_tab_on_side_panel_link_click",
    true);

bool ShouldOpenNewTabOnSidePanelLinkClick() {
  return base::FeatureList::IsEnabled(kContextualTasksSidePanelTabState) &&
         kOpenNewTabOnSidePanelLinkClick.Get();
}

const base::FeatureParam<bool> kScopeSidePanelStateToTab(
    &kContextualTasksSidePanelTabState,
    "scope_side_panel_state_to_tab",
    true);

bool ShouldScopeSidePanelStateToTab() {
  return base::FeatureList::IsEnabled(kContextualTasksSidePanelTabState) &&
         kScopeSidePanelStateToTab.Get();
}

const base::FeatureParam<bool> kRestoreSidePanelOnTabRestore(
    &kContextualTasksSidePanelTabState,
    "restore_side_panel_on_tab_restore",
    true);

bool ShouldRestoreSidePanelOnTabRestore() {
  return base::FeatureList::IsEnabled(kContextualTasksSidePanelTabState) &&
         kRestoreSidePanelOnTabRestore.Get();
}

BASE_FEATURE(kContextualTasksTabBasedSuggestions,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kContextualTasksNonBlockingUrlNavigation,
             base::FEATURE_ENABLED_BY_DEFAULT);

bool GetIsContextualTasksNonBlockingUrlNavigationEnabled() {
  return base::FeatureList::IsEnabled(kContextualTasksNonBlockingUrlNavigation);
}

BASE_FEATURE(kAllowSignedOutUserInDesktopAndroid,
             base::FEATURE_DISABLED_BY_DEFAULT);

bool IsAllowSignedOutUserInDesktopAndroidEnabled() {
#if BUILDFLAG(IS_ANDROID)
  return base::FeatureList::IsEnabled(kAllowSignedOutUserInDesktopAndroid) &&
         ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_DESKTOP;
#else
  // Desktop platforms admit signed-out users through Lens side panel
  // unification instead; this feature must not widen that behaviour.
  return false;
#endif
}

BASE_FEATURE(kContextualTasksEntryPoints, base::FEATURE_DISABLED_BY_DEFAULT);

const base::FeatureParam<bool> kContextualTasksEntryPointsPageContextMenu(
    &kContextualTasksEntryPoints,
    "page_context_menu",
    true);

const base::FeatureParam<bool> kContextualTasksEntryPointsAppMenu(
    &kContextualTasksEntryPoints,
    "app_menu",
    true);

const base::FeatureParam<bool> kContextualTasksEntryPointsImageContextMenu(
    &kContextualTasksEntryPoints,
    "image_context_menu",
    true);

const base::FeatureParam<bool> kContextualTasksEntryPointsToolbarButton(
    &kContextualTasksEntryPoints,
    "toolbar_button",
    true);

const base::FeatureParam<bool> kContextualTasksEntryPointsForceToolbarButton(
    &kContextualTasksEntryPoints,
    "force_toolbar_button",
    false);

const base::FeatureParam<bool> kContextualTasksEntryPointsOmnibox(
    &kContextualTasksEntryPoints,
    "omnibox",
    true);

const base::FeatureParam<bool>
    kContextualTasksEntryPointsOmniboxContextualSuggestions(
        &kContextualTasksEntryPoints,
        "omnibox_contextual_suggestions",
        true);

bool IsContextualTasksEntryPointsEnabled() {
#if BUILDFLAG(IS_ANDROID)
  return base::FeatureList::IsEnabled(kContextualTasksEntryPoints) &&
         ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_DESKTOP;
#else
  return false;
#endif
}

bool GetIsContextualTasksPdfCitationsEnabled() {
  return base::FeatureList::IsEnabled(kContextualTasksPdfCitations);
}

bool ShouldContextualTasksPrivateApiUseNoAnimation() {
  return base::FeatureList::IsEnabled(kContextualTasksPrivateApiNoAnimation);
}

bool GetIsContextualTasksSearchQueryEnabled() {
  return base::FeatureList::IsEnabled(kContextualTasksSearchQuery);
}

bool GetIsContextualTasksLazyFetchClusterInfoEnabled() {
  return base::FeatureList::IsEnabled(kContextualTasksLazyFetchClusterInfo);
}

bool GetIsContextualTasksWindowTrackingEnabled() {
  return base::FeatureList::IsEnabled(kContextualTasksWindowTracking);
}

bool GetIsContextualTasksUploadChunkingEnabled() {
  return base::FeatureList::IsEnabled(kContextualTasksUploadChunking);
}

bool GetIsContextualTasksWebUiVoiceSearchDesktopAndroidEnabled() {
  return base::FeatureList::IsEnabled(
      kContextualTasksWebUiVoiceSearchDesktopAndroid);
}

bool GetContextualTasksSpatialModelToolbarLayoutEnabled() {
  return base::FeatureList::IsEnabled(
      kContextualTasksEnableSpatialModelToolbarLayout);
}

bool IsStickyConversationEnabled() {
  if (g_sticky_conversation_enabled_override.has_value()) {
    return *g_sticky_conversation_enabled_override;
  }
  return base::FeatureList::IsEnabled(
             kContextualTasksEnableStickyConversation) &&
         ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_PHONE;
}

ScopedStickyConversationEnabledForTesting::
    ScopedStickyConversationEnabledForTesting(bool enabled) {
  CHECK(!g_sticky_conversation_enabled_override.has_value());
  g_sticky_conversation_enabled_override = enabled;
}

ScopedStickyConversationEnabledForTesting::
    ~ScopedStickyConversationEnabledForTesting() {
  g_sticky_conversation_enabled_override.reset();
}

const base::FeatureParam<OverflowMenuItems>::Option
    kContextualTasksSpatialModelToolbarLayoutOverflowItemsOptions[] = {
        {OverflowMenuItems::kAllItems, "all-items"},
        {OverflowMenuItems::kAllWithoutNewThread, "all-without-new-thread"},
};

const base::FeatureParam<OverflowMenuItems>
    kContextualTasksSpatialModelToolbarLayoutOverflowItems(
        &kContextualTasksEnableSpatialModelToolbarLayout,
        "overflow-items",
        OverflowMenuItems::kAllWithoutNewThread,
        &kContextualTasksSpatialModelToolbarLayoutOverflowItemsOptions);

bool GetContextualTasksSpatialModelToolbarLayoutNewThreadInOverflow() {
  return kContextualTasksSpatialModelToolbarLayoutOverflowItems.Get() ==
         OverflowMenuItems::kAllItems;
}

const base::FeatureParam<bool> kContextualTasksLockAndUnlockInputCapability(
    &kContextualTasks,
    "ContextualTasksLockAndUnlockInputCapability",
    true);

const base::FeatureParam<bool> kContextualTasksEnableBasicMode(
    &kContextualTasks,
    "ContextualTasksEnableBasicMode",
    true);

const base::FeatureParam<bool> kContextualTasksBasicModeZOrder(
    &kContextualTasks,
    "ContextualTasksBasicModeZOrder",
    true);

const base::FeatureParam<bool> kContextualTasksEnableCookieSync(
    &kContextualTasks,
    "ContextualTasksEnableCookieSync",
    true);

const base::FeatureParam<bool> kOnlyUseTitlesForSimilarity(
    &kContextualTasksContext,
    "ContextualTasksContextOnlyUseTitles",
    false);

const base::FeatureParam<bool> kDeduplicateRelevantTabsByUrl(
    &kContextualTasksContext,
    "ContextualTasksContextDeduplicateByUrl",
    false);

const base::FeatureParam<double> kTabSelectionScoreThreshold{
    &kContextualTasksContext,
    "ContextualTasksContextTabSelectionScoreThreshold", 0.4};

const base::FeatureParam<double> kContentVisibilityThreshold{
    &kContextualTasksContext,
    "ContextualTasksContextContentVisibilityThreshold", 0.7};

const base::FeatureParam<int> kMaxConversationTurns{
    &kContextualTasksContext, "max_conversation_turns", 5};
const base::FeatureParam<int> kMaxTitlesPerThread{&kContextualTasksContext,
                                                  "max_titles_per_thread", 25};

const base::FeatureParam<bool> kEnablePreviousTabFallback(
    &kContextualTasksContext,
    "ContextualTasksEnablePreviousTabFallback",
    true);

const base::FeatureParam<base::TimeDelta> kPreviousTabRecencyThreshold(
    &kContextualTasksContext,
    "ContextualTasksPreviousTabRecencyThreshold",
    base::Seconds(30));

const base::FeatureParam<std::string> kQueryEmbeddingTask{
    &kContextualTasksContext, "ContextualTasksContextQueryEmbeddingTask", ""};

const base::FeatureParam<bool> kContextualTasksContextSmartTabSharing(
    &kContextualTasksContext,
    "ContextualTasksContextSmartTabSharing",
    false);

const base::FeatureParam<bool>
    kContextualTasksContextSmartTabSharingRearchitecture(
        &kContextualTasksContext,
        "ContextualTasksContextSmartTabSharingRearchitecture",
        false);

const base::FeatureParam<bool> kContextualTasksContextToggleOffAfterSubmit(
    &kContextualTasksContext,
    "ContextualTasksContextToggleOffAfterSubmit",
    false);

const base::FeatureParam<base::TimeDelta> kSmartTabSharingTabSelectionTimeout(
    &kContextualTasksContext,
    "ContextualTasksContextSmartTabSharingTabSelectionTimeout",
    base::Milliseconds(300));

const base::FeatureParam<SmartTabSharingIphFirstTimePromptOption>::Option
    kSmartTabSharingIphFirstTimePromptOptions[] = {
        {SmartTabSharingIphFirstTimePromptOption::kIphFirstTimePromptV1,
         "iphStsFirstTimePromptV1"},
        {SmartTabSharingIphFirstTimePromptOption::kIphFirstTimePromptV2,
         "iphStsFirstTimePromptV2"},
};
const base::FeatureParam<SmartTabSharingIphFirstTimePromptOption>
    kSmartTabSharingIphFirstTimePromptOption(
        &kContextualTasksContext,
        "ContextualTasksContextSmartTabSharingIphFirstTimePromptOption",
        SmartTabSharingIphFirstTimePromptOption::kIphFirstTimePromptV1,
        &kSmartTabSharingIphFirstTimePromptOptions);

const base::FeatureParam<SmartTabSharingIphDefaultOnOption>::Option
    kSmartTabSharingIphDefaultOnOptions[] = {
        {SmartTabSharingIphDefaultOnOption::kIphDefaultOnV1,
         "iphStsDefaultOnV1"},
        {SmartTabSharingIphDefaultOnOption::kIphDefaultOnV2,
         "iphStsDefaultOnV2"},
};
const base::FeatureParam<SmartTabSharingIphDefaultOnOption>
    kSmartTabSharingIphDefaultOnOption(
        &kContextualTasksContext,
        "ContextualTasksContextSmartTabSharingDefaultOnOption",
        SmartTabSharingIphDefaultOnOption::kIphDefaultOnV1,
        &kSmartTabSharingIphDefaultOnOptions);

const base::FeatureParam<SmartTabSharingIphTryItPromoOption>::Option
    kSmartTabSharingIphTryItPromoOptions[] = {
        {SmartTabSharingIphTryItPromoOption::kIphTryItPromoV1,
         "iphStsTryItPromoV1"},
        {SmartTabSharingIphTryItPromoOption::kIphTryItPromoV2,
         "iphStsTryItPromoV2"},
};
const base::FeatureParam<SmartTabSharingIphTryItPromoOption>
    kSmartTabSharingIphTryItPromoOption(
        &kContextualTasksContext,
        "ContextualTasksContextSmartTabSharingIphTryItPromoOption",
        SmartTabSharingIphTryItPromoOption::kIphTryItPromoV1,
        &kSmartTabSharingIphTryItPromoOptions);

const base::FeatureParam<SmartTabSharingMegaplusStringOption>::Option
    kSmartTabSharingMegaplusOptions[] = {
        {SmartTabSharingMegaplusStringOption::kMegaplusV1, "megaplusV1"},
        {SmartTabSharingMegaplusStringOption::kMegaplusV2, "megaplusV2"},
        {SmartTabSharingMegaplusStringOption::kMegaplusV3, "megaplusV3"},
};
const base::FeatureParam<SmartTabSharingMegaplusStringOption>
    kSmartTabSharingMegaplusStringOption(
        &kContextualTasksContext,
        "ContextualTasksContextSmartTabSharingMegaplusStringOption",
        SmartTabSharingMegaplusStringOption::kMegaplusV2,
        &kSmartTabSharingMegaplusOptions);
const base::FeatureParam<double> kContextualTasksContextLoggingSampleRate{
    &kContextualTasksContextLogging, "ContextualTasksContextLoggingSampleRate",
    1.0};

const base::FeatureParam<int> kMinQueryWords{
    &kContextualTasksContext, "ContextualTasksContextMinQueryWords", 3};

// Enables tab auto-chip for contextual tasks.
const base::FeatureParam<bool> kContextualTasksTabAutoSuggestionChipEnabled(
    &kContextualTasks,
    "ContextualTasksTabAutoSuggestionChipEnabled",
    true);

// The base URL for the AI page.
const base::FeatureParam<std::string> kContextualTasksAiPageUrl{
    &kContextualTasks, "contextual-tasks-ai-page-url",
    "https://www.google.com/search?udm=50&sourceid=chrome&ccb=1"};

const base::FeatureParam<std::string> kContextualTasksGeminiBaseUrl{
    &kContextualTasks, "contextual-tasks-gemini-base-url",
    "https://gemini.google.com/app/"};

// The host that any URL loaded in the embedded WebUi page will be routed to.
const base::FeatureParam<std::string> kContextualTasksForcedEmbeddedPageHost{
    &kContextualTasks, "contextual-tasks-forced-embedded-page-host", ""};

// Query parameters forced onto embedded pages in the Contextual Tasks side
// panel (e.g. "hl=ja&cs=1&deb=0").
const base::FeatureParam<std::string> kContextualTasksForcedEmbeddedPageParams(
    &kContextualTasks,
    "contextual-tasks-forced-embedded-page-params",
    "");

// The base domains for the sign in page.
const base::FeatureParam<std::string> kContextualTasksSignInDomains{
    &kContextualTasks, "contextual-tasks-sign-in-domains",
    "login.corp.google.com"};

namespace {

// Enum denoting which entry point can show when enabled.
enum class EntryPointOption {
  kNoEntryPoint,
  kToolbarEphemeralBranded,
};

constexpr base::FeatureParam<EntryPointOption>::Option kEntryPointOptions[] = {
    {EntryPointOption::kNoEntryPoint, "no-entry-point"},
    {EntryPointOption::kToolbarEphemeralBranded, "toolbar-ephemeral-branded"}};

// Controls whether the contextual task page action should show. Kept private
// to this file because a disabled feature's param still reports its default
// value; callers must use
// `IsContextualTasksEphemeralBrandedEntryPointEnabled()`, which also checks
// the feature state.
const base::FeatureParam<EntryPointOption> kShowEntryPoint(
    &kContextualTasksEphemeralBrandedEntryPoint,
    "ContextualTasksEntryPoint",
    kIsPinningLaunched ? EntryPointOption::kToolbarEphemeralBranded
                       : EntryPointOption::kNoEntryPoint,
    &kEntryPointOptions);

}  // namespace

const base::FeatureParam<bool> kEnableRightHandContextualTasksEphemeralButton{
    &kContextualTasksEphemeralBrandedEntryPoint,
    "enable-right-hand-contextual-tasks-ephemeral-button", false};

BASE_FEATURE_PARAM(bool,
                   kEnableCircularEphemeralButtonNextToBatterySaver,
                   &kContextualTasksEphemeralBrandedEntryPoint,
                   kIsPinningLaunched);

constexpr base::FeatureParam<ExpandButtonOption>::Option kExpandButtonOption[] =
    {{ExpandButtonOption::kSidePanelExpandButton, "side-panel-expand-button"},
     {ExpandButtonOption::kToolbarCloseButton, "toolbar-close-button"}};

const base::FeatureParam<ExpandButtonOption> kExpandButtonOptions(
    &kContextualTasks,
    "ContextualTasksExpandButtonOptions",
    ExpandButtonOption::kToolbarCloseButton,
    &kExpandButtonOption);

const base::FeatureParam<bool> kEnableLensInContextualTasks(
    &kContextualTasks,
    "ContextualTasksEnableLensInContextualTasks",
    true);

const base::FeatureParam<bool> kForceGscInTabMode(
    &kContextualTasks,
    "ContextualTasksForceGscInTabMode",
    false);

// The user agent suffix to use for requests from the contextual tasks UI.
// Version 1.0: Initial version/implementation.
// Version 1.1: Client is capable of native suggestions.
// Version 1.2: Client is capable of composebox camouflage.
// Version 1.3: Bug fix for privacy notice on composebox camouflage.
// Version 2.0: M146 respin launch candidate.
// Version 2.1: Enables stratus dark mode colors.
// Version 2.2: Added UI fixes for NLM.
// Version 2.3: UI fixes for transitions from search results.
// Version 2.4: Adds ability to hideInput/restoreInput
// Version 2.5: Support for link click post messages and window.open calls from
//              AIM.
// Version 2.6: Add inverted quote and follow up injected input icons.
// Version 2.7: NLM hidden searchbox bug fixes.
const base::FeatureParam<std::string> kContextualTasksUserAgentSuffix{
    &kContextualTasks, "contextual-tasks-user-agent-suffix", "Cobrowsing/2.7"};

const base::FeatureParam<std::string> kContextualTasksOAuthScopes{
    &kContextualTasksExtraOauthScopes, "ContextualTasksOAuthScopes", ""};

const base::FeatureParam<std::string> kContextualTasksHelpUrl(
    &kContextualTasks,
    "ContextualTasksHelpUrl",
    "https://support.google.com/websearch/");

const base::FeatureParam<std::string> kContextualTasksOverflowMenuHelpUrl(
    &kContextualTasks,
    "ContextualTasksOverflowMenuHelpUrl",
    "https://support.google.com/chrome/answer/17025061");

const base::FeatureParam<std::string> kContextualTasksTabHelpUrl(
    &kContextualTasks,
    "ContextualTasksTabHelpUrl",
    "https://support.google.com/chrome/answer/17025061");

const base::FeatureParam<bool> kEnableProtectedPageError(
    &kContextualTasks,
    "ContextualTasksEnableProtectedPageError",
    true);

const base::FeatureParam<bool> kEnableGhostLoader(&kContextualTasks,
                                                  "EnableGhostLoader",
                                                  true);

const base::FeatureParam<std::string> kContextualTasksOnboardingTooltipHelpUrl(
    &kContextualTasksShowOnboardingTooltip,
    "ContextualTasksOnboardingTooltipHelpUrl",
    "https://support.google.com/chrome?p=AI_tab_share");

const base::FeatureParam<int>
    kContextualTasksShowOnboardingTooltipSessionImpressionCap(
        &kContextualTasksShowOnboardingTooltip,
        "ContextualTasksShowOnboardingTooltipSessionImpressionCap",
        1);

const base::FeatureParam<int>
    kContextualTasksInactiveSidePanelKeepInCacheMinutes(
        &kContextualTasks,
        "ContextualTasksInactiveSidePanelKeepInCacheMinutes",
        1440);

const base::FeatureParam<int> kContextualTasksOnboardingTooltipDismissedCap(
    &kContextualTasksShowOnboardingTooltip,
    "ContextualTasksOnboardingTooltipDismissedCap",
    1);

const base::FeatureParam<int> kContextualTasksAskGTooltipDismissedCap(
    &kContextualTasksShowOnboardingTooltip,
    "ContextualTasksAskGTooltipDismissedCap",
    1);

const base::FeatureParam<int> kContextualTasksAskGTooltipSessionImpressionCap(
    &kContextualTasksShowOnboardingTooltip,
    "ContextualTasksAskGTooltipSessionImpressionCap",
    10);

const base::FeatureParam<int> kContextualTasksOnboardingTooltipImpressionDelay(
    &kContextualTasksShowOnboardingTooltip,
    "ContextualTasksOnboardingTooltipImpressionDelay",
    3000);

const base::FeatureParam<int> kContextualTasksNumSessionsBeforeRequestPinPromo(
    &kContextualTasks,
    "ContextualTasksPinPromoSessionDelay",
    2);

const base::FeatureParam<bool> kEnableContextualTasksSmartCompose(
    &kContextualTasks,
    "ContextualTasksEnableContextualTasksSmartCompose",
    true);

const base::FeatureParam<bool> kContextualTasksEnableNativeZeroStateSuggestions(
    &kContextualTasks,
    "ContextualTasksEnableNativeZeroStateSuggestions",
    true);

const base::FeatureParam<bool> kContextualTasksContextMenuShowAskGoogle(
    &kContextualTasksUpdatedEntryPoints,
    "ContextualTasksContextMenuShowAskGoogle",
    false);

const base::FeatureParam<bool>
    kContextualTasksContextMenuRouteAskGoogleToOmnibox(
        &kContextualTasksUpdatedEntryPoints,
        "ContextualTasksContextMenuRouteAskGoogleToOmnibox",
        false);

const base::FeatureParam<bool> kContextualTasksContextMenuSubmenu(
    &kContextualTasksUpdatedEntryPoints,
    "ContextualTasksContextMenuSubmenu",
    false);

// The URL parameter name to check for NLM mode.
const base::FeatureParam<std::string> kContextualTasksNlmUrlParam{
    &kContextualTasksCustomNlmUi, "ContextualTasksNlmUrlParam", "ajid"};

const base::FeatureParam<std::string> kContextualTasksDisplayUrlScheme(
    &kContextualTasks,
    "ContextualTasksDisplayUrlScheme",
    "chrome");

const base::FeatureParam<std::string> kContextualTasksDisplayUrlHost(
    &kContextualTasks,
    "ContextualTasksDisplayUrlHost",
    "google.com");

const base::FeatureParam<std::string> kContextualTasksDisplayUrlPath(
    &kContextualTasks,
    "ContextualTasksDisplayUrlPath",
    "/search");

const base::FeatureParam<bool> kContextualTasksShowExpandedSecurityChip(
    &kContextualTasks,
    "ContextualTasksShowExpandedSecurityChip",
    false);

const base::FeatureParam<bool>
    kContextualTasksForceBasicModeIfOpeningThreadHistory(
        &kContextualTasks,
        "ContextualTasksForceBasicModeIfOpeningThreadHistory",
        true);

int GetContextualTasksShowOnboardingTooltipSessionImpressionCap() {
  if (!base::FeatureList::IsEnabled(kContextualTasksShowOnboardingTooltip)) {
    return 0;
  }
  return kContextualTasksShowOnboardingTooltipSessionImpressionCap.Get();
}

int GetContextualTasksOnboardingTooltipDismissedCap() {
  if (!base::FeatureList::IsEnabled(kContextualTasksShowOnboardingTooltip)) {
    return 0;
  }
  if (base::FeatureList::IsEnabled(kContextualTasksBypassDismissedCap)) {
    return std::numeric_limits<int>::max();
  }
  return kContextualTasksOnboardingTooltipDismissedCap.Get();
}

int GetContextualTasksAskGTooltipDismissedCap() {
  if (!base::FeatureList::IsEnabled(kContextualTasksShowOnboardingTooltip)) {
    return 0;
  }
  if (base::FeatureList::IsEnabled(kContextualTasksBypassDismissedCap)) {
    return std::numeric_limits<int>::max();
  }
  return kContextualTasksAskGTooltipDismissedCap.Get();
}

int GetContextualTasksAskGTooltipSessionImpressionCap() {
  if (!base::FeatureList::IsEnabled(kContextualTasksShowOnboardingTooltip)) {
    return 0;
  }
  return kContextualTasksAskGTooltipSessionImpressionCap.Get();
}

int GetContextualTasksOnboardingTooltipImpressionDelay() {
  return kContextualTasksOnboardingTooltipImpressionDelay.Get();
}

int ContextualTasksInactiveSidePanelKeepInCacheMinutes() {
  if (!IsContextualTasksUIEnabled()) {
    return 0;
  }
  return kContextualTasksInactiveSidePanelKeepInCacheMinutes.Get();
}

bool IsContextualTasksPinButtonInToolbarEnabled() {
  return base::FeatureList::IsEnabled(kEnableContextualTasksPinButtonInToolbar);
}

bool IsContextualTasksPinningV2Enabled() {
  return base::FeatureList::IsEnabled(kContextualTasksPinningV2);
}

bool IsContextualTasksPinningV2LensToolbarButtonEnabled() {
  return IsContextualTasksPinningV2Enabled() &&
         base::FeatureList::IsEnabled(
             kContextualTasksPinningV2LensToolbarButton);
}

bool IsContextualTasksEphemeralPinButtonRefactorEnabled() {
  return IsContextualTasksPinningV2Enabled() &&
         base::FeatureList::IsEnabled(
             kContextualTasksEphemeralPinButtonRefactor);
}

bool IsEphemeralPinningVisibleWhenPermanentlyPinnedEnabled() {
  return base::FeatureList::IsEnabled(
             kEphemeralPinningVisibleWhenPermanentlyPinned) &&
         !IsContextualTasksEphemeralPinButtonRefactorEnabled();
}

bool IsContextualTasksEphemeralBrandedEntryPointEnabled() {
  // A disabled feature's params still report their default values, so the
  // feature state has to be checked explicitly for it to work as a killswitch.
  return base::FeatureList::IsEnabled(
             kContextualTasksEphemeralBrandedEntryPoint) &&
         kShowEntryPoint.Get() == EntryPointOption::kToolbarEphemeralBranded;
}

bool IsContextualTasksEphemeralEntryPointEnabled() {
  return IsContextualTasksEphemeralBrandedEntryPointEnabled() ||
         IsContextualTasksEphemeralPinButtonRefactorEnabled();
}

bool IsContextualTasksPinnedButtonActiveIndicatorEnabled() {
  return base::FeatureList::IsEnabled(
      kContextualTasksPinnedButtonActiveIndicator);
}

bool IsContextualTasksPinnedButtonActiveIndicatorCircleHighlightEnabled() {
  return IsContextualTasksPinnedButtonActiveIndicatorEnabled() &&
         kContextualTasksPinnedButtonActiveIndicatorCircleHighlight.Get();
}

bool IsContextualTasksPinButtonOnSrpEnabled() {
  return base::FeatureList::IsEnabled(kEnableContextualTasksPinButtonOnSrp);
}

int GetContextualTasksNumSessionsBeforeRequestPinPromo() {
  return kContextualTasksNumSessionsBeforeRequestPinPromo.Get();
}

bool GetIsProtectedPageErrorEnabled() {
  return kEnableProtectedPageError.Get();
}

bool GetIsGhostLoaderEnabled() {
  return kEnableGhostLoader.Get();
}

bool ShouldForceBasicModeIfOpeningThreadHistory() {
  return kContextualTasksForceBasicModeIfOpeningThreadHistory.Get();
}

bool ShouldForceGscInTabMode() {
  return kForceGscInTabMode.Get();
}

bool ShouldForceCountryCodeUS() {
  return base::FeatureList::IsEnabled(kContextualTasksForceCountryCodeUS);
}

std::string GetContextualTasksAiPageUrl() {
  return kContextualTasksAiPageUrl.Get();
}

std::string GetContextualTasksGeminiBaseUrl() {
  return kContextualTasksGeminiBaseUrl.Get();
}

std::string GetContextualTasksDisplayUrlScheme() {
  return kContextualTasksDisplayUrlScheme.Get();
}

std::string GetContextualTasksDisplayUrlHost() {
  return kContextualTasksDisplayUrlHost.Get();
}

std::string GetContextualTasksDisplayUrlPath() {
  return kContextualTasksDisplayUrlPath.Get();
}

bool ShouldShowExpandedSecurityChip() {
  return kContextualTasksShowExpandedSecurityChip.Get();
}

std::optional<HostOverride> GetForcedEmbeddedPageHost() {
  std::optional<HostOverride> host_override =
      GetForcedEmbeddedPageHostOverride().has_value()
          ? GetForcedEmbeddedPageHostOverride()
          : HostOverride::FromString(
                kContextualTasksForcedEmbeddedPageHost.Get());

  if (!host_override.has_value()) {
    return std::nullopt;
  }

  // If there's a non-empty host, ensure that it is only ever going to a
  // google.com domain. If not, return std::nullopt.
  // LINT.IfChange(AllowedHosts)
  const std::string& host = host_override->host;
  if (!(base::EndsWith(host, ".google.com") ||
        base::EndsWith(host, ".googlers.com") || host == "google.com" ||
        host == "googlers.com")) {
    return std::nullopt;
  }
  // LINT.ThenChange(//chrome/browser/resources/contextual_tasks/internals/app.ts:AllowedHosts)

  return host_override;
}

void SetForcedEmbeddedPageHostOverride(
    std::optional<HostOverride> host_override) {
  GetForcedEmbeddedPageHostOverride() = std::move(host_override);
}

bool IsValidForcedEmbeddedPageParam(std::string_view key,
                                    std::string_view value) {
  // LINT.IfChange(ForcedParamValidation)
  return !key.empty() && key.find('\'') == std::string_view::npos &&
         !HasAsciiControlChar(key) && !HasAsciiControlChar(value);
  // LINT.ThenChange(//chrome/browser/resources/contextual_tasks/internals/app.ts:ForcedParamValidation)
}

const base::flat_map<std::string, std::string>& GetForcedEmbeddedPageParams() {
  CachedForcedEmbeddedPageParams& cache = GetCachedForcedEmbeddedPageParams();
  std::string raw_params = kContextualTasksForcedEmbeddedPageParams.Get();
  if (raw_params != cache.raw_params) {
    cache.parsed_params = ParseForcedEmbeddedPageParams(raw_params);
    cache.raw_params = std::move(raw_params);
  }
  return cache.parsed_params;
}

std::vector<std::string> GetContextualTasksSignInDomains() {
  return base::SplitString(kContextualTasksSignInDomains.Get(), ",",
                           base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
}

bool GetIsContextualTasksNextboxContextMenuEnabled() {
  return base::FeatureList::IsEnabled(kContextualTasksContextMenu);
}

const base::FeatureParam<std::string> kContextualTasksNextboxImageFileTypes{
    &kContextualTasksContextMenu, "ContextualTasksNextboxImageFileTypes",
    // The `.heic` and `.heif` extensions are listed explicitly because the
    // file picker cannot map the HEIC/HEIF MIME types to extensions on all
    // platforms (e.g. Windows without the HEIF extension installed).
    "image/jpeg,image/png,image/heic,image/heif,.heic,.heif"};

const base::FeatureParam<std::string>
    kContextualTasksNextboxAttachmentFileTypes{
        &kContextualTasksContextMenu,
        "ContextualTasksNextboxAttachmentFileTypes",
        "text/plain,application/pdf"};

const base::FeatureParam<int> kContextualTasksNextboxMaxFileSize{
    &kContextualTasksContextMenu, "ContextualTasksNextboxMaxFileSize",
    100 * 1024 * 1024};

bool GetIsContextualTasksSuggestionsEnabled() {
  return base::FeatureList::IsEnabled(kContextualTasksSuggestionsEnabled);
}

base::TimeDelta GetSmartTabSharingTabSelectionTimeout() {
  if (kSmartTabSharingTabSelectionTimeout.Get().is_positive()) {
    return kSmartTabSharingTabSelectionTimeout.Get();
  }
  return base::Milliseconds(300);
}

bool ShouldToggleOffAfterSubmit() {
  return kContextualTasksContextToggleOffAfterSubmit.Get();
}

bool GetIsTabAutoSuggestionChipEnabled() {
  return kContextualTasksTabAutoSuggestionChipEnabled.Get();
}

bool GetEnableLensInContextualTasks() {
  return IsContextualTasksUIEnabled() && kEnableLensInContextualTasks.Get();
}

std::string GetContextualTasksUserAgentSuffix() {
  return kContextualTasksUserAgentSuffix.Get();
}

bool ShouldLogContextualTasksContextQuality() {
  if (!base::FeatureList::IsEnabled(kContextualTasksContextLogging)) {
    return false;
  }
  return base::RandDouble() <= kContextualTasksContextLoggingSampleRate.Get();
}

std::string GetContextualTasksOnboardingTooltipHelpUrl() {
  return kContextualTasksOnboardingTooltipHelpUrl.Get();
}

std::string GetContextualTasksHelpUrl() {
  return kContextualTasksHelpUrl.Get();
}

std::string GetContextualTasksOverflowMenuHelpUrl() {
  return kContextualTasksOverflowMenuHelpUrl.Get();
}

std::string GetContextualTasksTabHelpUrl() {
  return kContextualTasksTabHelpUrl.Get();
}

bool GetEnableContextualTasksSmartCompose() {
  return base::FeatureList::IsEnabled(kContextualTasks) &&
         kEnableContextualTasksSmartCompose.Get();
}

bool GetEnableNativeZeroStateSuggestions() {
  return kContextualTasksEnableNativeZeroStateSuggestions.Get();
}

std::string GetContextualTasksNlmUrlParam() {
  return kContextualTasksNlmUrlParam.Get();
}

bool IsCustomNlmUiEnabled() {
  return base::FeatureList::IsEnabled(kContextualTasksCustomNlmUi);
}

bool GetIsBasicModeEnabled() {
  return kContextualTasksEnableBasicMode.Get();
}

bool ShouldEnableBasicModeZOrder() {
  return kContextualTasksBasicModeZOrder.Get();
}

bool ShouldEnableCookieSync() {
  return kContextualTasksEnableCookieSync.Get();
}

bool ShouldEnableCookiePrefetch() {
  return base::FeatureList::IsEnabled(kContextualTasksCookiePrefetch);
}

bool ShouldEnableLockAndUnlockInputCapability() {
  return base::FeatureList::IsEnabled(kContextualTasks) &&
         kContextualTasksLockAndUnlockInputCapability.Get();
}

bool GetEnableFileHint() {
  return base::FeatureList::IsEnabled(kContextualTasksEnableFileHint);
}

bool GetEnableComposeboxJumpFix() {
  return base::FeatureList::IsEnabled(kContextualTasksComposeboxJumpFix);
}

ExpandButtonOption GetExpandButtonOption() {
  return kExpandButtonOptions.Get();
}

bool GetEnableRightHandContextualTasksEphemeralButton() {
  return kEnableRightHandContextualTasksEphemeralButton.Get();
}

bool IsRoundedClipPathEnabled() {
  return base::FeatureList::IsEnabled(kContextualTasksRoundedClipPath);
}

bool GetIsWebpageApcComparisonEnabled() {
  return base::FeatureList::IsEnabled(kContextualTasksWebpageApcComparison);
}

bool IsContextualTasksRearchitectureEnabled() {
  return base::FeatureList::IsEnabled(kContextualTasksRearchitecture);
}

bool IsContextualTasksSidePanelRearchitectureEnabled() {
  return base::FeatureList::IsEnabled(kContextualTasksSidePanelRearchitecture);
}

bool IsContextualTasksSidePanelRearchitectureExpandToFullTabEnabled() {
  return IsContextualTasksSidePanelRearchitectureEnabled() &&
         base::FeatureList::IsEnabled(
             kContextualTasksSidePanelRearchitectureExpandToFullTab);
}

bool IsContextualTasksSidePanelAllowWindowOpenEnabled() {
  return IsContextualTasksSidePanelRearchitectureEnabled() &&
         base::FeatureList::IsEnabled(kContextualTasksSidePanelAllowWindowOpen);
}

bool IsContextualTasksClobberActiveTabEnabled() {
  return base::FeatureList::IsEnabled(kContextualTasksClobberActiveTab);
}

bool IsContextualTasksTabBasedSuggestionsEnabled() {
  return base::FeatureList::IsEnabled(kContextualTasksTabBasedSuggestions);
}

const base::FeatureParam<std::string> kContextualTasksSearchCapabilitiesVersion{
    &kContextualTasksRearchitecture,
    "contextual-tasks-search-capabilities-version",
    kContextualTasksSearchCapabilitiesDefaultVersion};

std::string GetContextualTasksSearchCapabilitiesVersion() {
  return kContextualTasksSearchCapabilitiesVersion.Get();
}

bool IsContextualTasksUnboundedMenuEnabled() {
  return base::FeatureList::IsEnabled(kContextualTasksUnboundedMenu) ||
         IsContextualTasksSidePanelRearchitectureEnabled();
}

bool IsContextualTasksSingleTabMenuItemEnabled() {
  return base::FeatureList::IsEnabled(kContextualTasksSingleTabMenuItem);
}

// If enabled, the Contextual Tasks side panel toolbar and the tab picker show a
// button that opens a form to file dogfood feedback.
const base::FeatureParam<bool> kContextualTasksDogfoodFeedback{
    &kContextualTasks, "ContextualTasks_DogfoodFeedback", false};

bool IsContextualTasksDogfoodFeedbackEnabled() {
  return kContextualTasksDogfoodFeedback.Get();
}

bool IsContextualTasksFormFactorSupported() {
#if BUILDFLAG(IS_ANDROID)
  // Supported on desktop Android only; not supported on phones and tablets.
  return ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_DESKTOP;
#else
  // Supported on all desktop platforms (Windows, Mac, Linux, ChromeOS).
  return true;
#endif
}

bool IsContextualTasksUIEnabled() {
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  return true;
#else
  if (!IsContextualTasksFormFactorSupported()) {
    return false;
  }
  return base::FeatureList::IsEnabled(kContextualTasksSidePanel) ||
         base::FeatureList::IsEnabled(kContextualTasks) ||
         base::FeatureList::IsEnabled(kContextualTasksRearchitecture) ||
         base::FeatureList::IsEnabled(kContextualTasksSidePanelRearchitecture);
#endif
}

namespace flag_descriptions {

const char kContextualTasksPrivateApiNoAnimationName[] =
    "Contextual Tasks Private API No Animation";
const char kContextualTasksPrivateApiNoAnimationDescription[] =
    "Disable animation when opening Contextual Tasks side panel from the "
    "private API.";

const char kContextualTasksName[] = "Contextual Tasks";
const char kContextualTasksDescription[] =
    "Enable the contextual tasks feature.";

const char kContextualTasksSidePanelName[] = "Contextual Tasks Side Panel";
const char kContextualTasksSidePanelDescription[] =
    "Enable the contextual tasks side panel infrastructure without enabling "
    "full Contextual Tasks capabilities.";

const char kContextualTasksSidePanelDefaultRightName[] =
    "Contextual Tasks Side Panel Default Right";
const char kContextualTasksSidePanelDefaultRightDescription[] =
    "Aligns the Contextual Tasks (Search in Chrome) side panel to the right "
    "hand side by default.";

const char kContextualTasksContextName[] = "Contextual Tasks Context";
const char kContextualTasksContextDescription[] =
    "Enables relevant context determination for contextual tasks.";

const char kContextualTasksContextMultiTurnTabRelevanceName[] =
    "Contextual Tasks Context Multi-Turn Tab Relevance";
const char kContextualTasksContextMultiTurnTabRelevanceDescription[] =
    "Enables multi-turn tab relevance model for contextual tasks.";

const char kContextualTasksSearchQueryName[] = "Contextual Tasks Search Query";
const char kContextualTasksSearchQueryDescription[] =
    "Enables forwarding the search query parameter 'q' in contextual tasks.";

const char kContextualTasksContextLibraryName[] =
    "Contextual Tasks Context Library";
const char kContextualTasksContextLibraryDescription[] =
    "Enables integration with the server side context library.";

const char kContextualTasksSuggestionsEnabledName[] =
    "Contextual Tasks Suggestions Enabled";
const char kContextualTasksSuggestionsEnabledDescription[] =
    "Enables suggestions for contextual tasks.";

const char kContextualTasksBackButtonExpandsSidePanelName[] =
    "Contextual Tasks Back Button Expands Side Panel";
const char kContextualTasksBackButtonExpandsSidePanelDescription[] =
    "Enables expanding the side panel on back navigations.";

const char kContextualTasksCloseTabExpandsSidePanelName[] =
    "Contextual Tasks Close Tab Expands Side Panel";
const char kContextualTasksCloseTabExpandsSidePanelDescription[] =
    "Enables expanding the contextual tasks side panel on close tab actions.";

const char kContextualTasksCookiePrefetchName[] =
    "Contextual Tasks Cookie Prefetch";
const char kContextualTasksCookiePrefetchDescription[] =
    "Enables prefetching of cookies for contextual tasks.";

const char kEnableContextualTasksPinButtonInToolbarName[] =
    "Contextual Tasks Pin Button In Toolbar";
const char kEnableContextualTasksPinButtonInToolbarDescription[] =
    "Enables the pin button in the toolbar for contextual tasks.";

const char kEnableContextualTasksPinButtonOnSrpName[] =
    "Contextual Tasks Pin Button On SRP";
const char kEnableContextualTasksPinButtonOnSrpDescription[] =
    "Enables the option to pin the contextual tasks shortcut from the side "
    "panel header when viewing the search results page (SRP).";

const char kContextualTasksPinningV2Name[] = "Contextual Tasks Pinning V2";
const char kContextualTasksPinningV2Description[] =
    "Consolidates the pinning and ephemeral toolbar buttons for the new "
    "right-hand Search in Chrome (SiC) side panel.";

const char kContextualTasksEphemeralPinButtonRefactorName[] =
    "Contextual Tasks Ephemeral Pin Button Refactor";
const char kContextualTasksEphemeralPinButtonRefactorDescription[] =
    "Routes the unpinned Contextual Tasks ephemeral toolbar button through "
    "PinnedToolbarActions in Pinning V2 instead of ContextualTasksButton.";

const char kContextualTasksPinnedButtonActiveIndicatorName[] =
    "Contextual Tasks Pinned Button Active Indicator";
const char kContextualTasksPinnedButtonActiveIndicatorDescription[] =
    "Highlights the permanent pinned contextual tasks toolbar button in blue "
    "with an underline indicator when the active tab has an ongoing thread or "
    "session.";

const char kContextualTasksHideMenuOnAiPageName[] =
    "Contextual Tasks Hide Menu On AI Page";
const char kContextualTasksHideMenuOnAiPageDescription[] =
    "Hides the 3-dot (overflow) menu when viewing an AI page in the side "
    "panel. The menu is still shown for lens flows.";

const char kContextualTasksEnableSpatialModelToolbarLayoutName[] =
    "Contextual Tasks Enable Spatial Model Toolbar Layout";
const char kContextualTasksEnableSpatialModelToolbarLayoutDescription[] =
    "Enables the spatial model toolbar layout for contextual tasks.";

const char kContextualTasksRearchitectureName[] =
    "Contextual Tasks Rearchitecture";
const char kContextualTasksRearchitectureDescription[] =
    "Enables composebox embedded in AIM main frame, new auth,"
    " and new side panel and ghost loader for contextual tasks.";

const char kContextualTasksEphemeralBrandedEntryPointName[] =
    "Contextual Tasks Ephemeral Branded Entry Point";
const char kContextualTasksEphemeralBrandedEntryPointDescription[] =
    "Enables the ephemeral branded entry point for contextual tasks.";
const char kContextualTasksUpdatedEntryPointsName[] =
    "Contextual Tasks Updated Entry Points";
const char kContextualTasksUpdatedEntryPointsDescription[] =
    "Enables updated entry points for contextual tasks.";
const char kContextualTasksSidePanelRearchitectureName[] =
    "Contextual Tasks Side Panel Rearchitecture";
const char kContextualTasksSidePanelRearchitectureDescription[] =
    "Enables the side panel rearchitecture for contextual tasks.";

const char kContextualTasksClobberActiveTabName[] =
    "Contextual Tasks Clobber Active Tab";
const char kContextualTasksClobberActiveTabDescription[] =
    "Enables clicking links in the contextual tasks side panel to clobber the "
    "active tab instead of opening in a new tab.";

const char kContextualTasksTabBasedSuggestionsName[] =
    "Contextual Tasks Tab-Based Suggestions";
const char kContextualTasksTabBasedSuggestionsDescription[] =
    "Enables sending attached tab context tokens to Search for tab-based "
    "query suggestions.";

const char kContextualTasksSingleTabMenuItemName[] =
    "Contextual Tasks Single Tab Menu Item";
const char kContextualTasksSingleTabMenuItemDescription[] =
    "Shows the most recent tab as a single menu item above \"Add tabs\" in "
    "the Contextual Tasks tab picker.";

const char kContextualTasksSidePanelTabStateName[] =
    "Contextual Tasks Side Panel Tab State";
const char kContextualTasksSidePanelTabStateDescription[] =
    "Enables tab-specific contextual tasks side panel state. Clicking links in "
    "the side panel opens a new tab instead of focusing an existing tab with "
    "the same URL.";

const char kContextualTasksBypassDismissedCapName[] =
    "Contextual Tasks Bypass Dismissed Cap";
const char kContextualTasksBypassDismissedCapDescription[] =
    "Debugging flag that bypasses the dismissal count limit for contextual "
    "tasks tooltips, allowing them to be shown even after the user has "
    "dismissed them.";

const char kEphemeralPinningVisibleWhenPermanentlyPinnedName[] =
    "Contextual Tasks Ephemeral Pinning Visible When Permanently Pinned";
const char kEphemeralPinningVisibleWhenPermanentlyPinnedDescription[] =
    "Keeps the ephemeral contextual tasks button visible even when the "
    "permanent button is pinned in the toolbar.";

const char kContextualTasksEphemeralButtonContextMenuName[] =
    "Contextual Tasks Ephemeral Button Context Menu";
const char kContextualTasksEphemeralButtonContextMenuDescription[] =
    "Enables a context menu on the ephemeral contextual tasks toolbar button "
    "to remove it from the toolbar.";

const char kContextualTasksEphemeralButtonAutoDismissName[] =
    "Contextual Tasks Ephemeral Button Auto Dismiss";
const char kContextualTasksEphemeralButtonAutoDismissDescription[] =
    "Automatically dismisses the ephemeral contextual tasks toolbar button "
    "after a period of inactivity.";

const char kContextualTasksUnifyPinButtonLogosName[] =
    "Unify SIC Pin Button Logos";
const char kContextualTasksUnifyPinButtonLogosDescription[] =
    "Unifies the logo (Spark, Super G, or Gray Super G) used across the "
    "Contextual Tasks (Search in Chrome) permanent toolbar and ephemeral pin "
    "buttons.";

// LINT.IfChange(PinningStringVariantDescription)
const char kContextualTasksPinningStringVariantsName[] =
    "Contextual Tasks Pinning String Variants";
const char kContextualTasksPinningStringVariantsDescription[] =
    "Selects the user-facing string variant ('Google Search AI Mode', "
    "'Google Search side panel', 'Google Search in side panel', "
    "'Google Search in Chrome', or 'Google Search panel') used across "
    "Contextual Tasks pinning, tooltips, IPH, and tutorial strings.";
// LINT.ThenChange(
//   //chrome/browser/about_flags.cc:PinningStringVariant,
//   //components/contextual_tasks/public/features.cc:PinningStringVariant,
//   //components/contextual_tasks/public/features.h:PinningStringVariant
// )

const char kABASearchJourneysName[] = "ABA Search Journeys";
const char kABASearchJourneysDescription[] =
    "Enables offering to reopen a search answer in the Contextual Tasks side "
    "panel.";

const char kAllowSignedOutUserInDesktopAndroidName[] =
    "Contextual Tasks Allow Signed-Out User In Desktop Android";
const char kAllowSignedOutUserInDesktopAndroidDescription[] =
    "Allows signed-out users to use side panel cobrowse on Desktop Android.";

const char kContextualTasksEntryPointsName[] =
    "Contextual Tasks Entry Points on Desktop Android";
const char kContextualTasksEntryPointsDescription[] =
    "Enables Contextual Search (Ask Google) entry points in the page context "
    "menu, app menu, image context menu, toolbar button, and omnibox on "
    "Desktop Android.";

}  // namespace flag_descriptions

}  // namespace contextual_tasks

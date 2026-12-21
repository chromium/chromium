// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OMNIBOX_COMMON_COMPOSEBOX_FEATURES_H_
#define COMPONENTS_OMNIBOX_COMMON_COMPOSEBOX_FEATURES_H_

#include <cstdint>
#include <string>
#include <string_view>

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"

namespace omnibox {

// If enabled, this feature will enable an updated tab context management UI.
// - The Composebox Context Menu will show the current and most recent tabs in a
// flyover.
// - Tab favicon chips will show next to the "+" button and in the context menu
// instead of in the co-browse tool bar and RHS dropdown.
BASE_DECLARE_FEATURE(kContextManagementInComposebox);

// If enabled, this feature will gate the functionality of removing the existing
// tab chips from the composebox and instead add favicon coins next to the "+"
// button.
BASE_DECLARE_FEATURE(kTabFaviconChipsToCoins);

// Gates context menu and favicon coins for omnibox.
BASE_DECLARE_FEATURE(kContextManagementInOmnibox);

// If enabled, the impressions of the context menu animation will be capped.
BASE_DECLARE_FEATURE(kContextMenuAnimationLimiting);

// If enabled, skills are enabled in the composebox/searchbox for Contextual
// Tasks.
BASE_DECLARE_FEATURE(kComposeboxSkillsContextualTasks);

// If enabled, skills are enabled in the composebox/searchbox for NTP.
BASE_DECLARE_FEATURE(kComposeboxSkillsNtp);

// If enabled, skills are enabled in the composebox/searchbox for Omnibox
// Everywhere.
BASE_DECLARE_FEATURE(kComposeboxSkillsOmniboxEverywhere);

// If enabled, skills are enabled in the composebox/searchbox for Omnibox Popup.
BASE_DECLARE_FEATURE(kComposeboxSkillsOmniboxPopup);

// If enabled, richer suggestions (e.g. image grids) for tools such as Create
// Image will be shown in the Realbox Composebox.
BASE_DECLARE_FEATURE(kComposeboxRichImageSuggestionsRealbox);

// If enabled, richer suggestions (e.g. image grids) for tools such as Create
// Image will be shown in the Omnibox Composebox.
BASE_DECLARE_FEATURE(kComposeboxRichImageSuggestionsOmnibox);

// If enabled, persists the AIM button in the Realbox Composebox.
BASE_DECLARE_FEATURE(kComposeboxPersistentAimButtonRealbox);
// If enabled, persists the AIM button in the Omnibox Composebox.
BASE_DECLARE_FEATURE(kComposeboxPersistentAimButtonOmnibox);
// If enabled, shows an X icon on the persistent AIM button. Only effective if
// the persistent AIM button is also enabled for the surface.
BASE_DECLARE_FEATURE(kComposeboxPersistentAimButtonWithX);

// If enabled, dynamically routes Realbox Composebox queries between SRP and AIM
// based on active tools, models, and inputs.
BASE_DECLARE_FEATURE(kDynamicAimFulfillmentRealbox);
// If enabled, dynamically routes Omnibox Composebox queries between SRP and AIM
// based on active tools, models, and inputs.
BASE_DECLARE_FEATURE(kDynamicAimFulfillmentOmnibox);
// If enabled, dynamically routes Android Omnibox Composebox ("Fusebox" in the
// Android code) queries (phones, tablets and Aluminium) between SRP and AIM
// based on active tools, models, and inputs.
BASE_DECLARE_FEATURE(kDynamicAimFulfillmentAndroidOmnibox);
// Main switch for dynamic AIM fulfillment, and the settings all surfaces share.
// A surface uses dynamic AIM fulfillment only if this feature and that
// surface's feature above are both enabled; with this feature disabled, every
// composebox query routes to AIM as before.
BASE_DECLARE_FEATURE(kDynamicAimFulfillment);
// Which attached inputs may go to the Search results page: "none",
// "single_image", "multi_image", "any_combination_images_files",
// "any_combination_images_files_tabs", "any_combination_images_files_drive" or
// "any_combination_all_types".
extern const base::FeatureParam<std::string> kDynamicAimFulfillmentSrpInputMode;
// Whether to use the mode sent by the server, when present, instead of
// `srp_input_mode`.
extern const base::FeatureParam<bool> kDynamicAimFulfillmentUseServerInputRules;
// Whether dynamic AIM fulfillment is enabled for the Realbox / Omnibox /
// Android Omnibox Composebox: `kDynamicAimFulfillment` and the surface's
// feature are both enabled.
bool IsDynamicAimFulfillmentEnabledForRealbox();
bool IsDynamicAimFulfillmentEnabledForOmnibox();
bool IsDynamicAimFulfillmentEnabledForAndroidOmnibox();

// If enabled, clicking outside the Realbox Composebox closes the suggestions
// dropdown and restores page interaction while keeping the Composebox open.
BASE_DECLARE_FEATURE(kComposeboxRealboxOutsideClick);

// If enabled, suggest requests for multifile inputs will include the cinpts CGI
// param.
BASE_DECLARE_FEATURE(kSuggestRequestSendsMultifileCgiParam);

// If enabled, unselects the active suggestion match when Tab navigation moves
// focus out of the composebox dropdown.
BASE_DECLARE_FEATURE(kComposeboxUnselectMatchOnTabExit);

// If enabled, personalizes the composebox placeholder hint text with the user's
// given name when browser and AIM identities match.
BASE_DECLARE_FEATURE(kComposeboxPersonalizedHintText);

// If enabled, enforces a separate maximum file size limit (default 20 MiB) on
// image uploads in the Composebox.
BASE_DECLARE_FEATURE(kComposeboxImageFileSizeLimit);

// Maximum file size in bytes for image uploads when
// `kComposeboxImageFileSizeLimit` is enabled (defaults to 20 MiB).
extern const base::FeatureParam<int> kComposeboxImageMaxSizeBytes;

// If true, `kComposeboxImageMaxSizeBytes` applies to all image uploads (Option
// B). If false, it applies only to HEIC/HEIF (`image/heic`, `image/heif`)
// uploads while other image types fall back to the general attachment size
// limit (Option A).
extern const base::FeatureParam<bool> kComposeboxLimitAllImages;

// Returns whether `mime_type` is a HEIC/HEIF image MIME type (`image/heic` or
// `image/heif`, case-insensitive).
bool IsComposeboxHeifMimeType(std::string_view mime_type);

// Returns whether the image-specific file size limit should be applied for a
// file with `mime_type` (or when `is_image` is true).
bool ShouldUseComposeboxImageFileSizeLimit(std::string_view mime_type,
                                           bool is_image = false);

// Returns the effective maximum allowed file size in bytes for a file with
// `mime_type` (or when `is_image` is true), given `max_attachment_size` for
// general attachments.
uint64_t GetComposeboxMaxFileSizeBytes(std::string_view mime_type,
                                       bool is_image,
                                       uint64_t max_attachment_size);

// Parameter determining the daily limit for the context menu animation.
extern const base::FeatureParam<int> kContextMenuAnimationDailyLimit;

// Parameter determining the lifetime limit for the context menu animation.
extern const base::FeatureParam<int> kContextMenuAnimationLifetimeLimit;

// If enabled, the composebox context menu will stay open on selection for
// realbox.
extern const base::FeatureParam<bool> kKeepMenuOpenOnTabSelectForRealbox;

// If enabled, previously-submitted tabs can be deselected in the composebox
// context menu.
extern const base::FeatureParam<bool>
    kContextManagementInComposeboxEnableTabDeselection;

// Helper to check if tab deselection is enabled, which requires the parent
// feature kContextManagementInComposebox to be enabled and the param to be
// true.
bool IsTabDeselectionInComposeboxEnabled();

// If enabled, tooltips will be shown in the composebox context menu.
BASE_DECLARE_FEATURE(kComposeboxContextMenuTooltips);

// Helper to check if context menu tooltips are enabled in the composebox.
bool IsContextMenuTooltipsInComposeboxEnabled();

// If enabled, the current/recent tab is shown as a standalone menu item at the
// top of the composebox context menu, above the "Add tabs" flyout entry on
// Realbox, Omnibox, and SiC Side Panel.
extern const base::FeatureParam<bool>
    kContextManagementInComposeboxSingleTabMenuItem;

// Helper to check if the single tab menu item is enabled, which requires the
// parent feature kContextManagementInComposebox to be enabled and the param to
// be true.
bool IsSingleTabMenuItemInComposeboxEnabled();

// If false, hides the "Tabs" header above the single tab menu item in the
// composebox context menu on Realbox, Omnibox, and SiC Side Panel. It has no
// helper that requires kContextManagementInComposebox, so the header is
// unchanged when the feature is disabled.
extern const base::FeatureParam<bool> kContextManagementInComposeboxTabsHeader;

// If enabled, tab context state in the composebox is driven by the backend
// session handle (`OnTabContextUpdated`) rather than tracked separately on the
// frontend.
extern const base::FeatureParam<bool>
    kContextManagementInComposeboxTabStateUnification;

// Helper to check if tab state unification is enabled, which requires the
// parent feature kContextManagementInComposebox to be enabled and the param to
// be true.
bool IsTabStateUnificationInComposeboxEnabled();

// If enabled, tabs added to the composebox show as tab chips instead of favicon
// coins next to the "+" button, even when kTabFaviconChipsToCoins is enabled.
extern const base::FeatureParam<bool> kContextManagementInComposeboxTabChips;

// Returns whether tab chips are enabled, which requires the parent feature
// kContextManagementInComposebox to be enabled and the param to be true.
bool IsTabChipsInComposeboxEnabled();

}  // namespace omnibox

#endif  // COMPONENTS_OMNIBOX_COMMON_COMPOSEBOX_FEATURES_H_

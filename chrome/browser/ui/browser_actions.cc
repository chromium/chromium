// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/browser_actions.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/notreached.h"
#include "base/strings/string_split.h"
#include "base/time/time.h"
#include "base/types/to_address.h"
#include "build/branding_buildflags.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/contextual_cueing/contextual_cueing_controller.h"
#include "chrome/browser/contextual_cueing/features.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_side_panel_coordinator.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/contextual_tasks/entry_point_eligibility_manager.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/enterprise/isolated_mode/isolated_mode_settings_service_factory.h"
#include "chrome/browser/glic/browser_ui/glic_vector_icon_manager.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/resources/grit/glic_browser_resources.h"
#include "chrome/browser/glic/selection/selection_overlay_controller.h"
#include "chrome/browser/glic/selection/selection_overlay_invocation_helper.h"
#include "chrome/browser/history_clusters/history_clusters_side_panel_utils.h"
#include "chrome/browser/indigo/indigo_page_action_controller.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "chrome/browser/media/router/media_router_feature.h"
#include "chrome/browser/prefs/incognito_mode_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/ai_mode_button_service_factory.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/selection/metrics_logger.h"
#include "chrome/browser/sharing_hub/sharing_hub_features.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/accelerator_table.h"
#include "chrome/browser/ui/autofill/payments/payments_churned_users_bubble_controller.h"
#include "chrome/browser/ui/bookmarks/bookmark_stats.h"
#include "chrome/browser/ui/page_action/page_action_icon_type.h"
#include "chrome/browser/ui/page_info/about_this_site_icon.h"
#include "chrome/browser/ui/startup/default_browser_prompt/default_browser_prompt_manager.h"
#include "chrome/browser/ui/startup/default_browser_prompt/default_browser_prompt_prefs.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/tab_group_menu_utils.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/web_applications/web_app_launch_utils.h"
#include "chrome/common/webui_url_constants.h"
#include "components/contextual_tasks/public/contextual_task.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/search_engines/ai_mode_button_config.h"
#include "components/search_engines/ai_mode_button_service.h"
#include "components/signin/core/browser/account_list_utils.h"
#include "components/tab_groups/tab_group_id.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/page_zoom.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#if BUILDFLAG(IS_MAC)
#include "chrome/browser/global_keyboard_shortcuts_mac.h"
#include "chrome/browser/ui/browser_commands_mac.h"
#endif
#include "base/strings/escape.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/default_browser/default_browser_controller.h"
#include "chrome/browser/default_browser/default_browser_manager.h"
#include "chrome/browser/default_browser/default_browser_setter.h"
#include "chrome/browser/devtools/devtools_policy_dialog.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/feedback/show_feedback_page.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/indigo/resources/grit/indigo_strings.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/multistep_filter/ui/filter_ui_controller.h"
#include "chrome/browser/platform_util.h"
#include "chrome/browser/profiles/profile_window.h"
#include "chrome/browser/profiles/profiles_state.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/signin_ui_util.h"
#include "chrome/browser/skills/skills_service_factory.h"
#include "chrome/browser/spellchecker/spellcheck_service.h"
#include "chrome/browser/sync/sync_ui_util.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ttc/core/entrypoint_controller.h"
#include "chrome/browser/ttc/core/ttc_keyed_service.h"
#include "chrome/browser/ui/actions/actions_util.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/actions/chrome_action_properties.h"
#include "chrome/browser/ui/actions/chrome_actions.h"
#include "chrome/browser/ui/ai_overlay_dialog/ai_overlay_dialog_controller.h"
#include "chrome/browser/ui/autofill/address_bubbles_icon_controller.h"
#include "chrome/browser/ui/autofill/autofill_bubble_base.h"
#include "chrome/browser/ui/autofill/payments/filled_card_information_bubble_controller_impl.h"
#include "chrome/browser/ui/autofill/payments/mandatory_reauth_bubble_controller_impl.h"
#include "chrome/browser/ui/autofill/payments/omnibox_autofill_bubble_controller.h"
#include "chrome/browser/ui/autofill/payments/omnibox_autofill_page_action_controller.h"
#include "chrome/browser/ui/autofill/payments/save_payment_icon_controller.h"
#include "chrome/browser/ui/autofill/payments/virtual_card_enroll_bubble_controller_impl.h"
#include "chrome/browser/ui/autofill/payments/wallet_reminder_notice_bubble_controller.h"
#include "chrome/browser/ui/bookmarks/bookmark_utils.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_select_file_dialog_controller.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/bubble_anchor_util.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/commerce/commerce_ui_tab_helper.h"
#include "chrome/browser/ui/customize_chrome/side_panel_controller.h"
#include "chrome/browser/ui/dialogs/browser_dialogs.h"
#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "chrome/browser/ui/extensions/extensions_container.h"
#endif
#include "chrome/browser/ui/global_error/global_error.h"
#include "chrome/browser/ui/global_error/global_error_service.h"
#include "chrome/browser/ui/global_error/global_error_service_factory.h"
#include "chrome/browser/ui/intent_picker_tab_helper.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/lens/lens_overlay_controller.h"
#include "chrome/browser/ui/lens/lens_overlay_entry_point_controller.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "chrome/browser/ui/lens/lens_string_utils.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/ai_mode_page_action_controller.h"
#include "chrome/browser/ui/page_action/page_action_controller.h"
#include "chrome/browser/ui/page_action/page_action_triggers.h"
#include "chrome/browser/ui/page_info/page_info_dialog.h"
#include "chrome/browser/ui/passwords/manage_passwords_ui_controller.h"
#include "chrome/browser/ui/passwords/passwords_model_delegate.h"
#include "chrome/browser/ui/passwords/ui_utils.h"
#include "chrome/browser/ui/performance_controls/memory_saver_bubble_controller.h"
#include "chrome/browser/ui/profiles/profile_picker.h"
#include "chrome/browser/ui/profiles/profile_view_utils.h"
#include "chrome/browser/ui/read_anything/read_anything_entry_point_controller.h"
#include "chrome/browser/ui/safety_hub/safety_hub_util.h"
#include "chrome/browser/ui/search/omnibox_utils.h"
#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_bubble.h"
#include "chrome/browser/ui/side_panel/side_panel_action_callback.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/singleton_tabs.h"
#include "chrome/browser/ui/tabs/organizer/organizer_panel_controller.h"
#include "chrome/browser/ui/tabs/organizer/organizer_panel_utils.h"
#include "chrome/browser/ui/tabs/remote_tabs_menu_util.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_utils.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_strip_prefs.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_metrics.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/ui/toolbar/cast/cast_toolbar_button_util.h"
#include "chrome/browser/ui/toolbar/chrome_labs/chrome_labs_utils.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/app_menu/app_menu_action_item.h"
#include "chrome/browser/ui/views/commerce/discounts_page_action_view_controller.h"
#include "chrome/browser/ui/views/contextual_tasks/contextual_tasks_ephemeral_button_controller.h"
#include "chrome/browser/ui/views/contextual_tasks/contextual_tasks_ephemeral_button_utils.h"
#include "chrome/browser/ui/views/file_system_access/file_system_access_bubble_controller.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/js_optimization/js_optimizations_page_action_controller.h"
#include "chrome/browser/ui/views/location_bar/cookie_controls/cookie_controls_page_action_controller.h"
#include "chrome/browser/ui/views/location_bar/lens_overlay_homework_page_action_controller.h"
#include "chrome/browser/ui/views/media_router/cast_browser_controller.h"
#include "chrome/browser/ui/views/side_panel/actor_task/actor_task_side_panel_coordinator.h"
#include "chrome/browser/ui/views/tabs/groups/recent_activity_bubble_dialog_view.h"
#include "chrome/browser/ui/views/toolbar/ai_overlay_toolbar_button.h"
#include "chrome/browser/ui/views/toolbar/chrome_labs/chrome_labs_coordinator.h"
#include "chrome/browser/ui/views/toolbar/pinned_action_toolbar_button.h"
#include "chrome/browser/ui/views/toolbar/pinned_action_toolbar_button_menu_model.h"
#include "chrome/browser/ui/views/toolbar/pinned_toolbar_actions.h"
#include "chrome/browser/ui/views/zoom/zoom_view_controller.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/web_applications/web_app_dialog_utils.h"
#include "chrome/browser/ui/webid/account_selection_view.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom-features.h"
#include "chrome/browser/ui/webui/inspect/inspect_ui.h"
#include "chrome/browser/ui/webui/side_panel/customize_chrome/customize_chrome_section.h"
#include "chrome/browser/ui/webui/util/webui_util_desktop.h"
#include "chrome/browser/web_applications/web_app_install_params.h"
#include "chrome/browser/web_applications/web_app_utils.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/theme_resources.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/bookmarks/common/bookmark_bar_visibility_state.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/collaboration/public/messaging/activity_log.h"
#include "components/commerce/core/metrics/discounts_metric_collector.h"
#include "components/content_settings/core/common/features.h"
#include "components/contextual_tasks/public/features.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/lens/lens_features.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "components/media_router/browser/media_router_dialog_controller.h"
#include "components/media_router/browser/media_router_metrics.h"
#include "components/multistep_filter/core/features.h"
#include "components/omnibox/browser/omnibox_field_trial.h"
#include "components/omnibox/browser/vector_icons.h"
#include "components/password_manager/core/browser/manage_passwords_referrer.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_member.h"
#include "components/prefs/pref_service.h"
#include "components/saved_tab_groups/public/features.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/skills/features.h"
#include "components/spellcheck/browser/pref_names.h"
#include "components/spellcheck/spellcheck_buildflags.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/base/features.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/page_navigator.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/extension_urls.h"
#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/ash/multi_user/multi_user_context_menu.h"
#include "chrome/browser/ui/browser_commands_chromeos.h"
#include "chromeos/resources/grit/chromeos_strings.h"
#endif
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "components/user_prefs/user_prefs.h"
#include "components/vector_icons/vector_icons.h"
#include "components/webapps/browser/installable/installable_metrics.h"
#include "printing/buildflags/buildflags.h"
#include "services/on_device_model/public/cpp/buildflags.h"
#include "third_party/omnibox_proto/chrome_aim_entry_point.pb.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/actions/actions.h"
#include "ui/base/accelerators/menu_label_accelerator_util.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/scoped_time.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image_skia_operations.h"
#include "ui/gfx/text_utils.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/views/download/bubble/download_toolbar_ui_controller.h"
#include "chrome/browser/webauthn/passkey_unlock_manager.h"
#include "components/trusted_vault/trusted_vault_client.h"
#endif

#if BUILDFLAG(IS_LINUX)
#include "chrome/browser/enterprise/util/managed_browser_utils.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#endif

#include "components/signin/public/base/signin_buildflags.h"
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/signin/account_preview_data_service_factory.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(USE_ON_DEVICE_MODEL_SERVICE) && BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "chrome/browser/ai/ai_page_action_controller.h"
#endif

namespace {

std::u16string GetCleanTooltipText(std::u16string string) {
  return chrome::GetCleanText(std::move(string),
                              chrome::CleanTextOptions::kAll);
}

std::u16string GetCleanTitleText(std::u16string string) {
  return chrome::GetCleanText(std::move(string),
                              chrome::CleanTextOptions::kEllipses);
}

ui::Accelerator GetAcceleratorForCommandId(int command_id) {
  ui::Accelerator accelerator;
  if (::GetAcceleratorForCommandId(command_id, &accelerator)) {
    return accelerator;
  }
  return ui::Accelerator();
}

// Translators may separate terms with localized commas instead of ',' (Arabic
// '،', ideographic '、', fullwidth '，', Amharic '፣', Burmese '၊').
std::vector<std::u16string> SplitSynonyms(std::u16string_view synonyms) {
  return base::SplitString(synonyms, u",،、，፣၊", base::TRIM_WHITESPACE,
                           base::SPLIT_WANT_NONEMPTY);
}

std::vector<std::u16string> GetSynonymsForAction(int message_id) {
  return SplitSynonyms(l10n_util::GetStringUTF16(message_id));
}

void MaybeLogSafetyHubNotificationClicked(
    BrowserWindowInterface* bwi,
    const actions::ActionInvocationContext& context) {
  const int action_param =
      context.GetProperty(AppMenuActionItem::kActionParamKey);
  if (action_param != -1) {
    safety_hub_util::LogMenuNotificationClicked(
        bwi->GetProfile(),
        static_cast<safety_hub::SafetyHubModuleType>(action_param));
  }
}

actions::ActionItem::ActionItemBuilder ChromeMenuAction(
    actions::ActionItem::InvokeActionCallback callback,
    actions::ActionId action_id,
    int title_id,
    int tooltip_id,
    const gfx::VectorIcon& icon,
    bool is_pinnable = true) {
  auto builder =
      actions::ActionItem::Builder(callback)
          .SetActionId(action_id)
          .SetText(GetCleanTitleText(l10n_util::GetStringUTF16(title_id)))
          .SetTooltipText(
              GetCleanTooltipText(l10n_util::GetStringUTF16(tooltip_id)))
          .SetImage(ui::ImageModel::FromVectorIcon(icon, ui::kColorIcon));
  if (is_pinnable) {
    builder.SetProperty(actions::kActionItemPinnableKey,
                        std::underlying_type_t<actions::ActionPinnableState>(
                            actions::ActionPinnableState::kPinnable));
  }
  return builder;
}

actions::StatefulImageActionItem::StatefulImageActionItemBuilder
StatefulChromeMenuAction(actions::ActionItem::InvokeActionCallback callback,
                         actions::ActionId action_id,
                         int title_id,
                         int tooltip_id,
                         const gfx::VectorIcon& icon) {
  ui::ImageModel image = ui::ImageModel::FromVectorIcon(icon, ui::kColorIcon);
  return actions::StatefulImageActionItem::Builder(callback)
      .SetActionId(action_id)
      .SetText(GetCleanTitleText(l10n_util::GetStringUTF16(title_id)))
      .SetTooltipText(
          GetCleanTooltipText(l10n_util::GetStringUTF16(tooltip_id)))
      .SetImage(image)
      .SetStatefulImage(image)
      .SetProperty(actions::kActionItemPinnableKey,
                   std::underlying_type_t<actions::ActionPinnableState>(
                       actions::ActionPinnableState::kPinnable));
}

actions::ActionItem::ActionItemBuilder SidePanelAction(
    SidePanelEntryId id,
    int title_id,
    int tooltip_id,
    const gfx::VectorIcon& icon,
    actions::ActionId action_id,
    BrowserWindowInterface* bwi,
    bool is_pinnable) {
  auto pinnable_state =
      is_pinnable ? std::underlying_type_t<actions::ActionPinnableState>(
                        actions::ActionPinnableState::kPinnable)
                  : std::underlying_type_t<actions::ActionPinnableState>(
                        actions::ActionPinnableState::kNotPinnable);
  return actions::ActionItem::Builder(
             CreateToggleSidePanelActionCallback(SidePanelEntryKey(id), bwi))
      .SetActionId(action_id)
      .SetText(l10n_util::GetStringUTF16(title_id))
      .SetTooltipText(l10n_util::GetStringUTF16(tooltip_id))
      .SetImage(ui::ImageModel::FromVectorIcon(icon, ui::kColorIcon))
      .SetProperty(actions::kActionItemPinnableKey, pinnable_state);
}

const gfx::VectorIcon& GetLensOverlayHomeworkIcon(Profile* profile) {
  if (contextual_tasks::AreContextualTasksUpdatedEntryPointsEnabled(profile)) {
    return features::IsRoundedIconsEnabled() ? omnibox::kSearchSparkIcon
                                             : omnibox::kSearchSparkOldIcon;
  }
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  return vector_icons::kGoogleLensMonochromeLogoIcon;
#else
  return features::IsRoundedIconsEnabled()
             ? vector_icons::kSearchIcon
             : vector_icons::kSearchChromeRefreshOldIcon;
#endif
}

bool ShouldShowSkillsAndExtensions(Profile* profile) {
  return profile && profile->IsRegularProfile() &&
         skills::SkillsServiceFactory::IsSkillsEnabledForProfile(profile) &&
         base::FeatureList::IsEnabled(features::kSkillsAndExtensionsAppMenu);
}

// Returns the time of the input event that invoked the action, or a null time
// if unknown.
base::TimeTicks GetInvocationEventTime(
    const actions::ActionInvocationContext& context) {
  return context.GetProperty(chrome::kActionInvocationEventTimeKey);
}

}  // namespace

DEFINE_USER_DATA(BrowserActions);

// static
BrowserActions* BrowserActions::From(BrowserWindowInterface* browser) {
  return Get(browser->GetUnownedUserDataHost());
}

// static
std::vector<std::u16string> BrowserActions::SplitSynonymsForTesting(
    std::u16string_view synonyms) {
  return SplitSynonyms(synonyms);
}

// static
const BrowserActions* BrowserActions::From(
    const BrowserWindowInterface* browser) {
  return Get(browser->GetUnownedUserDataHost());
}

BrowserActions::BrowserActions(BrowserWindowInterface* bwi)
    : bwi_(CHECK_DEREF(bwi)),
      profile_(CHECK_DEREF(bwi->GetProfile())),
      scoped_unowned_user_data_(bwi->GetUnownedUserDataHost(), *this) {}

BrowserActions::~BrowserActions() {
  // Extract the root and destruct it after the raw_ptr to avoid a dangling
  // pointer scenario.
  if (root_action_item_) {
    std::unique_ptr<actions::ActionItem> owned_root_action_item =
        actions::ActionManager::Get().RemoveAction(root_action_item_);
    root_action_item_ = nullptr;
  }
}

void BrowserActions::InitializeBrowserActions() {
  actions::ActionManager::Get().AddAction(
      actions::ActionItem::Builder().CopyAddressTo(&root_action_item_).Build());

  InitializeSidePanelActions();
  InitializePageActionIconActions();
  InitializeChromeMenuActions();
  InitializeToolbarAndMiscActions();
  InitializeNavigationActions();
  InitializeSubmenuActions();
  InitializeActionAccelerators();
}

void BrowserActions::InitializeSidePanelActions() {
  Profile* const profile = base::to_address(profile_);
  BrowserWindowInterface* const bwi = base::to_address(bwi_);

  root_action_item_->AddChild(
      SidePanelAction(SidePanelEntryId::kBookmarks, IDS_BOOKMARK_MANAGER_TITLE,
                      IDS_BOOKMARK_MANAGER_TITLE,
                      features::IsRoundedIconsEnabled()
                          ? kHotelClassIcon
                          : kBookmarksSidePanelRefreshOldIcon,
                      kActionSidePanelShowBookmarks, bwi, true)
          .SetInvokeActionCallback(base::BindRepeating(
              [](BrowserWindowInterface* bwi,
                 actions::ActionItem::InvokeActionCallback toggle_callback,
                 actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                if (context.GetProperty(chrome::kActionInvocationSourceKey) ==
                    chrome::ActionInvocationSource::kAppMenu) {
                  BrowserUserEducationInterface::From(bwi)
                      ->NotifyFeaturePromoFeatureUsed(
                          feature_engagement::
                              kIPHPowerBookmarksSidePanelFeature,
                          FeaturePromoFeatureUsedAction::kIgnorePromoIfPresent);
                }
                toggle_callback.Run(item, std::move(context));
              },
              bwi,
              CreateToggleSidePanelActionCallback(
                  SidePanelEntryKey(SidePanelEntryId::kBookmarks), bwi)))
          .Build());
  root_action_item_->AddChild(
      SidePanelAction(SidePanelEntryId::kReadingList, IDS_READ_LATER_TITLE,
                      IDS_READ_LATER_TITLE,
                      features::IsRoundedIconsEnabled() ? kListAltIcon
                                                        : kReadingListOldIcon,
                      kActionSidePanelShowReadingList, bwi, true)
          .AddSynonyms(GetSynonymsForAction(
              IDS_ACTION_SYNONYMS_SIDE_PANEL_SHOW_READING_LIST))
          .Build());
  if (profile->IsRegularProfile() &&
      base::FeatureList::IsEnabled(features::kTabsFromOtherDevicesSidePanel)) {
    root_action_item_->AddChild(
        SidePanelAction(SidePanelEntryId::kTabsFromOtherDevices,
                        IDS_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_TITLE,
                        IDS_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_TITLE,
                        features::IsRoundedIconsEnabled()
                            ? kDevicesIcon
                            : kDevicesChromeRefreshOldIcon,
                        kActionSidePanelShowTabsFromOtherDevices, bwi, true)
            .Build());
  }
  if (ActorTaskSidePanelCoordinator::IsSupported(profile)) {
    root_action_item_->AddChild(
        SidePanelAction(
            SidePanelEntryId::kActorTask, IDS_SIDE_PANEL_ACTOR_TASK_TITLE,
            IDS_SIDE_PANEL_ACTOR_TASK_TITLE,
            features::IsRoundedIconsEnabled() ? vector_icons::kChecklistIcon
                                              : vector_icons::kChecklistOldIcon,
            kActionSidePanelShowActorTask, bwi, false)
            .Build());
  }
  root_action_item_->AddChild(
      SidePanelAction(SidePanelEntryId::kAboutThisSite,
                      IDS_PAGE_INFO_ABOUT_THIS_PAGE_TITLE,
                      IDS_PAGE_INFO_ABOUT_THIS_PAGE_TITLE,
                      page_info::GetAboutThisSiteIcon(),
                      kActionSidePanelShowAboutThisSite, bwi, false)
          .Build());
  root_action_item_->AddChild(
      SidePanelAction(SidePanelEntryId::kCustomizeChrome,
                      IDS_SIDE_PANEL_CUSTOMIZE_CHROME_TITLE,
                      IDS_SIDE_PANEL_CUSTOMIZE_CHROME_TITLE,
                      features::IsRoundedIconsEnabled()
                          ? kEditIcon
                          : vector_icons::kEditChromeRefreshOldIcon,
                      kActionSidePanelShowCustomizeChrome, bwi, false)
          .AddSynonyms(GetSynonymsForAction(
              IDS_ACTION_SYNONYMS_SIDE_PANEL_CUSTOMIZE_CHROME))
          .Build());
  root_action_item_->AddChild(
      SidePanelAction(SidePanelEntryId::kShoppingInsights,
                      IDS_SHOPPING_INSIGHTS_SIDE_PANEL_TITLE,
                      IDS_SHOPPING_INSIGHTS_SIDE_PANEL_TITLE,
                      features::IsRoundedIconsEnabled()
                          ? vector_icons::kShoppingBagIcon
                          : vector_icons::kShoppingBagOldIcon,
                      kActionSidePanelShowShoppingInsights, bwi, false)
          .Build());
  root_action_item_->AddChild(
      SidePanelAction(
          SidePanelEntryId::kMerchantTrust, IDS_MERCHANT_TRUST_SIDE_PANEL_TITLE,
          IDS_MERCHANT_TRUST_SIDE_PANEL_TITLE,
          features::IsRoundedIconsEnabled() ? vector_icons::kStorefrontIcon
                                            : vector_icons::kStorefrontOldIcon,
          kActionSidePanelShowMerchantTrust, bwi, false)
          .Build());

  if (history_clusters::IsSidePanelSupported(profile)) {
    root_action_item_->AddChild(
        SidePanelAction(SidePanelEntryId::kHistoryClusters, IDS_HISTORY_TITLE,
                        IDS_HISTORY_CLUSTERS_SHOW_SIDE_PANEL,
                        features::IsRoundedIconsEnabled()
                            ? vector_icons::kHistoryIcon
                            : vector_icons::kHistoryChromeRefreshOldIcon,
                        kActionSidePanelShowHistoryCluster, bwi, true)
            .AddSynonyms(GetSynonymsForAction(
                IDS_ACTION_SYNONYMS_SIDE_PANEL_SHOW_HISTORY_CLUSTER))
            .Build());
  }

  ui::Accelerator reading_mode_accelerator;
  std::u16string reading_mode_shortcut;
  if (GetAcceleratorForCommandId(IDC_SHOW_READING_MODE_KEYBOARD,
                                 &reading_mode_accelerator)) {
    reading_mode_shortcut = reading_mode_accelerator.GetShortcutText();
  }

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                read_anything::ReadAnythingEntryPointController::
                    InvokePageAction(bwi, context);
              },
              bwi))
          .SetActionId(kActionSidePanelShowReadAnything)
          .SetText(l10n_util::GetStringUTF16(IDS_READING_MODE_TITLE))
          .SetTooltipText(l10n_util::GetStringFUTF16(IDS_READING_MODE_TOOLTIP,
                                                     reading_mode_shortcut))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kMenuBookIcon
                                                : kMenuBookChromeRefreshOldIcon,
              ui::kColorIcon))
          .SetProperty(
              actions::kActionItemPinnableKey,
              static_cast<std::underlying_type_t<actions::ActionPinnableState>>(
                  actions::ActionPinnableState::kPinnable))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                read_anything::ReadAnythingEntryPointController::ToggleUI(
                    bwi, read_anything::mojom::ReadAnythingOpenTrigger::
                             kKeyboardShortcut);
              },
              bwi))
          .SetActionId(kActionShowReadingModeKeyboard)
          .SetText(l10n_util::GetStringUTF16(IDS_READING_MODE_TITLE))
          .SetTooltipText(l10n_util::GetStringFUTF16(IDS_READING_MODE_TOOLTIP,
                                                     reading_mode_shortcut))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kMenuBookIcon
                                                : kMenuBookChromeRefreshOldIcon,
              ui::kColorIcon))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                const SidePanelOpenTrigger side_panel_trigger =
                    static_cast<SidePanelOpenTrigger>(
                        context.GetProperty(kSidePanelOpenTriggerKey));
                const read_anything::mojom::ReadAnythingOpenTrigger
                    open_trigger =
                        side_panel_trigger == SidePanelOpenTrigger::kUnknown
                            ? read_anything::mojom::ReadAnythingOpenTrigger::
                                  kAppMenu
                            : read_anything::SidePanelToReadAnythingOpenTrigger(
                                  side_panel_trigger);
                read_anything::ReadAnythingEntryPointController::ShowUI(
                    bwi, open_trigger);
              },
              bwi))
          .SetActionId(kActionShowReadingModeSidePanel)
          .SetText(l10n_util::GetStringUTF16(IDS_READING_MODE_TITLE))
          .SetTooltipText(l10n_util::GetStringFUTF16(IDS_READING_MODE_TOOLTIP,
                                                     reading_mode_shortcut))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kMenuBookIcon
                                                : kMenuBookChromeRefreshOldIcon,
              ui::kColorIcon))
          .SetAccelerator(reading_mode_accelerator)
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_SHOW_READING_MODE))
          .Build());

  if (lens::features::IsLensOverlayEnabled()) {
    const gfx::VectorIcon& icon =
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
        vector_icons::kGoogleLensMonochromeLogoIcon;
#else
        features::IsRoundedIconsEnabled()
            ? vector_icons::kSearchIcon
            : vector_icons::kSearchChromeRefreshOldIcon;
#endif
    root_action_item_->AddChild(
        actions::ActionItem::Builder(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  if (!bwi) {
                    return;
                  }
                  lens::LensOverlayEntryPointController::InvokeAction(
                      bwi->GetActiveTabInterface(), context);
                },
                bwi))
            .SetActionId(kActionSidePanelShowLensOverlayResults)
            .SetText(l10n_util::GetStringUTF16(
                lens::GetLensOverlayEntrypointLabelAltIds()))
            .SetTooltipText(l10n_util::GetStringUTF16(
                lens::GetLensOverlayEntrypointLabelAltIds()))
            .SetImage(ui::ImageModel::FromVectorIcon(
                icon, ui::kColorIcon, ui::SimpleMenuModel::kDefaultIconSize))
            .SetProperty(actions::kActionItemPinnableKey,
                         std::underlying_type_t<actions::ActionPinnableState>(
                             actions::ActionPinnableState::kPinnable))
            .Build());
  }

  // Create the lens action item. The icon and text are set appropriately in the
  // lens side panel coordinator. They have default values here.
  root_action_item_->AddChild(
      SidePanelAction(SidePanelEntryId::kLens, IDS_LENS_DEFAULT_TITLE,
                      IDS_LENS_DEFAULT_TITLE,
                      features::IsRoundedIconsEnabled()
                          ? vector_icons::kImageSearchIcon
                          : vector_icons::kImageSearchOldIcon,
                      kActionSidePanelShowLens, bwi, false)
          .Build());

  if (contextual_tasks::IsContextualTasksUIEnabled()) {
    ui::ImageModel contextual_tasks_image = ui::ImageModel::FromVectorIcon(
        features::IsRoundedIconsEnabled() ? omnibox::kSearchSparkIcon
                                          : omnibox::kSearchSparkOldIcon,
        ui::kColorIcon);
    int contextual_tasks_icon_size_delta = 0;
    if (contextual_tasks::ShouldUseSuperGIconForPinButtons()) {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
      contextual_tasks_image = ui::ImageModel::FromImageSkia(
          gfx::ImageSkiaOperations::CreateResizedImage(
              *ui::ResourceBundle::GetSharedInstance().GetImageSkiaNamed(
                  IDR_GOOGLE_G_GRADIENT_20),
              skia::ImageOperations::RESIZE_BEST, gfx::Size(18, 18)));
#else
      contextual_tasks_image = ui::ImageModel::FromVectorIcon(
          vector_icons::kGoogleColorIcon, ui::kColorIcon);
#endif
      contextual_tasks_icon_size_delta = -2;
    } else if (contextual_tasks::ShouldUseGraySuperGIconForPinButtons()) {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
      contextual_tasks_image = ui::ImageModel::FromVectorIcon(
          vector_icons::kGoogleGLogoMonochromeIcon, ui::kColorIcon);
#else
      contextual_tasks_image = ui::ImageModel::FromVectorIcon(
          vector_icons::kGoogleColorIcon, ui::kColorIcon);
#endif
      contextual_tasks_icon_size_delta = -2;
    }
    const std::u16string contextual_tasks_label = l10n_util::GetStringUTF16(
        contextual_tasks::GetContextualTasksPinningStringId(
            IDS_CONTEXTUAL_TASKS_CUSTOMIZE_CHROME_LABEL));
    root_action_item_->AddChild(
        actions::ActionItem::Builder(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  if (!bwi) {
                    return;
                  }
                  if (contextual_tasks::
                          IsContextualTasksEphemeralPinButtonRefactorEnabled() &&
                      !contextual_tasks::GetEffectivePinState(
                          bwi->GetProfile())) {
                    base::OnceClosure on_ephemeral_open;
                    if (auto* const ephemeral_controller =
                            ContextualTasksEphemeralButtonController::From(
                                bwi)) {
                      on_ephemeral_open = base::BindOnce(
                          &ContextualTasksEphemeralButtonController::
                              RecordEphemeralButtonClicked,
                          base::Unretained(ephemeral_controller));
                    }
                    contextual_tasks::HandleEphemeralButtonPressed(
                        bwi, std::move(on_ephemeral_open));
                    return;
                  }
                  auto* controller =
                      contextual_tasks::ContextualTasksPanelController::From(
                          bwi);
                  if (controller) {
                    // Only mark the "icon changed" promo as used when in a
                    // Super G arm, so clicking the old pinned icon before the
                    // flag is enabled does not suppress the promo later.
                    if (contextual_tasks::ShouldUseSuperGIconForPinButtons() ||
                        contextual_tasks::
                            ShouldUseGraySuperGIconForPinButtons()) {
                      if (auto* const user_ed =
                              BrowserUserEducationInterface::From(bwi)) {
                        user_ed->NotifyFeaturePromoFeatureUsed(
                            feature_engagement::
                                kIPHContextualTasksPinnedIconChangedFeature,
                            FeaturePromoFeatureUsedAction::
                                kClosePromoIfPresent);
                      }
                    }
                    bool is_open = controller->IsPanelOpenForContextualTask();
                    const char* user_action =
                        is_open ? "ContextualTasks.PermanentToolbarButton."
                                  "UserAction."
                                  "CloseSidePanel"
                                : "ContextualTasks.PermanentToolbarButton."
                                  "UserAction."
                                  "OpenSidePanel";
                    base::RecordAction(base::UserMetricsAction(user_action));
                    base::UmaHistogramBoolean(user_action, true);
                    if (contextual_tasks::IsContextualTasksPinningV2Enabled()) {
                      const char* aggregate_action =
                          is_open ? "ContextualTasks.ToolbarButton.UserAction."
                                    "CloseSidePanel"
                                  : "ContextualTasks.ToolbarButton.UserAction."
                                    "OpenSidePanel";
                      base::RecordAction(
                          base::UserMetricsAction(aggregate_action));
                      base::UmaHistogramBoolean(aggregate_action, true);
                      if (!is_open) {
                        const bool has_current_task =
                            controller->GetCurrentTask().has_value();
                        const char* thread_action =
                            has_current_task
                                ? "ContextualTasks.PermanentToolbarButton."
                                  "UserAction.OpenSidePanel.ContinueThread"
                                : "ContextualTasks.PermanentToolbarButton."
                                  "UserAction.OpenSidePanel.NewThread";
                        base::RecordAction(
                            base::UserMetricsAction(thread_action));
                        base::UmaHistogramEnumeration(
                            "ContextualTasks.PermanentToolbarButton."
                            "UserAction.OpenSidePanel.ThreadAction",
                            has_current_task
                                ? contextual_tasks::
                                      ContextualTasksPanelController::
                                          PermanentToolbarButtonThreadAction::
                                              kContinueThread
                                : contextual_tasks::
                                      ContextualTasksPanelController::
                                          PermanentToolbarButtonThreadAction::
                                              kNewThread);
                      }
                    }
                    if (!is_open) {
                      if (auto* const ephemeral_controller =
                              ContextualTasksEphemeralButtonController::From(
                                  bwi)) {
                        ephemeral_controller->RecordToolbarButtonOpenClick(
                            /*is_permanent_button=*/true);
                      }
                    }
                  }
                  if (contextual_tasks::
                          IsContextualTasksPinButtonInToolbarEnabled() &&
                      contextual_tasks::GetEffectivePinState(
                          bwi->GetProfile())) {
                    chrome::ToggleContextualTasksSidePanelZeroState(bwi);
                  } else {
                    chrome::ToggleContextualTasksSidePanel(bwi);
                  }
                },
                bwi))
            .SetActionId(kActionSidePanelShowContextualTasks)
            .SetText(contextual_tasks_label)
            .SetTooltipText(contextual_tasks_label)
            .SetImage(contextual_tasks_image)
            .SetProperty(chrome::kActionItemIconSizeDeltaKey,
                         contextual_tasks_icon_size_delta)
            .SetProperty(
                actions::kActionItemPinnableKey,
                static_cast<
                    std::underlying_type_t<actions::ActionPinnableState>>(
                    (!contextual_tasks::
                         IsContextualTasksEphemeralPinButtonRefactorEnabled() ||
                     contextual_tasks::EntryPointEligibilityManager::
                         IsPinningEligible(profile))
                        ? actions::ActionPinnableState::kPinnable
                        : actions::ActionPinnableState::kNotPinnable))
            .SetVisible(contextual_tasks::EntryPointEligibilityManager::
                            IsPinningEligible(profile))
            .Build());
  }

  if (glic::GlicEnabling::IsEnabledByGlobalCriteria()) {
    root_action_item_->AddChild(
        SidePanelAction(
            SidePanelEntryId::kGlic, IDS_SETTINGS_SIDE_PANEL_ALIGNMENT_GLIC,
            IDS_SETTINGS_SIDE_PANEL_ALIGNMENT_GLIC, omnibox::kSparkIcon,
            kActionSidePanelShowGlic, bwi, false)
            .SetVisible(glic::GlicEnabling::ShouldShowGlicButton(profile))
            .Build());
  }

  if (base::FeatureList::IsEnabled(
          browser::context_hub::mojom::kRecordReplay)) {
    root_action_item_->AddChild(
        actions::ActionItem::Builder(
            CreateToggleSidePanelActionCallback(
                SidePanelEntryKey(SidePanelEntryId::kRecordReplay), bwi))
            .SetActionId(kActionSidePanelShowRecordReplay)
            .SetProperty(
                actions::kActionItemPinnableKey,
                static_cast<
                    std::underlying_type_t<actions::ActionPinnableState>>(
                    actions::ActionPinnableState::kNotPinnable))
            .SetVisible(false)
            .Build());
  }
}

void BrowserActions::InitializePageActionIconActions() {
  BrowserWindowInterface* const bwi = base::to_address(bwi_);

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowOffersAndRewardsForPage(bwi);
              },
              bwi))
          .SetActionId(kActionOffersAndRewardsForPage)
          .SetText(l10n_util::GetStringUTF16(
              IDS_AUTOFILL_OFFERS_REMINDER_ICON_TOOLTIP_TEXT))
          .SetTooltipText(l10n_util::GetStringUTF16(
              IDS_AUTOFILL_OFFERS_REMINDER_ICON_TOOLTIP_TEXT))
          .SetImage(ui::ImageModel::FromVectorIcon(
              kWalletIcon, ui::kColorIcon,
              ui::SimpleMenuModel::kDefaultIconSize))
          .Build());

  // TODO(crbug.com/435220196): Ideally this action would have
  // MemorySaverBubbleController passed in as a dependency directly.
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                auto* bubble_controller =
                    memory_saver::MemorySaverBubbleController::From(bwi);
                bubble_controller->InvokeAction(bwi, item);
              },
              bwi))
          .SetActionId(kActionShowMemorySaverChip)
          .SetText(l10n_util::GetStringUTF16(IDS_MEMORY_SAVER_CHIP_LABEL))
          .SetTooltipText(
              l10n_util::GetStringUTF16(IDS_MEMORY_SAVER_CHIP_ACCNAME))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? kSpeedIcon
                  : kPerformanceSpeedometerOldIcon,
              ui::kColorIcon, ui::SimpleMenuModel::kDefaultIconSize))
          .SetEnabled(true)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                if (!bwi) {
                  return;
                }
                if (auto* fedcm_view = AccountSelectionView::Get(
                        bwi->GetActiveTabInterface()
                            ->GetUnownedUserDataHost())) {
                  fedcm_view->OnPageActionClicked();
                }
              },
              bwi))
          .SetActionId(kActionFederation)
          .SetEnabled(true)
          .Build());

  if (base::FeatureList::IsEnabled(
          content_settings::features::kBlockV8OptimizerOnUnfamiliarSites)) {
    root_action_item_->AddChild(
        actions::ActionItem::Builder(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  if (!bwi) {
                    return;
                  }
                  auto anchor =
                      CHECK_DEREF(BrowserView::GetBrowserViewForBrowser(bwi))
                          .toolbar_button_provider()
                          ->GetBubbleAnchor(kActionShowJsOptimizationsIcon);

                  JsOptimizationsPageActionController::From(
                      bwi->GetActiveTabInterface())
                      ->ShowBubble(anchor, item);
                },
                bwi))
            .SetActionId(kActionShowJsOptimizationsIcon)
            .SetTooltipText(l10n_util::GetStringUTF16(
                IDS_JS_OPTIMIZATIONS_DISABLED_ICON_TOOLTIP))
            .SetImage(ui::ImageModel::FromVectorIcon(
                vector_icons::kShieldIcon, ui::kColorIcon,
                ui::SimpleMenuModel::kDefaultIconSize))
            .SetEnabled(true)
            .Build());
  }

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                zoom::ZoomViewController::From(bwi->GetActiveTabInterface())
                    ->UpdateBubbleVisibility(
                        /*prefer_to_show_bubble=*/true,
                        /*from_user_gesture=*/true);
              },
              bwi))
          .SetActionId(kActionShowZoomBubble)
          .SetText(l10n_util::GetStringUTF16(IDS_ZOOM_NORMAL))
          .SetTooltipText(l10n_util::GetStringUTF16(IDS_TOOLTIP_ZOOM))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kZoomInIcon : kZoomInOldIcon))
          .SetEnabled(true)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::Find(bwi);
              },
              bwi))
          .SetActionId(kActionFind)
          .SetText(GetCleanTitleText(l10n_util::GetStringUTF16(IDS_FIND)))
          .SetTooltipText(l10n_util::GetStringUTF16(IDS_TOOLTIP_FIND))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? omnibox::kFindInPageIcon
                  : omnibox::kFindInPageChromeRefreshOldIcon))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_FIND))
          .AddSynonyms(GetSynonymsForAction(IDS_ACTION_SYNONYMS_FIND))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                tabs::TabInterface* tab_interface =
                    bwi->GetActiveTabInterface();
                CHECK(tab_interface);

                content::WebContents* web_contents =
                    tab_interface->GetContents();
                CHECK(web_contents);

                autofill::VirtualCardEnrollBubbleControllerImpl* controller =
                    autofill::VirtualCardEnrollBubbleControllerImpl::
                        FromWebContents(web_contents);
                if (!controller) {
                  return;
                }
                controller->ReshowBubble();
              },
              bwi))
          .SetActionId(kActionVirtualCardEnroll)
          .SetText(l10n_util::GetStringUTF16(
              IDS_AUTOFILL_VIRTUAL_CARD_ENROLLMENT_FALLBACK_ICON_TOOLTIP))
          .SetTooltipText(l10n_util::GetStringUTF16(
              IDS_AUTOFILL_VIRTUAL_CARD_ENROLLMENT_FALLBACK_ICON_TOOLTIP))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? kCreditCardIcon
                  : kCreditCardChromeRefreshOldIcon))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                tabs::TabInterface* tab_interface =
                    bwi->GetActiveTabInterface();
                CHECK(tab_interface);

                content::WebContents* web_contents =
                    tab_interface->GetContents();
                CHECK(web_contents);

                autofill::FilledCardInformationBubbleControllerImpl*
                    controller =
                        autofill::FilledCardInformationBubbleControllerImpl::
                            FromWebContents(web_contents);
                if (!controller) {
                  return;
                }
                controller->ReshowBubble();
              },
              bwi))
          .SetActionId(kActionFilledCardInformation)
          .SetTooltipText(l10n_util::GetStringUTF16(
              IDS_AUTOFILL_FILLED_CARD_INFORMATION_ICON_TOOLTIP_VIRTUAL_CARD))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? kCreditCardIcon
                  : kCreditCardChromeRefreshOldIcon))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                auto* tab_helper = commerce::CommerceUiTabHelper::From(
                    bwi->GetActiveTabInterface());
                CHECK(tab_helper);

                tab_helper->OnPriceInsightsIconClicked();
              },
              bwi))
          .SetActionId(kActionCommercePriceInsights)
          // The tooltip text is used as a default text. The
          // PriceInsightsPageActionViewController will override it based on its
          // state.
          .SetText(l10n_util::GetStringUTF16(
              IDS_SHOPPING_INSIGHTS_ICON_TOOLTIP_TEXT))
          .SetTooltipText(l10n_util::GetStringUTF16(
              IDS_SHOPPING_INSIGHTS_ICON_TOOLTIP_TEXT))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? vector_icons::kShoppingBagIcon
                  : vector_icons::kShoppingBagRefreshOldIcon))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                auto* tab_interface = bwi->GetActiveTabInterface();
                CHECK(tab_interface);
                auto* page_action_controller =
                    commerce::DiscountsPageActionViewController::From(
                        *tab_interface);
                CHECK(page_action_controller);
                page_action_controller->MaybeShowBubble(/*from_user=*/true);

                auto* commerce_ui_tab_helper =
                    commerce::CommerceUiTabHelper::From(tab_interface);
                CHECK(commerce_ui_tab_helper);

                commerce::metrics::DiscountsMetricCollector::
                    RecordDiscountsPageActionIconClicked(
                        commerce_ui_tab_helper->IsPageActionIconExpanded(
                            PageActionIconType::kDiscounts),
                        commerce_ui_tab_helper->GetDiscounts());
              },
              bwi))
          .SetActionId(kActionCommerceDiscounts)
          .SetText(l10n_util::GetStringUTF16(IDS_DISCOUNT_ICON_EXPANDED_TEXT))
          .SetTooltipText(
              l10n_util::GetStringUTF16(IDS_DISCOUNT_ICON_EXPANDED_TEXT))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? vector_icons::kShoppingmodeIcon
                  : vector_icons::kShoppingmodeOldIcon))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                auto* tab_interface = bwi->GetActiveTabInterface();
                CHECK(tab_interface);

                autofill::MandatoryReauthBubbleControllerImpl::FromWebContents(
                    tab_interface->GetContents())
                    ->QueueOrShowBubble(/*force_show=*/true);
              },
              bwi))
          .SetActionId(kActionAutofillMandatoryReauth)
          .SetTooltipText(l10n_util::GetStringUTF16(
              IDS_AUTOFILL_MANDATORY_REAUTH_ICON_TOOLTIP))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? kCreditCardIcon
                  : kCreditCardChromeRefreshOldIcon))
          .Build());
}

void BrowserActions::InitializeChromeMenuActions() {
  Profile* const profile = base::to_address(profile_);
  TabStripModel* const tab_strip_model = bwi_->GetTabStripModel();
  BrowserWindowInterface* const bwi = base::to_address(bwi_);
  const bool is_guest_session = profile->IsGuestSession();

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](Profile* profile, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                CHECK(IncognitoModePrefs::IsIncognitoTypeAllowed(
                    profile, IncognitoModePrefs::IncognitoModeType::kStandard));
                chrome::NewIncognitoWindow(profile,
                                           GetInvocationEventTime(context));
              },
              profile),
          kActionNewIncognitoWindow, IDS_NEW_INCOGNITO_WINDOW,
          IDS_NEW_INCOGNITO_WINDOW,
          features::IsRoundedIconsEnabled() ? kIncognitoIcon
                                            : kIncognitoRefreshMenuOldIcon)
          .SetEnabled(IncognitoModePrefs::IsIncognitoTypeAllowed(
              profile, IncognitoModePrefs::IncognitoModeType::kStandard))
          .SetProperty(actions::kShortTitleTextKey,
                       new std::u16string(l10n_util::GetStringUTF16(
                           IDS_APP_MENU_BLOCK_INCOGNITO)))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_NEW_INCOGNITO_WINDOW))
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_NEW_INCOGNITO_WINDOW))
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](Profile* profile, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                CHECK(enterprise_isolated_mode::IsolatedModeReplacesIncognito(
                    profile));
                chrome::NewIncognitoWindow(profile,
                                           GetInvocationEventTime(context));
              },
              profile),
          kActionNewIsolatedWindow, IDS_NEW_ISOLATED_WINDOW,
          IDS_NEW_ISOLATED_WINDOW,
          features::IsRoundedIconsEnabled()
              ? vector_icons::kDomainIcon
              : vector_icons::kBusinessChromeRefreshOldIcon)
          .SetEnabled(
              enterprise_isolated_mode::IsolatedModeReplacesIncognito(profile))
          .SetProperty(actions::kShortTitleTextKey,
                       new std::u16string(l10n_util::GetStringUTF16(
                           IDS_APP_MENU_BLOCK_ISOLATED)))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_NEW_INCOGNITO_WINDOW))
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_NEW_INCOGNITO_WINDOW))
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowTabSearch(bwi);
              },
              bwi),
          kActionTabSearch, IDS_TAB_SEARCH_MENU, IDS_TAB_SEARCH_MENU,
          organizer_panel::IsOrganizerPanelFeatureEnabled()
              ? (features::IsRoundedIconsEnabled() ? kManageSearchIcon
                                                   : kTabSearchTabStripOldIcon)
              : (features::IsRoundedIconsEnabled()
                     ? vector_icons::kKeyboardArrowDownIcon
                     : vector_icons::kExpandMoreOldIcon))
          .SetProperty(
              actions::kActionItemPinnableKey,
              static_cast<std::underlying_type_t<actions::ActionPinnableState>>(
                  actions::ActionPinnableState::kNotPinnable))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_TAB_SEARCH))
          .AddSynonyms(GetSynonymsForAction(IDS_ACTION_SYNONYMS_TAB_SEARCH))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                if (context.GetProperty(chrome::kActionInvocationSourceKey) ==
                    chrome::ActionInvocationSource::kAppMenu) {
                  tabs::RecordVerticalTabStripModeChanged(
                      !tabs::VerticalTabStripStateController::From(bwi)
                           ->ShouldDisplayVerticalTabs(),
                      tabs::VerticalTabStripEntryPoint::kAppMenu);
                }
                chrome::ToggleVerticalTabs(bwi);
              },
              bwi))
          .SetActionId(kActionToggleVerticalTabs)
          .SetText(l10n_util::GetStringUTF16(IDS_SWITCH_TO_VERTICAL_TAB))
          .SetTooltipText(l10n_util::GetStringUTF16(IDS_SWITCH_TO_VERTICAL_TAB))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kDockToRightIcon
                                                : kDockToLeftOldIcon))
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_TOGGLE_VERTICAL_TABS))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ToggleVerticalTabsExpandOnHover(bwi);
              },
              bwi))
          .SetActionId(kActionToggleVerticalTabsExpandOnHover)
          .SetText(l10n_util::GetStringUTF16(
              IDS_VERTICAL_TABS_ENABLE_EXPAND_ON_HOVER))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                auto* controller =
                    tabs::VerticalTabStripStateController::From(bwi);
                if (!controller) {
                  // The controller is only instantiated for normal browsers.
                  return;
                }
                bool collapse = controller->GetCollapseState() ==
                                tabs::VerticalTabStripCollapseState::kExpanded;
                controller->RequestCollapse(collapse);
                if (context.GetProperty(chrome::kActionInvocationSourceKey) ==
                    chrome::ActionInvocationSource::kKeyboardShortcut) {
                  base::RecordAction(base::UserMetricsAction(
                      collapse ? "VerticalTabs_TabStrip_"
                                 "KeyboardShortcutToggleCollapsed"
                               : "VerticalTabs_TabStrip_"
                                 "KeyboardShortcutToggleUncollapsed"));
                } else {
                  base::RecordAction(base::UserMetricsAction(
                      collapse
                          ? "VerticalTabs_TabStrip_ButtonToggleCollapsed"
                          : "VerticalTabs_TabStrip_ButtonToggleUncollapsed"));
                }
              },
              bwi))
          .SetActionId(kActionToggleCollapseVertical)
          .SetAccelerator(ui::Accelerator(
              ui::VKEY_L, ui::EF_SHIFT_DOWN | ui::EF_PLATFORM_ACCELERATOR))
          .SetEnabled(false)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowFeedbackPage(bwi,
                                         feedback::kFeedbackSourceVerticalTabs,
                                         /*description_template=*/"",
                                         /*description_placeholder_text=*/"",
                                         /*category_tag=*/"vertical_tabs",
                                         /*extra_diagnostics=*/"");
              },
              bwi))
          .SetActionId(kActionVerticalTabsSendFeedback)
          .SetText(l10n_util::GetStringUTF16(IDS_VERTICAL_TABS_SEND_FEEDBACK))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? vector_icons::kFeedbackIcon
                  : vector_icons::kFeedbackOldIcon,
              ui::kColorIcon))
          .Build());

  if (organizer_panel::IsOrganizerPanelFeatureEnabled()) {
    root_action_item_->AddChild(
        actions::ActionItem::Builder(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  auto* controller = OrganizerPanelController::From(bwi);
                  if (controller) {
                    controller->SetOrganizerVisible(
                        !controller->IsOrganizerPanelVisible());
                  }
                },
                bwi))
            .SetActionId(kActionToggleOrganizerPanel)
            .SetText(GetCleanTitleText(
                l10n_util::GetStringUTF16(IDS_TAB_SEARCH_MENU)))
            .SetTooltipText(GetCleanTooltipText(
                l10n_util::GetStringUTF16(IDS_TAB_SEARCH_MENU)))
            .SetImage(ui::ImageModel::FromVectorIcon(
                features::IsRoundedIconsEnabled() ? kManageSearchIcon
                                                  : kTabSearchTabStripOldIcon,
                ui::kColorIcon))
            .Build());
  }

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                const NewTabTypes new_tab_type =
                    context.GetProperty(chrome::kActionInvocationSourceKey) ==
                            chrome::ActionInvocationSource::kViewButton
                        ? NewTabTypes::kNewTabButton
                        : NewTabTypes::kNewTabCommand;
                chrome::NewTab(bwi, new_tab_type);
              },
              bwi))
          .SetActionId(kActionNewTab)
          .SetText(GetCleanTitleText(l10n_util::GetStringUTF16(IDS_NEW_TAB)))
          .SetTooltipText(
              GetCleanTooltipText(l10n_util::GetStringUTF16(IDS_NEW_TAB)))
          .SetAccelerator(
              ui::Accelerator(GetAcceleratorForCommandId(IDC_NEW_TAB)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? vector_icons::kAddWeight500CustomIcon
                  : vector_icons::kAddOldIcon,
              ui::kColorIcon))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                // This functionality is controlled by the MenuButtonController.
                // It should have a callback for ShowEverythingMenu.
              },
              bwi))
          .SetActionId(kActionTabGroupsMenu)
          .SetText(GetCleanTitleText(
              l10n_util::GetStringUTF16(IDS_SAVED_TAB_GROUPS_MENU)))
          .SetTooltipText(GetCleanTooltipText(
              l10n_util::GetStringUTF16(IDS_SAVED_TAB_GROUPS_MENU)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? kGridViewIcon
                  : kSavedTabGroupBarEverythingOldIcon,
              ui::kColorIcon))
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::Print(bwi);
              },
              bwi),
          kActionPrint, IDS_PRINT, IDS_PRINT,
          features::IsRoundedIconsEnabled() ? kPrintIcon : kPrintMenuOldIcon)
          .SetAccelerator(GetAcceleratorForCommandId(IDC_PRINT))
          .SetEnabled(chrome::CanPrint(bwi))
          .Build());

  const bool is_incognito = profile_->IsIncognitoProfile();
  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, bool is_incognito,
                 actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                BrowserWindowInterface* const browser_for_opening_webui =
                    webui::GetBrowserForOpeningWebUi(bwi);
                if (is_incognito) {
                  chrome::ShowIncognitoClearBrowsingDataDialog(
                      browser_for_opening_webui);
                } else {
                  chrome::ShowClearBrowsingDataDialog(
                      browser_for_opening_webui);
                }
              },
              bwi, is_incognito),
          kActionClearBrowsingData, IDS_CLEAR_BROWSING_DATA,
          IDS_CLEAR_BROWSING_DATA,
          features::IsRoundedIconsEnabled() ? kDeleteIcon
                                            : kTrashCanRefreshOldIcon)
          .SetEnabled(is_incognito ||
                      (!is_guest_session && !profile->IsSystemProfile()))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_CLEAR_BROWSING_DATA))
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_CLEAR_BROWSING_DATA))
          .Build());

  if (chrome::CanOpenTaskManager()) {
    root_action_item_->AddChild(
        ChromeMenuAction(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  chrome::OpenTaskManager(bwi);
                },
                bwi),
            kActionTaskManager, IDS_TASK_MANAGER, IDS_TASK_MANAGER,
            vector_icons::kTableChartIcon)
            .Build());

    root_action_item_->AddChild(
        ChromeMenuAction(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  chrome::OpenTaskManager(
                      bwi, task_manager::StartAction::kMoreTools);
                },
                bwi),
            kActionTaskManagerAppMenu, IDS_TASK_MANAGER, IDS_TASK_MANAGER,
            vector_icons::kTableChartIcon,
            /*is_pinnable=*/false)
            .SetAccelerator(
                GetAcceleratorForCommandId(IDC_TASK_MANAGER_SHORTCUT))
            .AddSynonyms(GetSynonymsForAction(IDS_ACTION_SYNONYMS_TASK_MANAGER))
            .Build());
    root_action_item_->AddChild(
        ChromeMenuAction(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  chrome::OpenTaskManager(bwi,
                                          task_manager::StartAction::kShortcut);
                },
                bwi),
            kActionTaskManagerShortcut, IDS_TASK_MANAGER, IDS_TASK_MANAGER,
            vector_icons::kTableChartIcon,
            /*is_pinnable=*/false)
            .Build());
    root_action_item_->AddChild(
        ChromeMenuAction(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  chrome::OpenTaskManager(
                      bwi, task_manager::StartAction::kContextMenu);
                },
                bwi),
            kActionTaskManagerContextMenu, IDS_TASK_MANAGER, IDS_TASK_MANAGER,
            vector_icons::kTableChartIcon,
            /*is_pinnable=*/false)
            .Build());
    root_action_item_->AddChild(
        ChromeMenuAction(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  chrome::OpenTaskManager(bwi,
                                          task_manager::StartAction::kMainMenu);
                },
                bwi),
            kActionTaskManagerMainMenu, IDS_TASK_MANAGER, IDS_TASK_MANAGER,
            vector_icons::kTableChartIcon,
            /*is_pinnable=*/false)
            .Build());
  }

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                const auto trigger = static_cast<SidePanelOpenTrigger>(
                    context.GetProperty(kSidePanelOpenTriggerKey));
                const auto source =
                    context.GetProperty(chrome::kActionInvocationSourceKey);
                const bool from_toolbar_button =
                    trigger ==
                        SidePanelOpenTrigger::kPinnedEntryToolbarButton ||
                    trigger == SidePanelOpenTrigger::kOverflowMenu ||
                    source == chrome::ActionInvocationSource::kViewButton;
                const DevToolsOpenedByAction opened_by =
                    from_toolbar_button
                        ? DevToolsOpenedByAction::kPinnedToolbarButton
                        : DevToolsOpenedByAction::kMainMenuOrMainShortcut;
                chrome::ToggleDevToolsWindow(bwi, DevToolsToggleAction::Show(),
                                             opened_by);
              },
              bwi),
          kActionDevTools, IDS_DEV_TOOLS, IDS_DEV_TOOLS,
          features::IsRoundedIconsEnabled() ? kCodeIcon
                                            : kDeveloperToolsOldIcon)
          .SetAccelerator(GetAcceleratorForCommandId(IDC_DEV_TOOLS))
          .AddSynonyms(GetSynonymsForAction(IDS_ACTION_SYNONYMS_DEV_TOOLS))
          .Build());

  if (bwi->GetType() == BrowserWindowInterface::TYPE_NORMAL) {
    root_action_item_->AddChild(
        ChromeMenuAction(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, TabStripModel* tab_strip_model,
                   actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  if (context.GetProperty(chrome::kActionInvocationSourceKey) ==
                      chrome::ActionInvocationSource::kAppMenu) {
                    chrome::SendTabToSelf(bwi);
                    return;
                  }
                  send_tab_to_self::ShowBubble(
                      tab_strip_model->GetActiveWebContents(),
                      send_tab_to_self::ShareEntryPoint::kToolbarIcon);
                },
                bwi, tab_strip_model),
            kActionSendTabToSelf, IDS_SEND_TAB_TO_SELF, IDS_SEND_TAB_TO_SELF,
            features::IsRoundedIconsEnabled() ? kDevicesIcon
                                              : kDevicesChromeRefreshOldIcon)
            .SetEnabled(chrome::CanSendTabToSelf(bwi))
            .SetVisible(!sharing_hub::SharingIsDisabledByPolicy(profile))
            .AddSynonyms(
                GetSynonymsForAction(IDS_ACTION_SYNONYMS_SEND_TAB_TO_SELF))
            .Build());
  }

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowTranslateBubble(bwi);
              },
              bwi),
          kActionShowTranslate, IDS_SHOW_TRANSLATE, IDS_TOOLTIP_TRANSLATE,
          vector_icons::kGTranslateIcon)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                tabs::TabInterface& tab =
                    CHECK_DEREF(bwi->GetActiveTabInterface());
                auto* controller =
                    CookieControlsPageActionController::From(tab);
                CHECK(controller);
                controller->ExecutePageAction(
                    CHECK_DEREF(BrowserView::GetBrowserViewForBrowser(bwi))
                        .toolbar_button_provider());
              },
              bwi))
          .SetActionId(kActionShowCookieControls)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                std::underlying_type_t<page_actions::PageActionTrigger>
                    page_action_trigger = context.GetProperty(
                        page_actions::kPageActionTriggerKey);
                if (page_action_trigger !=
                    page_actions::kInvalidPageActionTrigger) {
                  RecordBookmarkPageActionExecution(
                      static_cast<page_actions::PageActionTrigger>(
                          page_action_trigger));
                }

                chrome::BookmarkCurrentTab(bwi);
              },
              bwi))
          .SetActionId(kActionBookmarkThisTab)
          .SetText(GetCleanTitleText(
              l10n_util::GetStringUTF16(IDS_BOOKMARK_THIS_TAB)))
          .SetTooltipText(GetCleanTooltipText(
              l10n_util::GetStringUTF16(IDS_BOOKMARK_THIS_TAB)))
          .SetImage(ui::ImageModel::FromVectorIcon(omnibox::kStarIcon,
                                                   ui::kColorIcon))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_BOOKMARK_THIS_TAB))
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_BOOKMARK_THIS_TAB))
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::GenerateQRCode(bwi);
              },
              bwi),
          kActionQrCodeGenerator, IDS_APP_MENU_CREATE_QR_CODE,
          IDS_APP_MENU_CREATE_QR_CODE,
          features::IsRoundedIconsEnabled() ? kQrCodeIcon
                                            : kQrCodeChromeRefreshOldIcon)
          .SetEnabled(false)
          .SetVisible(!sharing_hub::SharingIsDisabledByPolicy(profile))
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_QR_CODE_GENERATOR))
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, TabStripModel* tab_strip_model,
                 actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                auto page_action_trigger =
                    context.GetProperty(page_actions::kPageActionTriggerKey);
                // If triggered by omnibox page action, do nothing.
                if (page_action_trigger !=
                    page_actions::kInvalidPageActionTrigger) {
                  return;
                }

                auto* controller = autofill::AddressBubblesIconController::Get(
                    tab_strip_model->GetActiveWebContents());
                if (controller && controller->GetBubbleView()) {
                  controller->GetBubbleView()->Hide();
                } else {
                  chrome::ShowAddresses(bwi);
                }
              },
              bwi, tab_strip_model),
          kActionShowAddressesBubbleOrPage,
          IDS_YOUR_SAVED_INFO_CONTACT_INFO_SUBMENU_OPTION,
          IDS_YOUR_SAVED_INFO_CONTACT_INFO_SUBMENU_OPTION,
          features::IsRoundedIconsEnabled()
              ? vector_icons::kLocationOnIcon
              : vector_icons::kLocationOnChromeRefreshOldIcon)
          .SetEnabled(!is_guest_session)
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, TabStripModel* tab_strip_model,
                 actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                auto page_action_trigger =
                    context.GetProperty(page_actions::kPageActionTriggerKey);
                // When page action is migrated, clicking on the omnibox page
                // should not close the bubble or navigate to `Payment Methods`
                // settings page.
                // Page action trigger is a valid value only when this action
                // is triggered from the migrated page action icon.
                if (page_action_trigger !=
                    page_actions::kInvalidPageActionTrigger) {
                  return;
                }

                auto hide_bubble = [tab_strip_model](int command_id) -> bool {
                  auto* controller = autofill::SavePaymentIconController::Get(
                      tab_strip_model->GetActiveWebContents(), command_id);
                  if (controller && controller->GetPaymentBubbleView()) {
                    controller->GetPaymentBubbleView()->Hide();
                    return true;
                  }
                  return false;
                };
                const bool bubble_hidden =
                    hide_bubble(IDC_SAVE_CREDIT_CARD_FOR_PAGE) ||
                    hide_bubble(IDC_SAVE_IBAN_FOR_PAGE);
                if (!bubble_hidden) {
                  chrome::ShowPaymentMethods(bwi);
                }
              },
              bwi, tab_strip_model),
          kActionShowPaymentsBubbleOrPage,
          IDS_YOUR_SAVED_INFO_PAYMENTS_SUBMENU_OPTION,
          IDS_YOUR_SAVED_INFO_PAYMENTS_SUBMENU_OPTION,
          features::IsRoundedIconsEnabled() ? kCreditCardIcon
                                            : kCreditCardChromeRefreshOldIcon)
          .SetEnabled(!is_guest_session)
          .Build());

  // TODO(crbug.com/435220196): Ideally this action would have
  // ChromeLabsCoordinator passed in as a dependency directly.
  if (IsChromeLabsEnabled() && !web_app::AppBrowserController::IsWebApp(bwi)) {
    root_action_item_->AddChild(
        ChromeMenuAction(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  ChromeLabsCoordinator::From(bwi)->ShowOrHide();
                },
                bwi),
            kActionShowChromeLabs, IDS_CHROMELABS, IDS_CHROMELABS,
            features::IsRoundedIconsEnabled() ? vector_icons::kScienceIcon
                                              : vector_icons::kScienceOldIcon)
            .SetVisible(ShouldShowChromeLabsUI(profile))
            .Build());
  }

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, TabStripModel* tab_strip_model,
                 actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                content::WebContents* const web_contents =
                    tab_strip_model->GetActiveWebContents();
                if (PasswordsModelDelegateFromWebContents(web_contents)
                        ->GetState() == password_manager::ui::INACTIVE_STATE) {
                  chrome::ShowPasswordManager(bwi);
                } else {
                  auto* const controller =
                      ManagePasswordsUIController::FromWebContents(
                          web_contents);
                  if (controller->IsShowingBubble()) {
                    controller->HideBubble(
                        /*initiated_by_bubble_manager=*/false);
                  } else {
                    chrome::ManagePasswordsForPage(bwi);
                  }
                }
              },
              bwi, tab_strip_model),
          kActionShowPasswordsBubbleOrPage, IDS_VIEW_PASSWORDS,
          IDS_VIEW_PASSWORDS,
          features::IsRoundedIconsEnabled()
              ? vector_icons::kPasswordManagerIcon
              : vector_icons::kPasswordManagerOldIcon)
          .SetEnabled(!is_guest_session)
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating([](actions::ActionItem* item,
                                 actions::ActionInvocationContext context) {
            profiles::SwitchToGuestProfile();
          }),
          kActionOpenGuestProfile, IDS_OPEN_GUEST_PROFILE,
          IDS_OPEN_GUEST_PROFILE,
          features::IsRoundedIconsEnabled() ? kAccountBoxIcon
                                            : kAccountBoxOldIcon,
          /*is_pinnable=*/false)
          .SetProperty(views::kElementIdentifierKey,
                       AppMenuModel::kProfileOpenGuestItem)
          .SetVisible(profile && !profile->IsIncognitoProfile() &&
                      !profile->IsGuestSession() &&
                      !profile->IsEnterpriseIsolatedModeProfile() &&
                      g_browser_process &&
                      g_browser_process->profile_manager() &&
                      profiles::IsGuestModeEnabled(*profile))
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_OPEN_GUEST_PROFILE))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                InspectUI::InspectDevices(bwi);
              },
              bwi))
          .SetActionId(kActionDevToolsDevices)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ToggleDevToolsWindow(
                    bwi, DevToolsToggleAction::Inspect(),
                    DevToolsOpenedByAction::kInspectorModeShortcut);
              },
              bwi))
          .SetActionId(kActionDevToolsInspect)
          .SetText(GetCleanTitleText(
              l10n_util::GetStringUTF16(IDS_CONTENT_CONTEXT_INSPECTELEMENT)))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ExecuteCommand(bwi, IDC_PROFILING_ENABLED);
              },
              bwi))
          .SetActionId(kActionProfilingEnabled)
          .SetText(l10n_util::GetStringUTF16(IDS_PROFILING_ENABLED))
          .SetTooltipText(l10n_util::GetStringUTF16(IDS_PROFILING_ENABLED))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                content::WebContents* const web_contents =
                    bwi->GetTabStripModel()->GetActiveWebContents();
                if (web_contents) {
                  ShowPageInfoDialog(
                      web_contents,
                      base::BindOnce(
                          [](BrowserWindowInterface* bwi,
                             views::Widget::ClosedReason closed_reason,
                             bool reload_prompt) {
                            if (reload_prompt) {
                              return;
                            }
                            if (closed_reason != views::Widget::ClosedReason::
                                                     kEscKeyPressed &&
                                closed_reason != views::Widget::ClosedReason::
                                                     kCloseButtonClicked) {
                              return;
                            }
                            content::WebContents* const active_contents =
                                bwi->GetTabStripModel()->GetActiveWebContents();
                            if (active_contents) {
                              active_contents->Focus();
                            }
                          },
                          bwi),
                      bubble_anchor_util::Anchor::kAppMenuButton);
                }
              },
              bwi))
          .SetActionId(kActionWebAppMenuAppInfo)
          .SetText(GetCleanTitleText(
              l10n_util::GetStringUTF16(IDS_APP_CONTEXT_MENU_SHOW_INFO)))
          .SetTooltipText(GetCleanTooltipText(
              l10n_util::GetStringUTF16(IDS_APP_CONTEXT_MENU_SHOW_INFO)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? omnibox::kPageInfoCustomIcon
                  : omnibox::kSecurePageInfoChromeRefreshOldIcon))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                BrowserSelectFileDialogController::From(bwi)->OpenFile();
              },
              bwi))
          .SetActionId(kActionOpenFile)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowExtensions(bwi);
              },
              bwi))
          .SetActionId(kActionExtensionsSubmenuManageExtensions)
          .SetText(l10n_util::GetStringUTF16(
              IDS_EXTENSIONS_SUBMENU_MANAGE_EXTENSIONS_ITEM))
          .SetTooltipText(l10n_util::GetStringUTF16(
              IDS_EXTENSIONS_SUBMENU_MANAGE_EXTENSIONS_ITEM))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? vector_icons::kChromeExtensionIcon
                  : vector_icons::kExtensionChromeRefreshOldIcon))
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_MANAGE_EXTENSIONS))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowWebStore(bwi, extension_urls::kAppMenuUtmSource);
              },
              bwi))
          .SetActionId(kActionExtensionsSubmenuVisitChromeWebStore)
          .SetText(l10n_util::GetStringUTF16(
              IDS_EXTENSIONS_SUBMENU_CHROME_WEBSTORE_ITEM))
          .SetTooltipText(l10n_util::GetStringUTF16(
              IDS_EXTENSIONS_SUBMENU_CHROME_WEBSTORE_ITEM))
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
          .SetImage(ui::ImageModel::FromVectorIcon(
              vector_icons::kGoogleChromeWebstoreIcon, ui::kColorIcon))
#endif
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_VISIT_CHROME_WEB_STORE))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                BrowserUserEducationInterface::From(bwi)
                    ->NotifyNewBadgeFeatureUsed(
                        features::kSkillsAndExtensionsAppMenu);
                chrome::ShowSkillsYourSkills(
                    webui::GetBrowserForOpeningWebUi(bwi));
              },
              bwi))
          .SetActionId(kActionManageSkills)
          .SetText(l10n_util::GetStringUTF16(IDS_SKILLS_MENU_MANAGE_SKILLS))
          .SetTooltipText(
              l10n_util::GetStringUTF16(IDS_SKILLS_MENU_MANAGE_SKILLS))
          .SetImage(ui::ImageModel::FromVectorIcon(kContractIcon))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                BrowserUserEducationInterface::From(bwi)
                    ->NotifyNewBadgeFeatureUsed(
                        features::kSkillsAndExtensionsAppMenu);
                chrome::ShowSkillsBrowse(webui::GetBrowserForOpeningWebUi(bwi));
              },
              bwi))
          .SetActionId(kActionBrowseSkills)
          .SetText(l10n_util::GetStringUTF16(IDS_SKILLS_MENU_BROWSE_SKILLS))
          .SetTooltipText(
              l10n_util::GetStringUTF16(IDS_SKILLS_MENU_BROWSE_SKILLS))
          .SetImage(ui::ImageModel::FromVectorIcon(kExploreIcon))
          .Build());

  if (ttc::TtcKeyedService* service =
          ttc::TtcKeyedService::Get(bwi->GetProfile());
      service && service->IsEnabled()) {
    root_action_item_->AddChild(
        ChromeMenuAction(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  chrome::ShowTtcMenuItem(bwi);
                },
                bwi),
            kActionShowTtcMenu, IDS_TTC_ENTRYPOINT_LABEL,
            IDS_TTC_ENTRYPOINT_LABEL,
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
            vector_icons::kAudioSparkIcon,
#else
            features::IsRoundedIconsEnabled()
                ? vector_icons::kMicFilledIcon
                : vector_icons::kMicChromeRefreshOldIcon,
#endif
            /*is_pinnable=*/false)
            .Build());
  }
}

void BrowserActions::InitializeToolbarAndMiscActions() {
  Profile* const profile = base::to_address(profile_);
  BrowserWindowInterface* const bwi = base::to_address(bwi_);
  TabStripModel* const tab_strip_model = bwi_->GetTabStripModel();

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](TabStripModel* tab_strip_model, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                content::WebContents* const web_contents =
                    tab_strip_model->GetActiveWebContents();
                const GURL& url = chrome::GetURLToBookmark(web_contents);
                IntentPickerTabHelper* const intent_picker_tab_helper =
                    IntentPickerTabHelper::From(
                        tab_strip_model->GetActiveTab());
                CHECK(intent_picker_tab_helper);
                intent_picker_tab_helper->ShowIntentPickerBubbleOrLaunchApp(
                    url);
              },
              tab_strip_model))
          .SetActionId(kActionShowIntentPicker)
          .SetText(GetCleanTitleText(
              l10n_util::GetStringUTF16(IDS_TOOLTIP_INTENT_PICKER_ICON)))
          .SetTooltipText(GetCleanTooltipText(
              l10n_util::GetStringUTF16(IDS_TOOLTIP_INTENT_PICKER_ICON)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? kOpenInNewIcon
                  : kOpenInNewChromeRefreshOldIcon,
              ui::kColorIcon))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](TabStripModel* tab_strip_model, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                // Show the File System Access bubble if applicable for
                // the current page state.
                FileSystemAccessBubbleController::Show(
                    tab_strip_model->GetActiveWebContents());
              },
              tab_strip_model))
          .SetActionId(kActionShowFileSystemAccess)
          .SetText(GetCleanTitleText(l10n_util::GetStringUTF16(
              IDS_FILE_SYSTEM_ACCESS_WRITE_USAGE_TOOLTIP)))
          .SetTooltipText(GetCleanTooltipText(l10n_util::GetStringUTF16(
              IDS_FILE_SYSTEM_ACCESS_WRITE_USAGE_TOOLTIP)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kFileSaveIcon
                                                : kFileSaveChromeRefreshOldIcon,
              ui::kColorIcon))
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, TabStripModel* tab_strip_model,
                 actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::CopyURL(bwi, tab_strip_model->GetActiveWebContents());
              },
              bwi, tab_strip_model),
          kActionCopyUrl, IDS_APP_MENU_COPY_LINK, IDS_APP_MENU_COPY_LINK,
          features::IsRoundedIconsEnabled() ? vector_icons::kLinkIcon
                                            : kLinkChromeRefreshOldIcon)
          .SetEnabled(chrome::CanCopyUrl(bwi))
          .SetVisible(!sharing_hub::SharingIsDisabledByPolicy(profile))
          .Build());

  // TODO(crbug.com/435220196): Ideally this action would have
  // CastBrowserController passed in as a dependency directly.
  actions::ActionItem* media_router_action;
  root_action_item_->AddChild(
      StatefulChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                // TODO(crbug.com/356468503): Figure out how to capture
                // action invocation location.
                auto* cast_browser_controller =
                    media_router::CastBrowserController::From(bwi);
                if (cast_browser_controller) {
                  cast_browser_controller->ToggleDialog();
                } else {
                  chrome::RouteMediaInvokedFromAppMenu(bwi);
                }
              },
              bwi),
          kActionRouteMedia, IDS_MEDIA_ROUTER_MENU_ITEM_TITLE,
          IDS_MEDIA_ROUTER_ICON_TOOLTIP_TEXT,
          features::IsRoundedIconsEnabled() ? kCastIcon
                                            : kCastChromeRefreshOldIcon)
          .SetEnabled(chrome::CanRouteMedia(bwi))
          .AddSynonyms(GetSynonymsForAction(IDS_ACTION_SYNONYMS_ROUTE_MEDIA))
          .CopyAddressTo(&media_router_action)
          .Build());
  CastToolbarButtonUtil::AddCastChildActions(media_router_action, bwi);

  // TODO(crbug.com/435220196): Ideally this action would have
  // DownloadToolbarUIController passed in as a dependency directly.
  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
#if BUILDFLAG(IS_CHROMEOS)
                chrome::ShowDownloads(webui::GetBrowserForOpeningWebUi(bwi));
#else
                if (auto* controller = DownloadToolbarUIController::From(bwi)) {
                  controller->InvokeUI();
                }
#endif
              },
              bwi),
          kActionShowDownloads, IDS_SHOW_DOWNLOADS, IDS_TOOLTIP_DOWNLOAD_ICON,
          features::IsRoundedIconsEnabled()
              ? kDownloadIcon
              : kDownloadToolbarButtonChromeRefreshOldIcon)
          .Build());

  if (tab_groups::SavedTabGroupUtils::SupportsSharedTabGroups()) {
    root_action_item_->AddChild(
        ChromeMenuAction(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  chrome::OpenFeedbackDialog(
                      bwi, feedback::kFeedbackSourceDesktopTabGroups,
                      /*description_template=*/std::string(),
                      /*category_tag=*/"tab_group_share");
                },
                bwi),
            kActionSendSharedTabGroupFeedback,
            IDS_DATA_SHARING_SHARED_GROUPS_FEEDBACK,
            IDS_DATA_SHARING_SHARED_GROUPS_FEEDBACK,
            features::IsRoundedIconsEnabled() ? vector_icons::kFeedbackIcon
                                              : vector_icons::kFeedbackOldIcon)
            .Build());
  }

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                views::BubbleAnchor page_action_anchor;
                if (ToolbarButtonProvider* toolbar_button_provider =
                        ToolbarButtonProvider::From(bwi)) {
                  page_action_anchor =
                      toolbar_button_provider->GetPageActionBubbleAnchor(
                          kActionShowCollaborationRecentActivity);
                }
                if (!page_action_anchor) {
                  if (BrowserElements* elements = BrowserElements::From(bwi)) {
                    for (const ui::ElementIdentifier id :
                         {kCollaborationMessagingPageActionIconElementId,
                          kLocationBarElementId}) {
                      if (ui::TrackedElement* element =
                              elements->GetElement(id)) {
                        page_action_anchor = views::BubbleAnchor(element);
                        break;
                      }
                    }
                  }
                }
                if (!page_action_anchor) {
                  return;
                }

                tabs::TabInterface* tab = bwi->GetActiveTabInterface();
                CHECK(tab);

                Profile* profile = bwi->GetProfile();
                CHECK(profile);

                RecentActivityBubbleCoordinator* bubble_coordinator =
                    RecentActivityBubbleCoordinator::From(bwi);
                if (!bubble_coordinator || bubble_coordinator->IsShowing()) {
                  return;
                }

                const std::optional<tab_groups::TabGroupId> group =
                    tab->GetGroup();
                CHECK(group.has_value());

                const tab_groups::TabGroupId group_id = group.value();
                int32_t tab_id = tab->GetHandle().raw_value();
                auto* web_contents = tab->GetContents();

                const std::vector<collaboration::messaging::ActivityLogItem>
                    tab_activity_log =
                        tab_groups::SavedTabGroupUtils::GetRecentActivity(
                            profile, group_id, tab_id);
                const std::vector<collaboration::messaging::ActivityLogItem>
                    group_activity_log =
                        tab_groups::SavedTabGroupUtils::GetRecentActivity(
                            profile, group_id);

                bubble_coordinator->ShowForCurrentTab(
                    page_action_anchor, web_contents, tab_activity_log,
                    group_activity_log, profile);
              },
              bwi))
          .SetActionId(kActionShowCollaborationRecentActivity)
          .SetImage(ui::ImageModel().FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? kPersonFilledIcon
                  : kPersonFilledPaddedSmallOldIcon,
              ui::kColorIcon))
          .Build());

  auto* ai_mode_button_service =
      AiModeButtonServiceFactory::GetForProfile(base::to_address(profile_));
  if (ai_mode_button_service) {
    // If `ai_mode_button_service` is null, it will remain null and the button
    // will not be needed.
    root_action_item_->AddChild(
        actions::ActionItem::Builder(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  bool via_keyboard = false;

                  std::underlying_type_t<page_actions::PageActionTrigger>
                      page_action_trigger = context.GetProperty(
                          page_actions::kPageActionTriggerKey);

                  if ((page_action_trigger !=
                       page_actions::kInvalidPageActionTrigger) &&
                      page_action_trigger ==
                          std::to_underlying(
                              page_actions::PageActionTrigger::kKeyboard)) {
                    via_keyboard = true;
                  }

                  tabs::TabInterface* active_tab = bwi->GetActiveTabInterface();
                  CHECK(active_tab);

                  content::WebContents* web_contents =
                      active_tab->GetContents();
                  CHECK(web_contents);

                  OmniboxController* omnibox_controller =
                      search::GetOmniboxController(web_contents);
                  CHECK(omnibox_controller);

                  omnibox::AiModePageActionController::OpenAiMode(
                      *omnibox_controller, via_keyboard);
                },
                bwi))
            .SetActionId(kActionAiMode)
            .SetImage(ui::ImageModel::FromVectorIcon(
                features::IsRoundedIconsEnabled()
                    ? omnibox::kSearchSparkIcon
                    : omnibox::kSearchSparkOldIcon))
            .SetProperty(actions::kActionItemPinnableKey, false)
            .Build());
  }

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                tabs::TabInterface* active_tab = bwi->GetActiveTabInterface();
                CHECK(active_tab);

                std::underlying_type_t<page_actions::PageActionTrigger>
                    page_action_trigger = context.GetProperty(
                        page_actions::kPageActionTriggerKey);
                CHECK_NE(page_action_trigger,
                         page_actions::kInvalidPageActionTrigger);

                LensOverlayHomeworkPageActionController::From(*active_tab)
                    ->HandlePageActionEvent(
                        static_cast<page_actions::PageActionTrigger>(
                            page_action_trigger) ==
                        page_actions::PageActionTrigger::kKeyboard);
              },
              bwi))
          .SetActionId(kActionLensOverlayHomework)
          .SetImage(ui::ImageModel::FromVectorIcon(
              GetLensOverlayHomeworkIcon(profile)))
          .SetText(l10n_util::GetStringUTF16(
              IDS_CONTENT_LENS_OVERLAY_ASK_GOOGLE_ENTRYPOINT_LABEL))
          .SetTooltipText(l10n_util::GetStringUTF16(
              IDS_CONTENT_LENS_OVERLAY_ASK_GOOGLE_ENTRYPOINT_LABEL))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                auto* toolbar_button_provider =
                    CHECK_DEREF(BrowserView::GetBrowserViewForBrowser(bwi))
                        .toolbar_button_provider();
                if (toolbar_button_provider) {
                  toolbar_button_provider->GetPinnedToolbarActions()
                      ->UpdatePinnedStateAndAnnounce(
                          context.GetProperty(kActionIdKey), true);
                }
              },
              bwi))
          .SetActionId(kActionPinActionToToolbar)
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kKeepIcon : kKeepOldIcon,
              ui::kColorIcon))
          .SetText(GetCleanTitleText(l10n_util::GetStringUTF16(
              IDS_SIDE_PANEL_TOOLBAR_BUTTON_CXMENU_PIN)))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                auto* toolbar_button_provider =
                    CHECK_DEREF(BrowserView::GetBrowserViewForBrowser(bwi))
                        .toolbar_button_provider();
                if (toolbar_button_provider) {
                  toolbar_button_provider->GetPinnedToolbarActions()
                      ->UpdatePinnedStateAndAnnounce(
                          context.GetProperty(kActionIdKey), false);
                }
              },
              bwi))
          .SetActionId(kActionUnpinActionFromToolbar)
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kKeepOffIcon
                                                : kKeepOffOldIcon,
              ui::kColorIcon))
          .SetText(GetCleanTitleText(l10n_util::GetStringUTF16(
              IDS_SIDE_PANEL_TOOLBAR_BUTTON_CXMENU_UNPIN)))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::BrowserCommandController::From(bwi)
                    ->ShowCustomizeChromeSidePanel(
                        SidePanelOpenTrigger::kAppMenu,
                        CustomizeChromeSection::kToolbar);
              },
              bwi))
          .SetActionId(kActionSidePanelShowCustomizeChromeToolbar)
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kSettingsIcon
                                                : kSettingsMenuOldIcon,
              ui::kColorIcon))
          .SetText(GetCleanTitleText(
              l10n_util::GetStringUTF16(IDS_SHOW_CUSTOMIZE_CHROME_TOOLBAR)))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(
                    base::UserMetricsAction("InstallWebAppFromMenu"));
                web_app::CreateWebAppFromCurrentWebContents(
                    bwi, web_app::WebAppInstallFlow::kInstallSite);
              },
              bwi))
          .SetActionId(kActionInstallPwa)
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? vector_icons::kInstallDesktopIcon
                  : kInstallDesktopChromeRefreshOldIcon,
              ui::kColorIcon))
          .SetProperty(actions::kActionItemPinnableKey, false)
          .AddSynonyms(GetSynonymsForAction(IDS_ACTION_SYNONYMS_INSTALL_PWA))
          // Text and TooltipText are not populated yet because they are
          // dynamic. They depend on the current tab WebContents.
          .Build());

  // Actions that do not directly show up in chrome UI.
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::NewWindow(bwi, GetInvocationEventTime(context));
              },
              bwi))
          .SetActionId(kActionNewWindow)
          .SetText(GetCleanTitleText(l10n_util::GetStringUTF16(IDS_NEW_WINDOW)))
          .SetTooltipText(
              GetCleanTooltipText(l10n_util::GetStringUTF16(IDS_NEW_WINDOW)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kNewWindowIcon
                                                : kNewWindowOldIcon,
              ui::kColorIcon))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_NEW_WINDOW))
          .Build());
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {},
              bwi))
          .SetActionId(kActionFakePageActionForDebug)
          .Build());
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                CHECK_DEREF(BrowserView::GetBrowserViewForBrowser(bwi)).Cut();
              },
              bwi))
          .SetActionId(actions::kActionCut)
          .SetText(GetCleanTitleText(l10n_util::GetStringUTF16(IDS_CUT)))
          .SetTooltipText(
              GetCleanTooltipText(l10n_util::GetStringUTF16(IDS_CUT)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kContentCutIcon
                                                : kCutMenuOldIcon))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_CUT))
          .Build());
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                CHECK_DEREF(BrowserView::GetBrowserViewForBrowser(bwi)).Copy();
              },
              bwi))
          .SetActionId(actions::kActionCopy)
          .SetText(GetCleanTitleText(l10n_util::GetStringUTF16(IDS_COPY)))
          .SetTooltipText(
              GetCleanTooltipText(l10n_util::GetStringUTF16(IDS_COPY)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? vector_icons::kContentCopyIcon
                                                : kCopyMenuOldIcon))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_COPY))
          .Build());
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                CHECK_DEREF(BrowserView::GetBrowserViewForBrowser(bwi)).Paste();
              },
              bwi))
          .SetActionId(actions::kActionPaste)
          .SetText(GetCleanTitleText(l10n_util::GetStringUTF16(IDS_PASTE)))
          .SetTooltipText(
              GetCleanTooltipText(l10n_util::GetStringUTF16(IDS_PASTE)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kContentPasteIcon
                                                : kPasteMenuOldIcon))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_PASTE))
          .Build());
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::BrowserCommandController::From(bwi)
                    ->ShowCustomizeChromeSidePanel(
                        SidePanelOpenTrigger::kNewTabFooter,
                        CustomizeChromeSection::kFooter);
              },
              bwi))
          .SetActionId(kActionSidePanelShowCustomizeChromeFooter)
          .Build());

  if (glic::GlicEnabling::IsProfileEligible(profile) &&
      ttc::AiOverlayDialogController::IsEnabledForProfile(profile)) {
    std::unique_ptr<actions::ActionItem> item =
        actions::ActionItem::Builder(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  if (auto* controller =
                          ttc::AiOverlayDialogController::From(bwi)) {
                    controller->ToggleOverlay();
                  }
                },
                bwi))
            .SetActionId(kActionShowAiOverlayDialog)
            .SetText(l10n_util::GetStringUTF16(IDS_APPMENU_TOOLTIP))
            .SetTooltipText(l10n_util::GetStringUTF16(IDS_APPMENU_TOOLTIP))
            .SetImage(ui::ImageModel::FromVectorIcon(
                features::IsRoundedIconsEnabled() ? vector_icons::kMicFilledIcon
                                                  : vector_icons::kMicOldIcon,
                ui::kColorIcon, ui::SimpleMenuModel::kDefaultIconSize))
            .SetProperty(
                actions::kActionItemPinnableKey,
                static_cast<
                    std::underlying_type_t<actions::ActionPinnableState>>(
                    actions::ActionPinnableState::kPinnable))
            .Build();

    item->SetProperty(
        kCustomPinnedActionToolbarButtonFactoryKey,
        std::make_unique<CreateCustomPinnedActionToolbarButtonCallback>(
            base::BindRepeating(
                [](BrowserWindowInterface* browser, actions::ActionId action_id,
                   base::WeakPtr<PinnedToolbarActionsContainer> container)
                    -> std::unique_ptr<PinnedActionToolbarButton> {
                  return std::make_unique<AiOverlayToolbarButton>(
                      browser, action_id, container);
                })));
    root_action_item_->AddChild(std::move(item));
  }

  // Registration of Gemini in Chrome Anchored Cues, but requires call-time
  // configuration to update the label, button text, and suggested prompt. As
  // such, this action is disabled upon registration, and enabled at call time
  // by OnTriggerAnchoredMessage().
  auto* glic_service = glic::GlicKeyedService::Get(bwi->GetProfile());
  if (glic_service) {
    root_action_item_->AddChild(
        actions::ActionItem::Builder(
            base::BindRepeating([](actions::ActionItem* item,
                                   actions::ActionInvocationContext context) {
              DUMP_WILL_BE_NOTREACHED()
                  << "Contextual cueing action invoked without being "
                     "configured by OnTriggerAnchoredMessage";
            }))
            .SetActionId(kActionGlicContextualCueing)
            .SetEnabled(false)
            .SetVisible(false)
            .SetText(l10n_util::GetStringUTF16(IDS_SETTINGS_GLIC_PAGE_TITLE))
            .SetImage(ui::ImageModel::FromVectorIcon(
                glic::GlicVectorIconManager::GetVectorIcon(
                    IDR_GLIC_BUTTON_VECTOR_ICON),
                ui::kColorIcon))
            .Build());
    root_action_item_->AddChild(
        actions::ActionItem::Builder(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  PrefService* profile_prefs = bwi->GetProfile()->GetPrefs();
                  profile_prefs->SetBoolean(
                      glic::prefs::kGlicPinnedToTabstrip,
                      !profile_prefs->GetBoolean(
                          glic::prefs::kGlicPinnedToTabstrip));
                },
                bwi))
            .SetActionId(kActionGlicTogglePin)
            .SetText(l10n_util::GetStringUTF16(IDS_GLIC_PIN))
            .Build());
    root_action_item_->AddChild(
        ChromeMenuAction(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  auto* service =
                      glic::GlicKeyedService::Get(bwi->GetProfile());
                  if (service) {
                    service->ShowUI(
                        bwi, glic::mojom::InvocationSource::kThreeDotsMenu);
                  }
                },
                bwi),
            kActionOpenGlic, IDS_GLIC_THREE_DOT_MENU_ITEM,
            IDS_GLIC_THREE_DOT_MENU_ITEM,
            glic::GlicVectorIconManager::GetVectorIcon(
                IDR_GLIC_BUTTON_VECTOR_ICON),
            /*is_pinnable=*/false)
            .AddSynonyms(GetSynonymsForAction(IDS_ACTION_SYNONYMS_OPEN_GLIC))
            .Build());

    // Only offered when Smart Selection opens the overlay directly.
    if (bwi->GetType() == BrowserWindowInterface::TYPE_NORMAL &&
        base::FeatureList::IsEnabled(
            features::kGlicSmartSelectionToolbarButton) &&
        base::FeatureList::IsEnabled(
            features::kGlicSelectionOverlayPromptBox) &&
        glic::GetGlicProviderSpec(bwi->GetProfile())
            .SupportsFeature(glic::GlicFeature::kCaptureRegion)) {
      root_action_item_->AddChild(
          ChromeMenuAction(
              base::BindRepeating(
                  [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                     actions::ActionInvocationContext context) {
                    if (tabs::TabInterface* tab =
                            bwi->GetActiveTabInterface()) {
                      // A second click closes the overlay it opened.
                      if (auto* controller = glic::SelectionOverlayController::
                              FromTabWebContents(tab->GetContents());
                          controller && controller->IsOverlayShowing()) {
                        controller->Close(glic::SelectionOverlayController::
                                              CloseReason::kToolbarButton);
                        return;
                      }
                      glic::InvokeSelectionOverlay(
                          *tab, selection::EntryPoint::kToolbarButton);
                    }
                  },
                  bwi),
              kActionGlicSmartSelectionToolbar,
              IDS_GLIC_TOOLBAR_ASK_ABOUT_THIS_LABEL,
              IDS_GLIC_TOOLBAR_ASK_ABOUT_THIS_LABEL,
              vector_icons::kCropAutoIcon)
              .SetEnabled(false)
              .SetVisible(false)
              .Build());
    }
  }

  if (base::FeatureList::IsEnabled(features::kIndigo)) {
    root_action_item_->AddChild(
        actions::ActionItem::Builder(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  if (!bwi) {
                    return;
                  }
                  auto* tab = bwi->GetActiveTabInterface();
                  if (!tab) {
                    return;
                  }
                  auto* controller =
                      indigo::IndigoPageActionController::From(tab);
                  if (controller) {
                    auto entry_point = [&]() {
                      auto raw_entry_point =
                          static_cast<page_actions::PageActionEntryPoint>(
                              context.GetProperty(
                                  page_actions::kPageActionEntryPointKey));
                      switch (raw_entry_point) {
                        case page_actions::PageActionEntryPoint::
                            kSuggestionChip:
                          return indigo::EntryPoint::kSuggestionChip;
                        case page_actions::PageActionEntryPoint::
                            kAnchoredMessage:
                          return indigo::EntryPoint::kAnchoredMessage;
                      }
                      NOTREACHED();
                    }();
                    controller->InvokeAction(entry_point);
                  }
                },
                bwi))
            .SetActionId(kActionIndigo)
            .SetTooltipText(l10n_util::GetStringUTF16(
                IDS_INDIGO_ENTRYPOINT_CHIP_TOOLTIP_TEXT))
            .SetImage(ui::ImageModel::FromVectorIcon(
                glic::GlicVectorIconManager::GetVectorIcon(
                    IDR_GLIC_BUTTON_VECTOR_ICON),
                ui::kColorSysOnSurface))
            .SetText(l10n_util::GetStringUTF16(IDS_INDIGO_ENTRYPOINT_CHIP_TEXT))
            .Build());
  }

  if (base::FeatureList::IsEnabled(multistep_filter::kMultistepFilter)) {
    root_action_item_->AddChild(
        actions::ActionItem::Builder()
            .SetActionId(kActionMultistepFilter)
            .SetInvokeActionCallback(base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  tabs::TabInterface* tab = bwi->GetActiveTabInterface();
                  if (!tab) {
                    return;
                  }
                  multistep_filter::FilterUiController* filter_ui_controller =
                      multistep_filter::FilterUiController::From(tab);
                  if (!filter_ui_controller) {
                    // The controller is null in off-the-record (incognito)
                    // sessions.
                    return;
                  }
                  filter_ui_controller->OnActionInvoked();
                },
                bwi))
            .SetImage(ui::ImageModel::FromVectorIcon(
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
                vector_icons::kFastForwardCircleSparkIcon
#else
                features::IsRoundedIconsEnabled()
                    ? vector_icons::kPlayArrowIcon
                    : vector_icons::kPlayArrowChromeRefreshOldIcon
#endif
                ))
            .SetText(
                l10n_util::GetStringUTF16(IDS_MULTISTEP_FILTER_CUE_ACTION_TEXT))
            .Build());
  }

  if (base::FeatureList::IsEnabled(contextual_cueing::kContextualCueingV2)) {
    root_action_item_->AddChild(
        actions::ActionItem::Builder(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  if (!bwi) {
                    return;
                  }
                  auto* tab = bwi->GetActiveTabInterface();
                  if (!tab) {
                    return;
                  }
                  auto* controller =
                      contextual_cueing::ContextualCueingController::From(tab);
                  if (controller) {
                    controller->OnActionInvoked();
                  }
                },
                bwi))
            .SetActionId(kActionAnchoredContextualCue)
            .Build());
  }

  if (base::FeatureList::IsEnabled(
          autofill::features::kAutofillEnableOmniboxAutofill)) {
    root_action_item_->AddChild(
        actions::ActionItem::Builder(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  if (!bwi) {
                    return;
                  }

                  // Close the IPH if the user clicks the "Autofill payment"
                  // chip displayed on the omnibox.
                  if (auto* user_education =
                          BrowserUserEducationInterface::From(bwi)) {
                    user_education->NotifyFeaturePromoFeatureUsed(
                        feature_engagement::
                            kIPHAutofillOmniboxPaymentChipFeature,
                        FeaturePromoFeatureUsedAction::kClosePromoIfPresent);
                  }

                  auto* tab = bwi->GetActiveTabInterface();
                  if (!tab) {
                    return;
                  }

                  // Show the payment method suggestion list after the user
                  // clicks the "Autofill payment" chip displayed on the
                  // omnibox.
                  if (auto* controller =
                          autofill::OmniboxAutofillBubbleController::From(
                              *tab)) {
                    controller->QueueOrShowBubble(/*force_show=*/true);
                  }
                },
                bwi))
            .SetActionId(kActionAutofillPayment)
            .SetImage(ui::ImageModel::FromVectorIcon(
                features::IsRoundedIconsEnabled()
                    ? kCreditCardIcon
                    : kCreditCardChromeRefreshOldIcon))
            .SetText(l10n_util::GetStringUTF16(IDS_AUTOFILL_PAYMENT_TEXT))
            .Build());
  }

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                if (!bwi->GetTabStripModel()->GetActiveTab()->IsSplit()) {
                  chrome::NewSplitTab(
                      bwi, split_tabs::SplitTabLayout::kSideBySide,
                      split_tabs::SplitTabCreatedSource::kKeyboardShortcut);
                }
              },
              bwi))
          .SetActionId(kActionSplitTab)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ManagePasswordsForPage(bwi);
              },
              bwi))
          .SetActionId(kActionManagePasswordsForPage)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::SaveCreditCard(bwi);
              },
              bwi))
          .SetActionId(kActionSaveCreditCardForPage)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::SaveIban(bwi);
              },
              bwi))
          .SetActionId(kActionSaveIbanForPage)
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowPasswordManager(bwi);
              },
              bwi),
          kActionShowPasswordManager, IDS_VIEW_PASSWORDS, IDS_VIEW_PASSWORDS,
          features::IsRoundedIconsEnabled()
              ? vector_icons::kPasswordManagerIcon
              : vector_icons::kPasswordManagerOldIcon)
          .SetEnabled(!profile->IsGuestSession())
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_SHOW_PASSWORD_MANAGER))
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowPaymentMethods(bwi);
              },
              bwi),
          kActionShowPaymentMethods,
          IDS_YOUR_SAVED_INFO_PAYMENTS_SUBMENU_OPTION,
          IDS_YOUR_SAVED_INFO_PAYMENTS_SUBMENU_OPTION,
          features::IsRoundedIconsEnabled() ? kCreditCardIcon
                                            : kCreditCardChromeRefreshOldIcon)
          .SetEnabled(!profile->IsGuestSession())
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_SHOW_PAYMENT_METHODS))
          .Build());

#if BUILDFLAG(IS_CHROMEOS)
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ToggleMultitaskMenu(bwi);
              },
              bwi))
          .SetActionId(kToggleMultitaskMenu)
          .Build());
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                ExecuteVisitDesktopCommand(
                    IDC_VISIT_DESKTOP_OF_LRU_USER_2,
                    BrowserWindow::FromBrowser(bwi)->GetNativeWindow());
              },
              bwi))
          .SetActionId(kActionVisitDesktopOfLruUser2)
          .Build());
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                ExecuteVisitDesktopCommand(
                    IDC_VISIT_DESKTOP_OF_LRU_USER_3,
                    BrowserWindow::FromBrowser(bwi)->GetNativeWindow());
              },
              bwi))
          .SetActionId(kActionVisitDesktopOfLruUser3)
          .Build());
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                ExecuteVisitDesktopCommand(
                    IDC_VISIT_DESKTOP_OF_LRU_USER_4,
                    BrowserWindow::FromBrowser(bwi)->GetNativeWindow());
              },
              bwi))
          .SetActionId(kActionVisitDesktopOfLruUser4)
          .Build());
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                ExecuteVisitDesktopCommand(
                    IDC_VISIT_DESKTOP_OF_LRU_USER_5,
                    BrowserWindow::FromBrowser(bwi)->GetNativeWindow());
              },
              bwi))
          .SetActionId(kActionVisitDesktopOfLruUser5)
          .Build());
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_LINUX)
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](Profile* profile, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                PrefService* prefs = profile->GetPrefs();
                CHECK(
                    !prefs->IsManagedPreference(prefs::kUseCustomChromeFrame));
                prefs->SetBoolean(
                    prefs::kUseCustomChromeFrame,
                    !prefs->GetBoolean(prefs::kUseCustomChromeFrame));
              },
              profile))
          .SetActionId(kUseSystemTitleBar)
          .Build());
#endif  // BUILDFLAG(IS_LINUX)

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::CloseTabSearch(bwi);
              },
              bwi))
          .SetActionId(kActionTabSearchClose)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ToggleTabSearchPin(bwi);
              },
              bwi))
          .SetActionId(kActionTabSearchTogglePin)
          .SetText(l10n_util::GetStringUTF16(IDS_TAB_STRIP_PIN_TAB_SEARCH))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ToggleTabScrollButtonsPin(bwi);
              },
              bwi))
          .SetActionId(kActionTabScrollTogglePin)
          .SetText(
              l10n_util::GetStringUTF16(IDS_TAB_SCROLL_PIN_BUTTONS_SYSTEM_MENU))
          .SetImage(
              ui::ImageModel::FromVectorIcon(kKeepOffIcon, ui::kColorIcon))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ExecuteUIDebugCommand(IDC_DEBUG_TOGGLE_TABLET_MODE,
                                              bwi);
              },
              bwi))
          .SetActionId(kActionDebugToggleTabletMode)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ExecuteUIDebugCommand(IDC_DEBUG_PRINT_VIEW_TREE, bwi);
              },
              bwi))
          .SetActionId(kActionDebugPrintViewTree)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ExecuteUIDebugCommand(IDC_DEBUG_PRINT_VIEW_TREE_DETAILS,
                                              bwi);
              },
              bwi))
          .SetActionId(kActionDebugPrintViewTreeDetails)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ExecuteUIDebugCommand(IDC_DEBUG_PRINT_WINDOW_HIERARCHY,
                                              bwi);
              },
              bwi))
          .SetActionId(kActionDebugPrintWindowHierarchy)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ExecuteUIDebugCommand(IDC_DEBUG_PRINT_LAYER_HIERARCHY,
                                              bwi);
              },
              bwi))
          .SetActionId(kActionDebugPrintLayerHierarchy)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(base::UserMetricsAction("CloseWindowByKey"));
                chrome::CloseWindow(bwi);
              },
              bwi))
          .SetActionId(kActionCloseWindow)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ToggleFullscreenMode(bwi, /*user_initiated=*/true);
              },
              bwi))
          .SetActionId(kActionFullscreen)
          .SetTooltipText(l10n_util::GetStringUTF16(IDS_ACCNAME_FULLSCREEN))
          .SetAccessibleName(l10n_util::GetStringUTF16(IDS_ACCNAME_FULLSCREEN))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_FULLSCREEN))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kFullscreenIcon
                                                : kFullscreenRefreshOldIcon))
          .AddSynonyms(GetSynonymsForAction(IDS_ACTION_SYNONYMS_FULLSCREEN))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) { chrome::Exit(); },
              bwi))
          .SetActionId(kActionExit)
          .SetText(GetCleanTitleText(l10n_util::GetStringUTF16(IDS_EXIT)))
          .SetTooltipText(
              GetCleanTooltipText(l10n_util::GetStringUTF16(IDS_EXIT)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kExitToAppIcon
                                                : kExitMenuOldIcon,
              ui::kColorIcon))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_EXIT))
          .AddSynonyms(GetSynonymsForAction(IDS_ACTION_SYNONYMS_EXIT))
          .Build());

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                bwi->GetWindow()->Restore();
              },
              bwi))
          .SetActionId(kRestoreWindow)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                bwi->GetWindow()->Minimize();
              },
              bwi))
          .SetActionId(kActionMinimizeWindow)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                bwi->GetWindow()->Maximize();
              },
              bwi))
          .SetActionId(kActionMaximizeWindow)
          .Build());
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_WIN)
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::OpenMoveWindow(bwi);
              },
              bwi))
          .SetActionId(kActionMoveWindow)
          .SetText(l10n_util::GetStringUTF16(IDS_MOVE_WINDOW_MENU_WIN))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::OpenSizeWindow(bwi);
              },
              bwi))
          .SetActionId(kActionSizeWindow)
          .SetText(l10n_util::GetStringUTF16(IDS_SIZE_WINDOW_MENU_WIN))
          .Build());
#endif  // BUILDFLAG(IS_WIN)

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::PromptToNameWindow(bwi);
              },
              bwi))
          .SetActionId(kActionNameWindow)
          .SetText(
              GetCleanTitleText(l10n_util::GetStringUTF16(IDS_NAME_WINDOW)))
          .SetTooltipText(
              GetCleanTooltipText(l10n_util::GetStringUTF16(IDS_NAME_WINDOW)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kWebAssetIcon
                                                : kNameWindowOldIcon))
          .AddSynonyms(GetSynonymsForAction(IDS_ACTION_SYNONYMS_NAME_WINDOW))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(
                    base::UserMetricsAction("OpenActiveTabInPwaWindow"));
                web_app::ReparentWebAppForActiveTab(bwi);
              },
              bwi))
          .SetActionId(kActionOpenInPwaWindow)
          .Build());

#if BUILDFLAG(IS_MAC)
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ToggleAlwaysShowToolbarInFullscreen(bwi);
              },
              bwi))
          .SetActionId(kActionToggleFullscreenToolbar)
          .Build());
#endif  // BUILDFLAG(IS_MAC)

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::MuteSite(bwi);
              },
              bwi))
          .SetActionId(kActionWindowMuteSite)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(base::UserMetricsAction("CloseTabByKey"));
                chrome::CloseTab(bwi);
              },
              bwi))
          .SetActionId(kActionCloseTab)
          .SetText(GetCleanTitleText(
              l10n_util::GetStringUTF16(IDS_TAB_CXMENU_CLOSETAB)))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(
                    base::UserMetricsAction("Accel_SelectNextTab"));
                chrome::SelectNextTab(bwi);
              },
              bwi))
          .SetActionId(kActionSelectNextTab)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(
                    base::UserMetricsAction("Accel_SelectPreviousTab"));
                chrome::SelectPreviousTab(bwi);
              },
              bwi))
          .SetActionId(kActionSelectPreviousTab)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                if (chrome::IsCtrlTabMruEnabled(bwi)) {
                  base::RecordAction(
                      base::UserMetricsAction("Accel_CycleToNextTab"));
                  chrome::CycleToMruTab(bwi);
                } else {
                  base::RecordAction(
                      base::UserMetricsAction("Accel_SelectNextTab"));
                  chrome::SelectNextTab(bwi);
                }
              },
              bwi))
          .SetActionId(kActionCycleToNextTab)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                if (chrome::IsCtrlTabMruEnabled(bwi)) {
                  base::RecordAction(
                      base::UserMetricsAction("Accel_CycleToPrevTab"));
                  chrome::CycleToMruTab(bwi);
                } else {
                  base::RecordAction(
                      base::UserMetricsAction("Accel_SelectPreviousTab"));
                  chrome::SelectPreviousTab(bwi);
                }
              },
              bwi))
          .SetActionId(kActionCycleToPrevTab)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(
                    base::UserMetricsAction("Accel_SelectNumberedTab"));
                chrome::SelectNumberedTab(bwi, 0);
              },
              bwi))
          .SetActionId(kActionSelectTab0)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(
                    base::UserMetricsAction("Accel_SelectNumberedTab"));
                chrome::SelectNumberedTab(bwi, 1);
              },
              bwi))
          .SetActionId(kActionSelectTab1)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(
                    base::UserMetricsAction("Accel_SelectNumberedTab"));
                chrome::SelectNumberedTab(bwi, 2);
              },
              bwi))
          .SetActionId(kActionSelectTab2)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(
                    base::UserMetricsAction("Accel_SelectNumberedTab"));
                chrome::SelectNumberedTab(bwi, 3);
              },
              bwi))
          .SetActionId(kActionSelectTab3)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(
                    base::UserMetricsAction("Accel_SelectNumberedTab"));
                chrome::SelectNumberedTab(bwi, 4);
              },
              bwi))
          .SetActionId(kActionSelectTab4)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(
                    base::UserMetricsAction("Accel_SelectNumberedTab"));
                chrome::SelectNumberedTab(bwi, 5);
              },
              bwi))
          .SetActionId(kActionSelectTab5)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(
                    base::UserMetricsAction("Accel_SelectNumberedTab"));
                chrome::SelectNumberedTab(bwi, 6);
              },
              bwi))
          .SetActionId(kActionSelectTab6)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(
                    base::UserMetricsAction("Accel_SelectNumberedTab"));
                chrome::SelectNumberedTab(bwi, 7);
              },
              bwi))
          .SetActionId(kActionSelectTab7)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(
                    base::UserMetricsAction("Accel_SelectNumberedTab"));
                chrome::SelectLastTab(bwi);
              },
              bwi))
          .SetActionId(kActionSelectLastTab)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::DuplicateTab(bwi);
              },
              bwi))
          .SetActionId(kActionDuplicateTab)
          .SetText(GetCleanTitleText(
              l10n_util::GetStringUTF16(IDS_TAB_CXMENU_DUPLICATE)))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::RestoreTab(bwi);
              },
              bwi))
          .SetActionId(kActionRestoreTab)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ConvertPopupToTabbedBrowser(bwi);
              },
              bwi))
          .SetActionId(kActionShowAsTab)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::MoveTabNext(bwi);
              },
              bwi))
          .SetActionId(kActionMoveTabNext)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::MoveTabPrevious(bwi);
              },
              bwi))
          .SetActionId(kActionMoveTabPrevious)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                std::optional<ui::ScopedTime> scoped_event_time;
                if (const base::TimeTicks event_time =
                        GetInvocationEventTime(context);
                    !event_time.is_null()) {
                  scoped_event_time.emplace(ui::kInputEventTime, event_time);
                }
                chrome::MoveActiveTabToNewWindow(bwi);
              },
              bwi))
          .SetActionId(kActionMoveTabToNewWindow)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::BookmarkAllTabs(bwi);
              },
              bwi))
          .SetActionId(kActionBookmarkAllTabs)
          .SetText(GetCleanTitleText(
              l10n_util::GetStringUTF16(IDS_BOOKMARK_ALL_TABS)))
          .SetTooltipText(GetCleanTooltipText(
              l10n_util::GetStringUTF16(IDS_BOOKMARK_ALL_TABS)))
          .SetImage(
              ui::ImageModel::FromVectorIcon(kHotelClassIcon, ui::kColorIcon))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_BOOKMARK_ALL_TABS))
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_BOOKMARK_ALL_TABS))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::PinTab(bwi);
              },
              bwi))
          .SetActionId(kActionWindowPinTab)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::GroupTab(bwi);
              },
              bwi))
          .SetActionId(kActionWindowGroupTab)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::CloseTabsToRight(bwi);
              },
              bwi))
          .SetActionId(kActionWindowCloseTabsToRight)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::CloseOtherTabs(bwi);
              },
              bwi))
          .SetActionId(kActionWindowCloseOtherTabs)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::NewTabToRight(bwi);
              },
              bwi))
          .SetActionId(kActionNewTabToRight)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::AddNewTabToGroup(bwi);
                base::UmaHistogramEnumeration(
                    "TabGroups.Shortcuts",
                    chrome::TabGroupShortcut::kAddNewTabToGroup);
              },
              bwi))
          .SetActionId(kActionAddNewTabToGroup)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::CreateNewTabGroup(bwi);
                base::UmaHistogramEnumeration(
                    "TabGroups.Shortcuts",
                    chrome::TabGroupShortcut::kCreateNewTabGroup);
              },
              bwi))
          .SetActionId(kActionCreateNewTabGroup)
          .SetText(l10n_util::GetStringUTF16(IDS_CREATE_NEW_TAB_GROUP))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kLibraryAddIcon
                                                : kCreateNewTabGroupOldIcon))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_CREATE_NEW_TAB_GROUP))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                if (base::i18n::IsRTL()) {
                  chrome::FocusPreviousTabGroup(bwi);
                } else {
                  chrome::FocusNextTabGroup(bwi);
                }
                base::UmaHistogramEnumeration(
                    "TabGroups.Shortcuts",
                    chrome::TabGroupShortcut::kFocusNextTabGroup);
              },
              bwi))
          .SetActionId(kActionFocusNextTabGroup)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                if (base::i18n::IsRTL()) {
                  chrome::FocusNextTabGroup(bwi);
                } else {
                  chrome::FocusPreviousTabGroup(bwi);
                }
                base::UmaHistogramEnumeration(
                    "TabGroups.Shortcuts",
                    chrome::TabGroupShortcut::kFocusPrevTabGroup);
              },
              bwi))
          .SetActionId(kActionFocusPrevTabGroup)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::CloseTabGroup(bwi);
                base::UmaHistogramEnumeration(
                    "TabGroups.Shortcuts",
                    chrome::TabGroupShortcut::kCloseTabGroup);
              },
              bwi))
          .SetActionId(kActionCloseTabGroup)
          .SetText(GetCleanTitleText(l10n_util::GetStringUTF16(
              IDS_TAB_GROUP_HEADER_CXMENU_CLOSE_GROUP)))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::GroupAllUngroupedTabs(bwi);
                base::RecordAction(
                    base::UserMetricsAction("TabGroups_GroupAllUngroupedTabs"));
              },
              bwi))
          .SetActionId(kActionGroupUngroupedTabs)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::AddNewTabToRecentGroup(bwi);
              },
              bwi))
          .SetActionId(kActionAddNewTabRecentGroup)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::PinKeyboardFocusedTab(bwi);
              },
              bwi))
          .SetActionId(kActionPinTargetTab)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::GroupKeyboardFocusedTab(bwi);
              },
              bwi))
          .SetActionId(kActionGroupTargetTab)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::DuplicateKeyboardFocusedTab(bwi);
              },
              bwi))
          .SetActionId(kActionDuplicateTargetTab)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ToggleRequestTabletSite(bwi);
              },
              bwi))
          .SetActionId(kActionToggleRequestTabletSite)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::MoveCurrentTabToReadLater(bwi);
              },
              bwi))
          .SetActionId(kActionReadingListMenuAddTab)
          .SetText(l10n_util::GetStringUTF16(IDS_READING_LIST_MENU_ADD_TAB))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kListAltAddIcon
                                                : kReadLaterAddOldIcon,
              ui::kColorIcon))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowHistorySubPage(bwi,
                                           chrome::kChromeUIHistorySyncedTabs);
              },
              bwi))
          .SetActionId(kActionRecentTabsSeeDeviceTabs)
          .Build());

  if (base::FeatureList::IsEnabled(syncer::kCrossDeviceTabsInAppMenu)) {
    root_action_item_->AddChild(
        ChromeMenuAction(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  remote_tabs_menu_util::
                      EnableHistorySyncFromOtherDeviceTabsMenu(
                          bwi->GetProfile());
                },
                bwi),
            kActionOtherDeviceTabsSyncHistory,
            IDS_OTHER_DEVICE_TABS_SYNC_HISTORY,
            IDS_OTHER_DEVICE_TABS_SYNC_HISTORY,
            features::IsRoundedIconsEnabled() ? vector_icons::kSyncIcon
                                              : kSyncRefreshOldIcon,
            /*is_pinnable=*/false)
            .Build());
  }

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(
                    base::UserMetricsAction("Accel_Focus_Toolbar"));
                chrome::FocusToolbar(bwi);
              },
              bwi))
          .SetActionId(kActionFocusToolbar)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                if (!BrowserWindow::FromBrowser(bwi)->IsLocationBarVisible()) {
                  return;
                }
                chrome::FocusLocationBar(bwi);
              },
              bwi))
          .SetActionId(kActionFocusLocation)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(
                    base::UserMetricsAction("Accel_Focus_Search"));
                chrome::FocusSearch(bwi);
              },
              bwi))
          .SetActionId(kActionFocusSearch)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::FocusAppMenu(bwi);
              },
              bwi))
          .SetActionId(kActionFocusMenuBar)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::FocusNextPane(bwi);
              },
              bwi))
          .SetActionId(kActionFocusNextPane)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::FocusPreviousPane(bwi);
              },
              bwi))
          .SetActionId(kActionFocusPreviousPane)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(
                    base::UserMetricsAction("Accel_Focus_Bookmarks"));
                chrome::FocusBookmarksToolbar(bwi);
              },
              bwi))
          .SetActionId(kActionFocusBookmarks)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::FocusInactivePopupForAccessibility(bwi);
              },
              bwi))
          .SetActionId(kActionFocusInactivePopupForAccessibility)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::FocusWebContentsPane(bwi);
              },
              bwi))
          .SetActionId(kActionFocusWebContentsPane)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::Zoom(bwi, content::PAGE_ZOOM_IN);
              },
              bwi))
          .SetActionId(kActionZoomPlus)
          .SetTooltipText(l10n_util::GetStringUTF16(IDS_ACCNAME_ZOOM_PLUS2))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_ZOOM_PLUS))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kAddIcon
                                                : kZoomPlusMenuRefreshOldIcon))
          .AddSynonyms(GetSynonymsForAction(IDS_ACTION_SYNONYMS_ZOOM_PLUS))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::Zoom(bwi, content::PAGE_ZOOM_OUT);
              },
              bwi))
          .SetActionId(kActionZoomMinus)
          .SetTooltipText(l10n_util::GetStringUTF16(IDS_ACCNAME_ZOOM_MINUS2))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_ZOOM_MINUS))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kRemoveIcon
                                                : kZoomMinusMenuRefreshOldIcon))
          .AddSynonyms(GetSynonymsForAction(IDS_ACTION_SYNONYMS_ZOOM_MINUS))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::Zoom(bwi, content::PAGE_ZOOM_RESET);
              },
              bwi))
          .SetActionId(kActionZoomNormal)
          .SetText(l10n_util::GetStringUTF16(IDS_ZOOM_NORMAL))
          .SetTooltipText(l10n_util::GetStringUTF16(IDS_TOOLTIP_ZOOM))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kZoomInIcon : kZoomInOldIcon))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                tabs::TabInterface* const active_tab =
                    bwi->GetActiveTabInterface();
                if (!active_tab) {
                  return;
                }
                content::WebContents* const web_contents =
                    active_tab->GetContents();
                if (!web_contents) {
                  return;
                }
                if (lens::features::IsLensOverlayEnabled()) {
                  LensSearchController* const controller =
                      LensSearchController::FromTabWebContents(web_contents);
                  if (controller) {
                    controller->OpenLensOverlay(
                        lens::LensOverlayInvocationSource::
                            kContentAreaContextMenuPage,
                        /*should_show_csb=*/!contextual_tasks::
                            AreContextualTasksUpdatedEntryPointsEnabled(
                                bwi ? bwi->GetProfile() : nullptr));
                    return;
                  }
                }
                chrome::ExecLensRegionSearch(bwi);
              },
              bwi))
          .SetActionId(kActionContentContextLensRegionSearch)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ExecAskGoogleAboutThisPage(
                    bwi,
                    lens::LensOverlayInvocationSource::
                        kContentAreaContextMenuPageAskGoogle,
                    omnibox::ChromeAimEntryPoint::
                        DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE);
              },
              bwi))
          .SetActionId(kActionContentContextAskGoogleAboutThisPage)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                tabs::TabInterface* const active_tab =
                    bwi->GetActiveTabInterface();
                if (!active_tab) {
                  return;
                }
                content::WebContents* const web_contents =
                    active_tab->GetContents();
                if (!web_contents) {
                  return;
                }
                if (!DevToolsWindow::AllowDevToolsFor(bwi->GetProfile(),
                                                      web_contents)) {
#if !BUILDFLAG(IS_ANDROID)
                  DevToolsPolicyDialog::Show(
                      web_contents, DevToolsWindow::GetBlockReasonFor(
                                        bwi->GetProfile(), web_contents));
#endif  // !BUILDFLAG(IS_ANDROID)
                } else {
                  web_contents->GetPrimaryMainFrame()->ViewSource();
                }
              },
              bwi))
          .SetActionId(kActionViewSource)
          .SetText(
              GetCleanTitleText(l10n_util::GetStringUTF16(IDS_VIEW_SOURCE)))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::SavePage(bwi);
              },
              bwi))
          .SetActionId(kActionSavePage)
          .SetText(GetCleanTitleText(l10n_util::GetStringUTF16(IDS_SAVE_PAGE)))
          .SetTooltipText(
              GetCleanTooltipText(l10n_util::GetStringUTF16(IDS_SAVE_PAGE)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? kFileSaveIcon
                  : kFileSaveChromeRefreshOldIcon))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_SAVE_PAGE))
          .AddSynonyms(GetSynonymsForAction(IDS_ACTION_SYNONYMS_SAVE_PAGE))
          .Build());

#if BUILDFLAG(ENABLE_PRINTING)
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(
                    base::UserMetricsAction("Accel_Advanced_Print"));
                chrome::BasicPrint(bwi);
              },
              bwi))
          .SetActionId(kActionBasicPrint)
          .Build());
#endif  // BUILDFLAG(ENABLE_PRINTING)

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::MuteSiteForKeyboardFocusedTab(bwi);
              },
              bwi))
          .SetActionId(kActionMuteTargetSite)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::FindNext(bwi);
              },
              bwi))
          .SetActionId(kActionFindNext)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::FindPrevious(bwi);
              },
              bwi))
          .SetActionId(kActionFindPrevious)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                if (chrome::CanCloseFind(bwi)) {
                  chrome::CloseFind(bwi);
                } else {
                  chrome::Stop(bwi);
                }
              },
              bwi))
          .SetActionId(kActionCloseFindOrStop)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(base::UserMetricsAction("CreateShortcut"));
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
                chrome::CreateDesktopShortcutForActiveWebContents(bwi);
#else
                web_app::CreateWebAppFromCurrentWebContents(
                    bwi, web_app::WebAppInstallFlow::kCreateShortcut);
#endif
              },
              bwi))
          .SetActionId(kActionCreateShortcut)
          .SetText(GetCleanTitleText(
              l10n_util::GetStringUTF16(IDS_ADD_TO_OS_LAUNCH_SURFACE)))
          .SetTooltipText(GetCleanTooltipText(
              l10n_util::GetStringUTF16(IDS_ADD_TO_OS_LAUNCH_SURFACE)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? kDriveShortcutIcon
                  : kDriveShortcutChromeRefreshOldIcon))
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_CREATE_SHORTCUT))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ToggleDevToolsWindow(
                    bwi, DevToolsToggleAction::ShowConsolePanel(),
                    DevToolsOpenedByAction::kConsoleShortcut);
              },
              bwi))
          .SetActionId(kActionDevToolsConsole)
          .SetText(GetCleanTitleText(
              l10n_util::GetStringUTF16(IDS_DEV_TOOLS_CONSOLE)))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ToggleDevToolsWindow(
                    bwi, DevToolsToggleAction::Toggle(),
                    DevToolsOpenedByAction::kToggleShortcut);
              },
              bwi))
          .SetActionId(kActionDevToolsToggle)
          .SetText(GetCleanTitleText(l10n_util::GetStringUTF16(IDS_DEV_TOOLS)))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ToggleShowSearchTools(bwi);
              },
              bwi))
          .SetActionId(kActionShowSearchTools)
          .Build());

#if !BUILDFLAG(IS_CHROMEOS)
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                ShowSyncPassphraseDialogAndDecryptData(*bwi);
              },
              bwi))
          .SetActionId(kActionShowSyncPassphraseDialog)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* browser, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                webauthn::PasskeyUnlockManager::
                    OpenTabWithPasskeyUnlockChallenge(
                        browser,
                        trusted_vault::TrustedVaultUserActionTriggerForUMA::
                            kPasskeyUnlockAppMenu);
              },
              bwi))
          .SetActionId(kActionShowPasskeyUnlock)
          .Build());
#endif  // !BUILDFLAG(IS_CHROMEOS)

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                MaybeLogSafetyHubNotificationClicked(bwi, context);
                chrome::ShowPasswordCheck(bwi);
              },
              bwi))
          .SetActionId(kActionSafetyHubShowPasswordCheckup)
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kSecurityIcon
                                                : kSecurityOldIcon,
              ui::kColorMenuIconOnEmphasizedBackground))
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowContactInfo(bwi);
              },
              bwi),
          kActionShowContactInfo,
          IDS_YOUR_SAVED_INFO_CONTACT_INFO_SUBMENU_OPTION,
          IDS_YOUR_SAVED_INFO_CONTACT_INFO_SUBMENU_OPTION,
          features::IsRoundedIconsEnabled()
              ? vector_icons::kLocationOnIcon
              : vector_icons::kLocationOnChromeRefreshOldIcon,
          /*is_pinnable=*/false)
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_SHOW_CONTACT_INFO))
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowIdentityDocs(bwi);
              },
              bwi),
          kActionShowIdentityDocs, IDS_IDENTITY_DOCS_SUBMENU_OPTION,
          IDS_IDENTITY_DOCS_SUBMENU_OPTION,
          features::IsRoundedIconsEnabled() ? vector_icons::kIdCardIcon
                                            : vector_icons::kIdCardOldIcon,
          /*is_pinnable=*/false)
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowTravel(bwi);
              },
              bwi),
          kActionShowTravel, IDS_TRAVEL_SUBMENU_OPTION,
          IDS_TRAVEL_SUBMENU_OPTION,
          features::IsRoundedIconsEnabled() ? vector_icons::kTripIcon
                                            : vector_icons::kTripOldIcon,
          /*is_pinnable=*/false)
          .Build());

  if (base::FeatureList::IsEnabled(
          autofill::features::kAutofillEnableOffersAndLoyaltyCardsSettings)) {
    root_action_item_->AddChild(
        ChromeMenuAction(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  chrome::ShowOffersAndLoyaltyCards(bwi);
                },
                bwi),
            kActionShowOffersAndLoyaltyCards,
            IDS_DEALS_AND_REWARDS_SUBMENU_OPTION,
            IDS_DEALS_AND_REWARDS_SUBMENU_OPTION, vector_icons::kSellIcon,
            /*is_pinnable=*/false)
            .Build());
  }

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ToggleCaretBrowsing(bwi);
              },
              bwi))
          .SetActionId(kActionCaretBrowsingToggle)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowSettings(bwi);
              },
              bwi))
          .SetActionId(kActionOptions)
          .SetText(GetCleanTitleText(l10n_util::GetStringUTF16(IDS_SETTINGS)))
          .SetTooltipText(
              GetCleanTooltipText(l10n_util::GetStringUTF16(IDS_SETTINGS)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kSettingsIcon
                                                : kSettingsMenuOldIcon,
              ui::kColorIcon))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_OPTIONS))
          .AddSynonyms(GetSynonymsForAction(IDS_ACTION_SYNONYMS_OPTIONS))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowImportDialog(bwi);
              },
              bwi))
          .SetActionId(kActionImportSettings)
          .SetText(l10n_util::GetStringUTF16(IDS_IMPORT_SETTINGS_MENU_LABEL))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kMenuBookIcon
                                                : kMenuBookChromeRefreshOldIcon,
              ui::kColorIcon))
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_IMPORT_SETTINGS))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowSearchEngineSettings(bwi);
              },
              bwi))
          .SetActionId(kActionEditSearchEngines)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                NavigateToManagePasswordsPage(
                    bwi,
                    password_manager::ManagePasswordsReferrer::kChromeMenuItem);
              },
              bwi))
          .SetActionId(kActionViewPasswords)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowEnterpriseManagementPageInTabbedBrowser(bwi);
              },
              bwi))
          .SetActionId(kActionShowManagementPage)
          .Build());

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  const gfx::VectorIcon& manage_account_icon =
      vector_icons::kGoogleGLogoMonochromeIcon;
#else
  const gfx::VectorIcon& manage_account_icon =
      features::IsRoundedIconsEnabled() ? kManageAccountsIcon
                                        : kAccountManageChromeRefreshOldIcon;
#endif

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                Profile* profile = bwi->GetProfile();
                signin::IdentityManager* identity_manager =
                    IdentityManagerFactory::GetForProfileIfExists(profile);
                if (identity_manager && identity_manager->HasPrimaryAccount(
                                            signin::ConsentLevel::kSignin)) {
                  std::string email =
                      identity_manager
                          ->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
                          .email;
                  GURL google_account = net::AppendQueryParameter(
                      GURL(chrome::kGoogleAccountURL), "utm_source",
                      "chrome-profile-chooser");
                  GURL url(chrome::kGoogleAccountChooserURL);
                  url = net::AppendQueryParameter(url, "Email", email);
                  url = net::AppendQueryParameter(url, "continue",
                                                  google_account.spec());
                  ::ShowSingletonTab(bwi, url);
                }
              },
              bwi),
          kActionManageGoogleAccount, IDS_MANAGE_GOOGLE_ACCOUNT,
          IDS_MANAGE_GOOGLE_ACCOUNT, manage_account_icon,
          /*is_pinnable=*/false)
          .SetVisible(HasUnconstentedProfile(profile) &&
                      !IsSyncPaused(profile) &&
                      !profile->IsPrimaryOTRProfileWithRegularParent() &&
                      !profile->IsEnterpriseIsolatedModeProfile())
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_MANAGE_GOOGLE_ACCOUNT))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowSettingsSubPage(bwi, chrome::kSyncSetupSubPage);
              },
              bwi))
          .SetActionId(kActionShowSyncSettings)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                Profile* profile = bwi->GetProfile();
                signin::IdentityManager* identity_manager =
                    IdentityManagerFactory::GetForProfileIfExists(profile);
                CoreAccountInfo account;
                if (identity_manager) {
                  account = identity_manager->GetPrimaryAccountInfo(
                      signin::ConsentLevel::kSignin);
                }
                signin_ui_util::EnableHistorySyncFromSingleAccountPromo(
                    profile, account, signin_metrics::AccessPoint::kMenu);
              },
              bwi))
          .SetActionId(kActionTurnOnSync)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                Profile* profile = bwi->GetProfile();
                signin::IdentityManager* identity_manager =
                    IdentityManagerFactory::GetForProfileIfExists(profile);
                CoreAccountInfo account;
                if (identity_manager) {
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
                  if (!identity_manager->HasPrimaryAccount(
                          signin::ConsentLevel::kSignin)) {
                    AccountInfo account_for_promos =
                        signin::GetSingleAccountForPromos(
                            identity_manager,
                            AccountPreviewDataServiceFactory::GetForProfile(
                                profile),
                            g_browser_process->local_state());
                    if (!account_for_promos.IsEmpty()) {
                      SigninViewController::From(bwi)->ShowChromeSigninBubble(
                          account_for_promos,
                          signin_metrics::AccessPoint::kMenu);
                      return;
                    }
                  }
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
                  account = identity_manager->GetPrimaryAccountInfo(
                      signin::ConsentLevel::kSignin);
                }
                signin_ui_util::SignInFromSingleAccountPromo(
                    profile, account, signin_metrics::AccessPoint::kMenu);
              },
              bwi))
          .SetActionId(kActionShowSignin)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                Profile* profile = bwi->GetProfile();
                signin_ui_util::ShowReauthForPrimaryAccountWithAuthError(
                    profile, signin_metrics::AccessPoint::kMenu);
              },
              bwi))
          .SetActionId(kActionShowSigninWhenPaused)
          .Build());

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::startup::default_prompt::UpdatePrefsForDismissedPrompt(
                    bwi->GetProfile());
                DefaultBrowserPromptManager::GetInstance()->CloseAllPrompts(
                    DefaultBrowserPromptManager::CloseReason::kAccept);
                default_browser::DefaultBrowserController(
                    CHECK_DEREF(default_browser::DefaultBrowserManager::From(
                        g_browser_process)),
                    default_browser::DefaultBrowserSetterType::
                        kShellIntegration,
                    default_browser::DefaultBrowserEntrypointType::kAppMenu)
                    .OnAccepted(base::DoNothing());
              },
              bwi))
          .SetActionId(kActionSetBrowserAsDefault)
          .SetText(
              l10n_util::GetStringUTF16(IDS_SET_BROWSER_AS_DEFAULT_MENU_ITEM))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? omnibox::kChromeProductIcon
                  : omnibox::kProductChromeRefreshOldIcon,
              ui::kColorMenuIconOnEmphasizedBackground))
          .SetProperty(views::kElementIdentifierKey,
                       AppMenuModel::kSetBrowserAsDefaultMenuItem)
          .SetVisible(
              DefaultBrowserPromptManager::GetInstance()->ShouldShowAppMenuItem(
                  profile))
          .Build());
#endif

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ToggleShowFullURLs(bwi);
              },
              bwi))
          .SetActionId(kActionShowFullUrls)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ToggleShowGoogleLensShortcut(bwi);
              },
              bwi))
          .SetActionId(kActionShowGoogleLensShortcut)
          .Build());

  const gfx::VectorIcon& lens_icon =
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
      vector_icons::kGoogleLensMonochromeLogoIcon;
#else
      features::IsRoundedIconsEnabled()
          ? vector_icons::kSearchIcon
          : vector_icons::kSearchChromeRefreshOldIcon;
#endif
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                if (!bwi) {
                  return;
                }
                chrome::ExecLensOverlay(bwi);
              },
              bwi))
          .SetActionId(kActionShowLensOverlayFromAppMenu)
          .SetText(l10n_util::GetStringUTF16(
              lens::GetLensOverlayEntrypointLabelAltIds()))
          .SetTooltipText(l10n_util::GetStringUTF16(
              lens::GetLensOverlayEntrypointLabelAltIds()))
          .SetImage(ui::ImageModel::FromVectorIcon(lens_icon, ui::kColorIcon))
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_SHOW_LENS_OVERLAY))
          .Build());

  const gfx::VectorIcon& ask_google_icon = features::IsRoundedIconsEnabled()
                                               ? omnibox::kSearchSparkIcon
                                               : omnibox::kSearchSparkOldIcon;
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                if (!bwi) {
                  return;
                }
                chrome::ExecAskGoogleAboutThisPage(
                    bwi, lens::LensOverlayInvocationSource::kAppMenuAskGoogle,
                    omnibox::ChromeAimEntryPoint::
                        DESKTOP_CHROME_APP_MENU_ASK_GOOGLE);
              },
              bwi))
          .SetActionId(kActionAskGoogleAboutThisPageFromAppMenu)
          .SetText(l10n_util::GetStringUTF16(IDS_ASK_GOOGLE_ABOUT_THIS_PAGE))
          .SetTooltipText(
              l10n_util::GetStringUTF16(IDS_ASK_GOOGLE_ABOUT_THIS_PAGE))
          .SetImage(
              ui::ImageModel::FromVectorIcon(ask_google_icon, ui::kColorIcon))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ToggleShowAiModeOmniboxButton(bwi);
              },
              bwi))
          .SetActionId(kActionShowAiModeOmniboxButton)
          .Build());

#if !BUILDFLAG(IS_CHROMEOS)
  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowEditProfile(bwi);
              },
              bwi),
          kActionCustomizeChrome, IDS_CUSTOMIZE_CHROME, IDS_CUSTOMIZE_CHROME,
          features::IsRoundedIconsEnabled() ? kEditIcon
                                            : kEditChromeRefreshOldIcon,
          /*is_pinnable=*/false)
          .SetVisible(!profile->IsPrimaryOTRProfileWithRegularParent() &&
                      !profile->IsGuestSession())
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_CUSTOMIZE_CHROME))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                Profile* profile = bwi->GetProfile();
                if (profile->IsPrimaryOTRProfileWithRegularParent()) {
                  chrome::CloseAllBrowsersWithIncognitoProfile(profile);
                } else {
                  profiles::CloseProfileWindows(profile);
                }
              },
              bwi))
          .SetActionId(kActionCloseProfile)
          .SetText(l10n_util::GetPluralStringFUTF16(IDS_CLOSE_PROFILE,
                                                    CountBrowsersFor(profile)))
          .SetTooltipText(l10n_util::GetPluralStringFUTF16(
              IDS_CLOSE_PROFILE, CountBrowsersFor(profile)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? vector_icons::kCloseIcon
                                                : kCloseChromeRefreshOldIcon,
              ui::kColorIcon))
          .AddSynonyms(GetSynonymsForAction(IDS_ACTION_SYNONYMS_CLOSE_PROFILE))
          .Build());
#endif

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ToggleBookmarkBar(bwi);
              },
              bwi))
          .SetActionId(kActionShowBookmarkBar)
          .SetText(l10n_util::GetStringUTF16(IDS_SHOW_BOOKMARK_BAR))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kToolbarIcon
                                                : kToolbarChromeRefreshOldIcon,
              ui::kColorIcon))
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_SHOW_BOOKMARK_BAR))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(base::UserMetricsAction(
                    "WrenchMenu_Bookmarks_AlwaysShowBookmarkBar"));
                chrome::SetBookmarkBarVisibilityState(
                    bwi, bookmarks::BookmarkBarVisibilityState::kAlwaysShow);
              },
              bwi))
          .SetActionId(kActionBookmarkBarSubmenuAlwaysShow)
          .SetText(
              l10n_util::GetStringUTF16(IDS_BOOKMARK_BAR_SUBMENU_ALWAYS_SHOW))
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_SHOW_BOOKMARK_BAR))
          .Build());
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(base::UserMetricsAction(
                    "WrenchMenu_Bookmarks_AlwaysHideBookmarkBar"));
                chrome::SetBookmarkBarVisibilityState(
                    bwi, bookmarks::BookmarkBarVisibilityState::kAlwaysHide);
              },
              bwi))
          .SetActionId(kActionBookmarkBarSubmenuAlwaysHide)
          .SetText(
              l10n_util::GetStringUTF16(IDS_BOOKMARK_BAR_SUBMENU_ALWAYS_HIDE))
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_SHOW_BOOKMARK_BAR))
          .Build());
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(base::UserMetricsAction(
                    "WrenchMenu_Bookmarks_OnlyShowBookmarkBarOnNtp"));
                chrome::SetBookmarkBarVisibilityState(
                    bwi, bookmarks::BookmarkBarVisibilityState::kOnlyShowOnNtp);
              },
              bwi))
          .SetActionId(kActionBookmarkBarSubmenuOnlyOnNtp)
          .SetText(
              l10n_util::GetStringUTF16(IDS_BOOKMARK_BAR_SUBMENU_ONLY_ON_NTP))
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_SHOW_BOOKMARK_BAR))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowBookmarkManager(bwi);
              },
              bwi))
          .SetActionId(kActionShowBookmarkManager)
          .SetText(l10n_util::GetStringUTF16(
              features::IsMenuSimplificationEnabled() ? IDS_BOOKMARK_MANAGER_V2
                                                      : IDS_BOOKMARK_MANAGER))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kBookmarkManagerIcon
                                                : kBookmarksManagerOldIcon,
              ui::kColorIcon))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_SHOW_BOOKMARK_MANAGER))
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_SHOW_BOOKMARK_MANAGER))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowAboutChrome(bwi);
              },
              bwi))
          .SetActionId(kActionAbout)
          .SetText(GetCleanTitleText(l10n_util::GetStringUTF16(IDS_ABOUT)))
          .SetTooltipText(
              GetCleanTooltipText(l10n_util::GetStringUTF16(IDS_ABOUT)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? vector_icons::kInfoIcon
                  : vector_icons::kInfoRefreshOldIcon))
          .AddSynonyms(GetSynonymsForAction(IDS_ACTION_SYNONYMS_ABOUT))
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::OpenInChrome(bwi);
              },
              bwi),
          kActionOpenInChrome, IDS_OPEN_IN_CHROME, IDS_OPEN_IN_CHROME,
          features::IsRoundedIconsEnabled() ? kChromeProductIcon
                                            : kBrowserLogoOldIcon,
          /*is_pinnable=*/false)
          .Build());

  auto* app_controller = web_app::AppBrowserController::From(bwi);
  const std::u16string uninstall_text =
      app_controller
          ? l10n_util::GetStringFUTF16(IDS_UNINSTALL_FROM_OS_LAUNCH_SURFACE,
                                       ui::EscapeMenuLabelAmpersands(
                                           app_controller->GetAppShortName()))
          : std::u16string();
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                auto* controller = web_app::AppBrowserController::From(bwi);
                if (controller) {
                  controller->Uninstall(
                      webapps::WebappUninstallSource::kAppMenu);
                }
              },
              bwi))
          .SetActionId(kActionUninstallWebApp)
          .SetText(GetCleanTitleText(uninstall_text))
          .SetTooltipText(GetCleanTooltipText(uninstall_text))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kDeleteIcon
                                                : kTrashCanRefreshOldIcon,
              ui::kColorIcon))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                auto* controller = web_app::AppBrowserController::From(bwi);
                if (controller) {
                  controller->TriggerAppUpdateOrMigrationDialog(
                      base::TimeTicks::Now());
                }
              },
              bwi))
          .SetActionId(kActionWebAppUpgradeDialog)
          .SetText(GetCleanTitleText(
              l10n_util::GetStringUTF16(IDS_REVIEW_APP_UPDATE)))
          .SetTooltipText(GetCleanTooltipText(
              l10n_util::GetStringUTF16(IDS_REVIEW_APP_UPDATE)))
          .Build());

#if BUILDFLAG(ENABLE_EXTENSIONS)
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                if (auto* container = ExtensionsContainer::From(*bwi)) {
                  container->ToggleExtensionsMenu();
                }
              },
              bwi))
          .SetActionId(kActionWebAppShowExtensions)
          .SetText(
              GetCleanTitleText(l10n_util::GetStringUTF16(IDS_SHOW_EXTENSIONS)))
          .SetTooltipText(GetCleanTooltipText(
              l10n_util::GetStringUTF16(IDS_SHOW_EXTENSIONS)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? vector_icons::kChromeExtensionIcon
                  : vector_icons::kExtensionChromeRefreshOldIcon))
          .Build());
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

#if BUILDFLAG(IS_CHROMEOS)
  root_action_item_->AddChild(
      actions::ActionItem::Builder()
          .SetActionId(kActionMoveToDesksSubmenu)
          .SetText(l10n_util::GetStringUTF16(IDS_MOVE_TO_DESKS_MENU))
          .SetTooltipText(l10n_util::GetStringUTF16(IDS_MOVE_TO_DESKS_MENU))
          .SetImage(ui::ImageModel::FromVectorIcon(kTabMoveIcon))
          .Build());
#endif

#if !BUILDFLAG(IS_CHROMEOS)
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                auto* controller = web_app::AppBrowserController::From(bwi);
                if (controller) {
                  chrome::ShowWebAppSettings(
                      bwi, controller->app_id(),
                      web_app::AppSettingsPageEntryPoint::kBrowserCommand);
                }
              },
              bwi))
          .SetActionId(kActionWebAppSettings)
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating([](actions::ActionItem* item,
                                 actions::ActionInvocationContext context) {
            ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
                ProfilePicker::EntryPoint::
                    kAppMenuProfileSubMenuAddNewProfile));
          }),
          kActionAddNewProfile, IDS_ADD_NEW_PROFILE, IDS_ADD_NEW_PROFILE,
          features::IsRoundedIconsEnabled() ? kPersonAddIcon
                                            : kAccountAddChromeRefreshOldIcon,
          /*is_pinnable=*/false)
          .SetVisible(profile && !profile->IsIncognitoProfile() &&
                      !profile->IsGuestSession() &&
                      !profile->IsEnterpriseIsolatedModeProfile() &&
                      g_browser_process && g_browser_process->local_state() &&
                      profiles::IsProfileCreationAllowed())
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_ADD_NEW_PROFILE))
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating([](actions::ActionItem* item,
                                 actions::ActionInvocationContext context) {
            ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
                ProfilePicker::EntryPoint::
                    kAppMenuProfileSubMenuManageProfiles));
          }),
          kActionManageChromeProfiles, IDS_MANAGE_CHROME_PROFILES,
          IDS_MANAGE_CHROME_PROFILES,
          features::IsRoundedIconsEnabled()
              ? kManageAccountsIcon
              : kAccountManageChromeRefreshOldIcon,
          /*is_pinnable=*/false)
          .SetVisible(!profile->IsIncognitoProfile() &&
                      !profile->IsGuestSession() &&
                      !profile->IsEnterpriseIsolatedModeProfile())
          .AddSynonyms(
              GetSynonymsForAction(IDS_ACTION_SYNONYMS_MANAGE_CHROME_PROFILES))
          .Build());
#endif

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::SaveAutofillAddress(bwi);
              },
              bwi))
          .SetActionId(kActionSaveAutofillAddress)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::OpenFeedbackDialog(
                    bwi, feedback::kFeedbackSourceBrowserCommand);
              },
              bwi))
          .SetActionId(kActionFeedback)
          .SetText(GetCleanTitleText(l10n_util::GetStringUTF16(IDS_FEEDBACK)))
          .SetTooltipText(
              GetCleanTooltipText(l10n_util::GetStringUTF16(IDS_FEEDBACK)))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_FEEDBACK))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kFeedbackIcon
                                                : kReportOldIcon))
          .Build());

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* browser_window_interface,
                 actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::OpenReportUnsafeSiteDialog(browser_window_interface);
              },
              bwi),
          kActionReportUnsafeSite, IDS_REPORT_UNSAFE_SITE,
          IDS_REPORT_UNSAFE_SITE,
          features::IsRoundedIconsEnabled() ? vector_icons::kWarningFilledIcon
                                            : vector_icons::kWarningOldIcon,
          /*is_pinnable=*/false)
          .Build());
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowHistory(bwi);
              },
              bwi))
          .SetActionId(kActionShowHistory)
          .SetText(
              GetCleanTitleText(l10n_util::GetStringUTF16(IDS_HISTORY_MENU)))
          .SetTooltipText(
              GetCleanTooltipText(l10n_util::GetStringUTF16(IDS_HISTORY_MENU)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? vector_icons::kHistoryIcon
                  : vector_icons::kHistoryChromeRefreshOldIcon,
              ui::kColorIcon))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_SHOW_HISTORY))
          .AddSynonyms(GetSynonymsForAction(IDS_ACTION_SYNONYMS_SHOW_HISTORY))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowDownloads(webui::GetBrowserForOpeningWebUi(bwi));
              },
              bwi))
          .SetActionId(kActionShowDownloadsPage)
          .SetText(
              GetCleanTitleText(l10n_util::GetStringUTF16(IDS_SHOW_DOWNLOADS)))
          .SetTooltipText(GetCleanTooltipText(
              l10n_util::GetStringUTF16(IDS_SHOW_DOWNLOADS)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? kDownloadIcon
                  : kDownloadToolbarButtonChromeRefreshOldIcon,
              ui::kColorIcon))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_SHOW_DOWNLOADS))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowHelp(bwi, chrome::HelpSource::kKeyboard);
              },
              bwi))
          .SetActionId(kActionHelpPageViaKeyboard)
          .SetText(GetCleanTitleText(l10n_util::GetStringUTF16(IDS_HELP_PAGE)))
          .Build());

#if BUILDFLAG(IS_CHROMEOS) && defined(OFFICIAL_BUILD)
  int help_string_id = IDS_GET_HELP;
#else
  int help_string_id = IDS_HELP_PAGE;
#endif
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowHelp(bwi, chrome::HelpSource::kMenu);
              },
              bwi))
          .SetActionId(kActionHelpPageViaMenu)
          .SetText(GetCleanTitleText(l10n_util::GetStringUTF16(help_string_id)))
          .SetTooltipText(
              GetCleanTooltipText(l10n_util::GetStringUTF16(help_string_id)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kHelpCustomIcon
                                                : kHelpMenuOldIcon))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_HELP_PAGE_VIA_MENU))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                base::RecordAction(
                    base::UserMetricsAction("Accel_Show_App_Menu"));
                chrome::ShowAppMenu(bwi);
              },
              bwi))
          .SetActionId(kActionShowAppMenu)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowExtensions(bwi);
              },
              bwi))
          .SetActionId(kActionManageExtensions)
          .SetText(GetCleanTitleText(
              l10n_util::GetStringUTF16(IDS_MANAGE_EXTENSIONS)))
          .SetTooltipText(GetCleanTooltipText(
              l10n_util::GetStringUTF16(IDS_MANAGE_EXTENSIONS)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? vector_icons::kChromeExtensionIcon
                  : vector_icons::kExtensionChromeRefreshOldIcon,
              ui::kColorIcon))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_MANAGE_EXTENSIONS))
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                MaybeLogSafetyHubNotificationClicked(bwi, context);
                chrome::ShowExtensions(bwi);
              },
              bwi),
          kActionSafetyHubManageExtensions, IDS_MANAGE_EXTENSIONS,
          IDS_MANAGE_EXTENSIONS,
          features::IsRoundedIconsEnabled() ? kSecurityIcon : kSecurityOldIcon,
          /*is_pinnable=*/false)
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kSecurityIcon
                                                : kSecurityOldIcon,
              ui::kColorMenuIconOnEmphasizedBackground))
          .Build());
  const bool show_skills_and_extensions =
      ShouldShowSkillsAndExtensions(base::to_address(profile_));
  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowWebStore(bwi, extension_urls::kAppMenuUtmSource);
              },
              bwi),
          kActionFindExtensions, IDS_FIND_EXTENSIONS, IDS_FIND_EXTENSIONS,
          features::IsRoundedIconsEnabled()
              ? vector_icons::kChromeExtensionIcon
              : vector_icons::kExtensionChromeRefreshOldIcon,
          /*is_pinnable=*/false)
          .SetVisible(!show_skills_and_extensions)
          .Build());
  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                MaybeLogSafetyHubNotificationClicked(bwi, context);
                chrome::ShowSettingsSubPage(bwi, chrome::kSafetyHubSubPage);
              },
              bwi),
          kActionOpenSafetyHub, IDS_SETTINGS_SAFETY_HUB,
          IDS_SETTINGS_SAFETY_HUB,
          features::IsRoundedIconsEnabled() ? kSecurityIcon : kSecurityOldIcon,
          /*is_pinnable=*/false)
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kSecurityIcon
                                                : kSecurityOldIcon,
              ui::kColorMenuIconOnEmphasizedBackground))
          .Build());
  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowChromeEnterpriseReleaseNotes(bwi);
              },
              bwi),
          kActionChromeEnterpriseReleaseNotes,
          IDS_CHROME_ENTERPRISE_RELEASE_NOTES,
          IDS_CHROME_ENTERPRISE_RELEASE_NOTES, omnibox::kChromeProductIcon,
          /*is_pinnable=*/false)
#if BUILDFLAG(IS_LINUX)
          .SetVisible(enterprise_util::IsBrowserManaged(profile))
#else
          .SetVisible(false)
#endif
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::MaybeUpdateChrome(bwi);
              },
              bwi))
          .SetActionId(kActionUpgradeDialog)
          .SetText(AppMenuModel::GetUpgradeDialogTitleText())
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? kRocketLaunchIcon
                  : kBrowserToolsUpdateChromeRefreshOldIcon,
              ui::kColorMenuIconOnEmphasizedBackground))
          .SetVisible(false)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder()
          .SetActionId(kActionUpgradeSubmenu)
          .SetText(AppMenuModel::GetUpgradeDialogTitleText())
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? kRocketLaunchIcon
                  : kBrowserToolsUpdateChromeRefreshOldIcon,
              ui::kColorMenuIconOnEmphasizedBackground))
          .SetVisible(true)
          .Build());

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  // Required so IDC_SCHEDULED_RESTART_DIALOG is supported when browser
  // commands are routed through actions.
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::OpenScheduledRestartDialog(bwi);
              },
              bwi))
          .SetActionId(kActionScheduledRestartDialog)
          .SetText(l10n_util::GetStringUTF16(IDS_SCHEDULED_RESTART_MENU_ITEM))
          .SetImage(ui::ImageModel::FromVectorIcon(
              kScheduleIcon, ui::kColorMenuIcon,
              ui::SimpleMenuModel::kDefaultIconSize))
          .SetVisible(false)
          .Build());
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                if (auto* service = GlobalErrorServiceFactory::GetForProfile(
                        bwi->GetProfile())) {
                  if (GlobalError* error =
                          service
                              ->GetHighestSeverityGlobalErrorWithAppMenuItem()) {
                    error->ExecuteMenuItem(bwi);
                  }
                }
              },
              bwi))
          .SetActionId(kActionGlobalError)
          .SetVisible(false)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowAvatarMenu(bwi);
              },
              bwi))
          .SetActionId(kActionShowAvatarMenu)
          .Build());

#if BUILDFLAG(IS_CHROMEOS)
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                ::TakeScreenshot();
              },
              bwi))
          .SetActionId(kActionTakeScreenshot)
          .SetText(
              GetCleanTitleText(l10n_util::GetStringUTF16(IDS_TAKE_SCREENSHOT)))
          .SetTooltipText(GetCleanTooltipText(
              l10n_util::GetStringUTF16(IDS_TAKE_SCREENSHOT)))
          .SetAccelerator(GetAcceleratorForCommandId(IDC_TAKE_SCREENSHOT))
          .Build());
#endif  // BUILDFLAG(IS_CHROMEOS)

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowBetaForum(bwi);
              },
              bwi))
          .SetActionId(kActionShowBetaForum)
          .Build());

#if BUILDFLAG(IS_MAC)
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                tabs::TabInterface* const active_tab =
                    bwi->GetActiveTabInterface();
                if (!active_tab) {
                  return;
                }
                content::WebContents* const web_contents =
                    active_tab->GetContents();
                if (!web_contents) {
                  return;
                }
                if (!DevToolsWindow::AllowDevToolsFor(bwi->GetProfile(),
                                                      web_contents)) {
                  DevToolsPolicyDialog::Show(
                      web_contents, DevToolsWindow::GetBlockReasonFor(
                                        bwi->GetProfile(), web_contents));
                } else {
                  chrome::ToggleJavaScriptFromAppleEventsAllowed(bwi);
                }
              },
              bwi))
          .SetActionId(kActionToggleJavascriptAppleEvents)
          .Build());
#endif

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowChromeTips(bwi);
              },
              bwi))
          .SetActionId(kActionChromeTips)
          .Build());
#endif

#if BUILDFLAG(GOOGLE_CHROME_BRANDING) && \
    (BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX))
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowChromeWhatsNew(bwi);
              },
              bwi))
          .SetActionId(kActionChromeWhatsNew)
          .SetText(GetCleanTitleText(
              l10n_util::GetStringUTF16(IDS_CHROME_WHATS_NEW)))
          .SetTooltipText(GetCleanTooltipText(
              l10n_util::GetStringUTF16(IDS_CHROME_WHATS_NEW)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kReleaseAlertIcon
                                                : kReleaseAlertOldIcon))
          .Build());
#endif

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::ShowSettingsSubPage(bwi, chrome::kPerformanceSubPage);
              },
              bwi))
          .SetActionId(kActionPerformance)
          .SetText(GetCleanTitleText(
              l10n_util::GetStringUTF16(IDS_SHOW_PERFORMANCE)))
          .SetTooltipText(GetCleanTooltipText(
              l10n_util::GetStringUTF16(IDS_SHOW_PERFORMANCE)))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kSpeedIcon
                                                : kPerformanceOldIcon))
          .AddSynonyms(GetSynonymsForAction(IDS_ACTION_SYNONYMS_PERFORMANCE))
          .Build());

#if BUILDFLAG(ENABLE_SPELLCHECK) && !BUILDFLAG(IS_MAC)
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                Profile* const profile = bwi->GetProfile();
                if (!profile) {
                  return;
                }
                PrefService* prefs = profile->GetPrefs();
                bool spellcheck_enabled =
                    prefs->GetBoolean(spellcheck::prefs::kSpellCheckEnable);
                bool enhanced_spellcheck_enabled = prefs->GetBoolean(
                    spellcheck::prefs::kSpellCheckUseSpellingService);

                if (spellcheck_enabled && !enhanced_spellcheck_enabled) {
                  // User is turning off spell check.
                  prefs->SetBoolean(spellcheck::prefs::kSpellCheckEnable,
                                    false);
                } else if (enhanced_spellcheck_enabled) {
                  // User is choosing 'basic' over 'enhanced'.
                  prefs->SetBoolean(spellcheck::prefs::kSpellCheckEnable, true);
                  prefs->SetBoolean(
                      spellcheck::prefs::kSpellCheckUseSpellingService, false);
                } else {
                  // User is turning on spell check.
                  prefs->SetBoolean(spellcheck::prefs::kSpellCheckEnable, true);
                }
              },
              bwi))
          .SetText(l10n_util::GetStringUTF16(
              IDS_CONTENT_CONTEXT_CHECK_SPELLING_WHILE_TYPING))
          .SetActionId(kActionCheckSpellingWhileTyping)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                Profile* const profile = bwi->GetProfile();
                if (!profile) {
                  return;
                }
                std::vector<SpellcheckService::Dictionary> dictionaries;
                SpellcheckService::GetDictionaries(profile, &dictionaries);

                std::vector<std::string> all_languages;
                for (const auto& dictionary : dictionaries) {
                  all_languages.push_back(dictionary.language);
                }

                StringListPrefMember dictionaries_pref;
                dictionaries_pref.Init(
                    spellcheck::prefs::kSpellCheckDictionaries,
                    profile->GetPrefs());
                dictionaries_pref.SetValue(all_languages);
              },
              bwi))
          .SetText(l10n_util::GetStringUTF16(
              IDS_CONTENT_CONTEXT_SPELLCHECK_MULTI_LINGUAL))
          .SetActionId(kActionSpellcheckMultiLingual)
          .Build());
#endif
#if !BUILDFLAG(IS_ANDROID)
  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                if (!base::FeatureList::IsEnabled(
                        autofill::features::
                            kAutofillEnableResurrectingPaymentsUsers)) {
                  return;
                }

                if (!bwi) {
                  return;
                }

                auto* tab = bwi->GetActiveTabInterface();
                if (!tab) {
                  return;
                }

                if (auto* controller =
                        autofill::PaymentsChurnedUsersBubbleController::From(
                            *tab)) {
                  controller->ReshowBubble();
                }
              },
              bwi))
          .SetActionId(kActionShowPaymentsChurnedUsersBubble)
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? kCreditCardIcon
                  : kCreditCardChromeRefreshOldIcon))
          .Build());

  if (base::FeatureList::IsEnabled(
          autofill::features::kAutofillEnableWalletReminderNotice) ||
      base::FeatureList::IsEnabled(
          autofill::features::kAutofillEnableWalletReminderNoticePublicPass)) {
    root_action_item_->AddChild(
        actions::ActionItem::Builder(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  tabs::TabInterface* tab = bwi->GetActiveTabInterface();
                  CHECK(tab);

                  if (auto* controller =
                          autofill::WalletReminderNoticeBubbleController::From(
                              *tab)) {
                    controller->ReshowBubble();
                  }
                },
                bwi))
            .SetActionId(kActionWalletReminderNotice)
            .SetImage(ui::ImageModel::FromVectorIcon(kWalletIcon))
            .Build());
  }

  root_action_item_->AddChild(actions::ActionItem::Builder()
                                  .SetActionId(kActionGmailOtpOptIn)
                                  .SetTooltipText(l10n_util::GetStringUTF16(
                                      IDS_AUTOFILL_GMAIL_OTP_OPT_IN_TITLE))
                                  .SetImage(ui::ImageModel::FromVectorIcon(
                                      vector_icons::kMailAsteriskIcon))
                                  .Build());

  if (ttc::TtcKeyedService* service =
          ttc::TtcKeyedService::Get(bwi->GetProfile());
      service && service->IsEnabled()) {
    root_action_item_->AddChild(
        ChromeMenuAction(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext context) {
                  if (ttc::EntrypointController* controller =
                          ttc::EntrypointController::From(bwi)) {
                    controller->EntrypointHandler(
                        ttc::EntrypointType::kToolbarButton);
                  }
                },
                bwi),
            kActionTtcToolbar, IDS_TTC_ENTRYPOINT_LABEL,
            IDS_TTC_ENTRYPOINT_LABEL,
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
            vector_icons::kAudioSparkIcon,
#else
            features::IsRoundedIconsEnabled()
                ? vector_icons::kMicFilledIcon
                : vector_icons::kMicChromeRefreshOldIcon,
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)
            /*is_pinnable=*/true)
            .Build());
  }

#if BUILDFLAG(USE_ON_DEVICE_MODEL_SERVICE) && BUILDFLAG(GOOGLE_CHROME_BRANDING)
  if (base::FeatureList::IsEnabled(kOnDeviceAiPageAction)) {
    root_action_item_->AddChild(
        actions::ActionItem::Builder(
            base::BindRepeating(
                [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                   actions::ActionInvocationContext) {
                  if (auto* controller = AIPageActionController::From(bwi)) {
                    controller->ShowBubble(item);
                  }
                },
                bwi))
            .SetActionId(kActionOnDeviceAi)
            .SetText(l10n_util::GetStringUTF16(IDS_ON_DEVICE_AI_READY_TITLE))
            .SetTooltipText(
                l10n_util::GetStringUTF16(IDS_ON_DEVICE_AI_READY_TITLE))
            .SetImage(ui::ImageModel::FromVectorIcon(
                vector_icons::kWebAssetSparkIcon))
            .Build());
  }
#endif
#endif  // !BUILDFLAG(IS_ANDROID)
}

void BrowserActions::InitializeNavigationActions() {
  BrowserWindowInterface* const bwi = base::to_address(bwi_);

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                ui::mojom::WindowOpenDisposition disposition =
                    context.GetProperty(chrome::kDispositionKey);
                chrome::GoBack(bwi, disposition);
              },
              bwi))
          .SetActionId(kActionBack)
          .SetText(l10n_util::GetStringUTF16(IDS_ACCNAME_BACK))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? vector_icons::kArrowBackIcon
                  : vector_icons::kBackArrowChromeRefreshOldIcon,
              ui::kColorIcon))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                ui::mojom::WindowOpenDisposition disposition =
                    context.GetProperty(chrome::kDispositionKey);
                chrome::Reload(bwi, disposition);
              },
              bwi))
          .SetActionId(kActionReload)
          .SetText(l10n_util::GetStringUTF16(IDS_ACCNAME_RELOAD))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? vector_icons::kRefreshIcon
                  : vector_icons::kReloadChromeRefreshOldIcon,
              ui::kColorIcon))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::Stop(bwi);
              },
              bwi))
          .SetActionId(kActionStop)
          .SetText(l10n_util::GetStringUTF16(IDS_TOOLTIP_STOP))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                ui::mojom::WindowOpenDisposition disposition =
                    context.GetProperty(chrome::kDispositionKey);
                chrome::ClearCache(bwi);
                chrome::ReloadBypassingCache(bwi, disposition);
              },
              bwi))
          .SetActionId(kActionReloadClearingCache)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                ui::mojom::WindowOpenDisposition disposition =
                    context.GetProperty(chrome::kDispositionKey);
                chrome::ReloadBypassingCache(bwi, disposition);
              },
              bwi))
          .SetActionId(kActionReloadBypassingCache)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                chrome::OpenCurrentURL(bwi);
              },
              bwi))
          .SetActionId(kActionOpenCurrentUrl)
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                ui::mojom::WindowOpenDisposition disposition =
                    context.GetProperty(chrome::kDispositionKey);
                chrome::Home(bwi, disposition);
              },
              bwi))
          .SetActionId(kActionHome)
          .SetText(l10n_util::GetStringUTF16(IDS_ACCNAME_HOME))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? kHomeIcon
                  : kNavigateHomeChromeRefreshOldIcon,
              ui::kColorIcon))
          .Build());

  root_action_item_->AddChild(
      actions::ActionItem::Builder(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {
                ui::mojom::WindowOpenDisposition disposition =
                    context.GetProperty(chrome::kDispositionKey);
                chrome::GoForward(bwi, disposition);
              },
              bwi))
          .SetActionId(kActionForward)
          .SetText(l10n_util::GetStringUTF16(IDS_ACCNAME_FORWARD))
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? vector_icons::kArrowForwardIcon
                  : vector_icons::kForwardArrowChromeRefreshOldIcon,
              ui::kColorIcon))
          .Build());
}

void BrowserActions::InitializeActionAccelerators() {
  actions::ActionManager& action_manager = actions::ActionManager::Get();
  for (const auto& mapping : GetAllAcceleratorsForCurrentPlatform()) {
    if (!mapping.action_id.has_value()) {
      continue;
    }
    actions::ActionItem* action_item =
        action_manager.FindAction(*mapping.action_id, root_action_item_);
    if (!action_item) {
      continue;
    }
    action_item->AddAccelerator(
        ui::Accelerator(mapping.keycode, mapping.modifiers));
  }
}

void BrowserActions::InitializeSubmenuActions() {
  BrowserWindowInterface* const bwi = base::to_address(bwi_);

  root_action_item_->AddChild(
      actions::ActionItem::Builder().SetActionId(kActionAppMenuRoot).Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {},
              bwi),
          kActionBookmarksSubmenu, IDS_BOOKMARKS_AND_LISTS_MENU,
          IDS_BOOKMARKS_AND_LISTS_MENU,
          features::IsRoundedIconsEnabled() ? kStarIcon
                                            : kBookmarksListsMenuOldIcon,
          /*is_pinnable=*/false)
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {},
              bwi),
          kActionBookmarkBarSubmenu, IDS_BOOKMARK_BAR_SUBMENU_LABEL,
          IDS_BOOKMARK_BAR_SUBMENU_LABEL,
          features::IsRoundedIconsEnabled() ? kToolbarIcon
                                            : kToolbarChromeRefreshOldIcon,
          /*is_pinnable=*/false)
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {},
              bwi),
          kActionPasswordsAndAutofillSubmenu, IDS_PASSWORDS_AND_AUTOFILL_MENU,
          IDS_PASSWORDS_AND_AUTOFILL_MENU,
          features::IsRoundedIconsEnabled()
              ? vector_icons::kPasswordManagerIcon
              : vector_icons::kPasswordManagerOldIcon,
          /*is_pinnable=*/false)
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {},
              bwi),
          kActionReadingListSubmenu, IDS_READING_LIST_MENU,
          IDS_READING_LIST_MENU,
          features::IsRoundedIconsEnabled() ? kListAltIcon
                                            : kReadingListOldIcon,
          /*is_pinnable=*/false)
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {},
              bwi),
          kActionZoomSubmenu, IDS_ZOOM_MENU, IDS_ZOOM_MENU,
          features::IsRoundedIconsEnabled() ? kZoomInIcon : kZoomInOldIcon,
          /*is_pinnable=*/false)
          .Build());

  // TODO(crbug.com/538215007): Need to ensure that profile submenu is correct
  const gfx::VectorIcon& avatar_vector_icon =
      profile_->IsIncognitoProfile()
          ? (features::IsRoundedIconsEnabled() ? kIncognitoCircleFilledIcon
                                               : kIncognitoOldIcon)
          : (features::IsRoundedIconsEnabled()
                 ? kAccountCircleIcon
                 : kAccountCircleChromeRefreshOldIcon);

  const int profile_title_id =
      profile_->IsIncognitoProfile()
          ? IDS_INCOGNITO_PROFILE_MENU_TITLE
          : (profile_->IsGuestSession() ? IDS_GUEST_PROFILE_NAME
                                        : IDS_SINGLE_PROFILE_DISPLAY_NAME);

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {},
              bwi),
          kActionProfileSubmenu, profile_title_id, profile_title_id,
          avatar_vector_icon,
          /*is_pinnable=*/false)
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {},
              bwi),
          kActionFindAndEditSubmenu, IDS_FIND_AND_EDIT_MENU,
          IDS_FIND_AND_EDIT_MENU,
          features::IsRoundedIconsEnabled() ? kFindInPageIcon
                                            : kSearchMenuOldIcon,
          /*is_pinnable=*/false)
          .Build());

  int save_and_share_menu_string_id =
      media_router::MediaRouterEnabled(bwi->GetProfile())
          ? IDS_CAST_SAVE_AND_SHARE_MENU
          : IDS_SAVE_AND_SHARE_MENU;

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {},
              bwi),
          kActionSaveAndShareSubmenu, save_and_share_menu_string_id,
          save_and_share_menu_string_id,
          features::IsRoundedIconsEnabled() ? kFileSaveIcon
                                            : kFileSaveChromeRefreshOldIcon,
          /*is_pinnable=*/false)
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {},
              bwi),
          kActionHelpSubmenu, IDS_HELP_MENU, IDS_HELP_MENU,
          features::IsRoundedIconsEnabled() ? kHelpCustomIcon
                                            : kHelpMenuOldIcon,
          /*is_pinnable=*/false)
          .SetImage(ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled() ? kHelpCustomIcon
                                                : kHelpMenuOldIcon,
              ui::kColorIcon))
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {},
              bwi),
          kActionSavedTabGroupsSubmenu, IDS_SAVED_TAB_GROUPS_MENU,
          IDS_SAVED_TAB_GROUPS_MENU,
          features::IsRoundedIconsEnabled()
              ? kGridViewIcon
              : kSavedTabGroupBarEverythingOldIcon,
          /*is_pinnable=*/false)
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {},
              bwi),
          kActionRecentTabsSubmenu, IDS_HISTORY_MENU, IDS_HISTORY_MENU,
          features::IsRoundedIconsEnabled() ? kHistoryIcon : kHistoryOldIcon,
          /*is_pinnable=*/false)
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {},
              bwi),
          kActionOtherDeviceTabsSubmenu, IDS_OTHER_DEVICE_TABS_MENU,
          IDS_OTHER_DEVICE_TABS_MENU,
          features::IsRoundedIconsEnabled() ? vector_icons::kDevicesIcon
                                            : vector_icons::kDevicesOldIcon,
          /*is_pinnable=*/false)
          .SetVisible(
              base::FeatureList::IsEnabled(syncer::kCrossDeviceTabsInAppMenu))
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {},
              bwi),
          kActionDeveloperSubmenu, IDS_MORE_TOOLS_MENU, IDS_MORE_TOOLS_MENU,
          features::IsRoundedIconsEnabled() ? kHomeRepairServiceIcon
                                            : kMoreToolsMenuOldIcon,
          /*is_pinnable=*/false)
          .Build());

  const bool show_skills_and_extensions =
      ShouldShowSkillsAndExtensions(base::to_address(profile_));

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {},
              bwi),
          kActionExtensionsSubmenu, IDS_EXTENSIONS_SUBMENU,
          IDS_EXTENSIONS_SUBMENU,
          features::IsRoundedIconsEnabled()
              ? vector_icons::kChromeExtensionIcon
              : vector_icons::kExtensionChromeRefreshOldIcon,
          /*is_pinnable=*/false)
          .SetVisible(!show_skills_and_extensions)
          .Build());

  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {},
              bwi),
          kActionSkillsAndExtensionsSubmenu, IDS_EXTENSIONS_AND_SKILLS_MENU,
          IDS_EXTENSIONS_AND_SKILLS_MENU,
          features::IsRoundedIconsEnabled()
              ? vector_icons::kChromeExtensionIcon
              : vector_icons::kExtensionChromeRefreshOldIcon,
          /*is_pinnable=*/false)
          .SetVisible(show_skills_and_extensions)
          .Build());

  const gfx::VectorIcon& contextual_tasks_submenu_icon =
      features::IsRoundedIconsEnabled() ? omnibox::kSearchSparkIcon
                                        : omnibox::kSearchSparkOldIcon;
  root_action_item_->AddChild(
      ChromeMenuAction(
          base::BindRepeating(
              [](BrowserWindowInterface* bwi, actions::ActionItem* item,
                 actions::ActionInvocationContext context) {},
              bwi),
          kActionContextualTasksSubmenu,
          IDS_CONTEXTUAL_SEARCH_SEARCH_WITH_GOOGLE,
          IDS_CONTEXTUAL_SEARCH_SEARCH_WITH_GOOGLE,
          contextual_tasks_submenu_icon,
          /*is_pinnable=*/false)
          .Build());
}

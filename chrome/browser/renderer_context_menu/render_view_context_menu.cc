// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/renderer_context_menu/render_view_context_menu.h"

#include <stddef.h>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/command_line.h"
#include "base/containers/fixed_flat_map.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/i18n/break_iterator.h"
#include "base/i18n/rtl.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/metrics/user_metrics.h"
#include "base/no_destructor.h"
#include "base/observer_list.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_tokenizer.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/system/sys_info.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/app_mode/app_mode_utils.h"
#include "chrome/browser/apps/app_service/app_service_proxy.h"
#include "chrome/browser/apps/app_service/app_service_proxy_factory.h"
#include "chrome/browser/apps/app_service/browser_app_launcher.h"
#include "chrome/browser/apps/platform_apps/app_load_service.h"
#include "chrome/browser/autocomplete/autocomplete_classifier_factory.h"
#include "chrome/browser/browser_features.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/context_hub/context_hub_service.h"
#include "chrome/browser/context_hub/context_hub_service_factory.h"
#include "chrome/browser/context_hub/features.h"
#include "chrome/browser/context_hub/memory_bank/memory_bank.h"
#include "chrome/browser/context_hub/memory_bank/memory_bank_entry.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/contextual_tasks/search_journey_tracker.h"
#include "chrome/browser/contextual_tasks/search_journey_tracker_factory.h"
#include "chrome/browser/custom_handlers/protocol_handler_registry_factory.h"
#include "chrome/browser/devtools/devtools_availability_checker.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/dictation/features.h"
#include "chrome/browser/download/download_prefs.h"
#include "chrome/browser/download/download_stats.h"
#include "chrome/browser/enterprise/data_protection/data_protection_clipboard_utils.h"
#include "chrome/browser/enterprise/isolated_mode/isolated_mode_settings_service_factory.h"
#include "chrome/browser/glic/browser_ui/glic_vector_icon_manager.h"
#include "chrome/browser/glic/glic_selection_observer.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_passkeys.h"
#include "chrome/browser/glic/public/glic_provider_metrics.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/public_feature_access.h"
#include "chrome/browser/glic/resources/grit/glic_browser_resources.h"
#include "chrome/browser/indigo/indigo_image_replacement.h"
#include "chrome/browser/indigo/indigo_image_replacement_manager.h"
#include "chrome/browser/indigo/indigo_metrics.h"
#include "chrome/browser/indigo/indigo_page_action_controller.h"
#include "chrome/browser/indigo/resources/grit/indigo_strings.h"
#include "chrome/browser/language/language_model_manager_factory.h"
#include "chrome/browser/lens/region_search/lens_region_search_helper.h"
#include "chrome/browser/media/router/media_router_feature.h"
#include "chrome/browser/navigation_predictor/navigation_predictor_features.h"
#include "chrome/browser/navigation_predictor/navigation_predictor_keyed_service.h"
#include "chrome/browser/navigation_predictor/navigation_predictor_keyed_service_factory.h"
#include "chrome/browser/page_load_metrics/chrome_navigation_initiator.h"
#include "chrome/browser/password_manager/chrome_password_manager_client.h"
#include "chrome/browser/platform_util.h"
#include "chrome/browser/policy/chrome_policy_blocklist_service_factory.h"
#include "chrome/browser/predictors/loading_predictor.h"
#include "chrome/browser/predictors/loading_predictor_factory.h"
#include "chrome/browser/prefs/incognito_mode_prefs.h"
#include "chrome/browser/preloading/preloading_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/profiles/profile_io_data.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_window.h"
#include "chrome/browser/reading_list/reading_list_model_factory.h"
#include "chrome/browser/renderer_context_menu/accessibility_labels_menu_observer.h"
#include "chrome/browser/renderer_context_menu/context_menu_content_type_factory.h"
#include "chrome/browser/renderer_context_menu/dictation_menu_observer.h"
#include "chrome/browser/renderer_context_menu/link_to_text_menu_observer.h"
#include "chrome/browser/renderer_context_menu/spelling_menu_observer.h"
#include "chrome/browser/search/search.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/send_tab_to_self/send_tab_to_self_util.h"
#include "chrome/browser/sharing_hub/sharing_hub_features.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/spellchecker/spellcheck_service.h"
#include "chrome/browser/supervised_user/supervised_user_url_filtering_service_factory.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/translate/chrome_translate_client.h"
#include "chrome/browser/translate/translate_service.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/keyboard_lock_controller.h"
#include "chrome/browser/ui/lens/lens_overlay_entry_point_controller.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "chrome/browser/ui/lens/lens_string_utils.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/passwords/ui_utils.h"
#include "chrome/browser/ui/profiles/profile_colors_util.h"
#include "chrome/browser/ui/profiles/profile_view_utils.h"
#include "chrome/browser/ui/qrcode_generator/qrcode_generator_bubble_controller.h"
#include "chrome/browser/ui/read_anything/read_anything_controller.h"
#include "chrome/browser/ui/read_anything/read_anything_entry_point_controller.h"
#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_bubble.h"
#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_sub_menu_model.h"
#include "chrome/browser/ui/tab_contents/core_tab_helper.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/page_context_eligibility_helper.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/translate/partial_translate_bubble_model.h"
#include "chrome/browser/ui/translate/translate_controller.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/webauthn/context_menu_helper.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom-features.h"
#include "chrome/browser/ui/webui/history/foreign_session_handler.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "chrome/browser/user_education/user_education_service_factory.h"
#include "chrome/browser/web_applications/mojom/user_display_mode.mojom.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_icon_manager.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/common/channel_info.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_render_frame.mojom.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/content_restriction.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/url_constants.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/content/browser/content_autofill_driver.h"
#include "components/autofill/core/browser/suggestions/suggestion_hiding_reason.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/password_generation_util.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/compose/buildflags.h"
#include "components/contextual_tasks/public/features.h"
#include "components/custom_handlers/protocol_handler.h"
#include "components/download/public/common/download_url_parameters.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/google/core/common/google_util.h"
#include "components/guest_view/browser/guest_view_base.h"
#include "components/language/core/browser/language_model_manager.h"
#include "components/lens/lens_constants.h"
#include "components/lens/lens_features.h"
#include "components/lens/lens_metadata.mojom.h"
#include "components/lens/lens_metrics.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "components/lens/lens_url_utils.h"
#include "components/live_caption/caption_util.h"
#include "components/live_caption/pref_names.h"
#include "components/media_router/browser/media_router_dialog_controller.h"
#include "components/media_router/browser/media_router_metrics.h"
#include "components/omnibox/browser/autocomplete_classifier.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/vector_icons.h"
#include "components/page_load_metrics/browser/navigation_initiator.h"
#include "components/password_manager/content/browser/content_password_manager_driver.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_manager_util.h"
#include "components/pdf/common/pdf_util.h"
#include "components/policy/core/browser/url_list/policy_blocklist_service.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_member.h"
#include "components/prefs/pref_service.h"
#include "components/reading_list/core/reading_list_model.h"
#include "components/search_engines/search_engines_pref_names.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "components/send_tab_to_self/features.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "components/services/app_service/public/cpp/app_launch_params.h"
#include "components/services/app_service/public/cpp/app_launch_util.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sharing_message/features.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/spellcheck/browser/pref_names.h"
#include "components/spellcheck/browser/spellcheck_host_metrics.h"
#include "components/spellcheck/common/spellcheck_common.h"
#include "components/spellcheck/spellcheck_buildflags.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/strings/grit/components_strings.h"
#include "components/supervised_user/core/browser/supervised_user_preferences.h"
#include "components/supervised_user/core/browser/supervised_user_url_filtering_service.h"
#include "components/translate/core/browser/translate_download_manager.h"
#include "components/translate/core/browser/translate_manager.h"
#include "components/translate/core/browser/translate_prefs.h"
#include "components/translate/core/common/translate_util.h"
#include "components/url_formatter/url_formatter.h"
#include "components/user_prefs/user_prefs.h"
#include "components/vector_icons/vector_icons.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_details.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/page.h"
#include "content/public/browser/picture_in_picture_window_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/spare_render_process_host_manager.h"
#include "content/public/browser/ssl_status.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/buildflags.h"
#include "content/public/common/referrer.h"
#include "content/public/common/url_constants.h"
#include "content/public/common/url_utils.h"
#include "extensions/buildflags/buildflags.h"
#include "media/base/media_switches.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "net/base/network_anonymization_key.h"
#include "net/base/url_util.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "pdf/buildflags.h"
#include "printing/buildflags/buildflags.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "services/network/public/cpp/constants.h"
#include "services/service_manager/public/cpp/interface_provider.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/common/context_menu_data/context_menu_data.h"
#include "third_party/blink/public/common/context_menu_data/edit_flags.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/loader/network_utils.h"
#include "third_party/blink/public/mojom/context_menu/context_menu.mojom.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom.h"
#include "third_party/blink/public/mojom/forms/form_control_type.mojom-shared.h"
#include "third_party/blink/public/mojom/frame/frame.mojom.h"
#include "third_party/blink/public/mojom/frame/media_player_action.mojom.h"
#include "third_party/blink/public/public_buildflags.h"
#include "third_party/metrics_proto/omnibox_input_type.pb.h"
#include "third_party/omnibox_proto/chrome_aim_entry_point.pb.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/data_transfer_policy/data_transfer_endpoint.h"
#include "ui/base/emoji/emoji_panel_helper.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/window_open_disposition_utils.h"
#include "ui/color/color_provider.h"
#include "ui/display/types/display_constants.h"
#include "ui/gfx/favicon_size.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_operations.h"
#include "ui/gfx/text_elider.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/strings/grit/ui_strings.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
#include "components/webapps/isolated_web_apps/scheme.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(USE_RENDERER_SPELLCHECKER)
#include "chrome/browser/renderer_context_menu/spelling_options_submenu_observer.h"
#endif

#if BUILDFLAG(ENABLE_COMPOSE)
#include "chrome/browser/compose/chrome_compose_client.h"
#include "components/compose/core/browser/compose_manager.h"
#include "components/compose/core/browser/compose_metrics.h"
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "chrome/browser/extensions/context_menu_helpers.h"
#include "chrome/browser/extensions/devtools_util.h"
#include "chrome/common/extensions/api/url_handlers/url_handlers_parser.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/guest_view/mime_handler_view/mime_handler_view_guest.h"
#include "extensions/browser/guest_view/web_view/web_view_guest.h"
#include "extensions/browser/process_manager.h"
#include "extensions/browser/view_type_utils.h"
#include "extensions/common/extension.h"
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "extensions/browser/extension_util.h"
#endif

#if BUILDFLAG(ENABLE_PDF)
#include "chrome/browser/pdf/pdf_extension_util.h"
#include "components/pdf/browser/pdf_frame_util.h"
#include "components/pdf/common/constants.h"
#endif

#if BUILDFLAG(ENABLE_PLUGINS)
#include "chrome/browser/plugins/chrome_plugin_service_filter.h"
#endif

#if BUILDFLAG(ENABLE_PRINTING)
#include "chrome/browser/printing/print_view_manager_common.h"

#if BUILDFLAG(ENABLE_PRINT_PREVIEW)
#include "chrome/browser/printing/print_preview_context_menu_observer.h"
#include "chrome/browser/printing/print_preview_dialog_controller.h"
#endif  // BUILDFLAG(ENABLE_PRINT_PREVIEW)
#endif  // BUILDFLAG(ENABLE_PRINTING)

#if BUILDFLAG(ENABLE_LENS_DESKTOP_GOOGLE_BRANDED_FEATURES)
#include "chrome/browser/lens/region_search/lens_region_search_controller.h"
#include "chrome/grit/theme_resources.h"
#endif

#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "ui/base/menu_source_utils.h"
#endif  // BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(GOOGLE_CHROME_BRANDING)

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#include "ash/public/cpp/clipboard_history_controller.h"
#include "ash/webui/settings/public/constants/routes.mojom.h"
#include "chrome/browser/ash/arc/arc_util.h"
#include "chrome/browser/ash/arc/intent_helper/arc_intent_helper_mojo_ash.h"
#include "chrome/browser/ash/boca/on_task/on_task_locked_controller.h"
#include "chrome/browser/ash/input_method/editor_mediator.h"
#include "chrome/browser/ash/policy/dlp/dlp_rules_manager.h"
#include "chrome/browser/ash/policy/dlp/dlp_rules_manager_factory.h"
#include "chrome/browser/chromeos/arc/open_with_menu.h"
#include "chrome/browser/chromeos/arc/start_smart_selection_action_menu.h"
#include "chrome/browser/renderer_context_menu/read_write_card_observer.h"
#include "chrome/browser/ui/ash/system_web_apps/system_web_app_ui_utils.h"
#include "chrome/browser/ui/chromeos/locked_state/locked_state_controller.h"
#include "chrome/browser/ui/settings_window_manager_chromeos.h"
#include "chrome/browser/ui/webui/ash/system_web_dialog/system_web_dialog_delegate.h"
#include "chromeos/ash/components/system_web_apps/system_web_app_type.h"
#include "chromeos/ash/experiences/system_web_apps/types/system_web_app_delegate.h"
#include "chromeos/ui/clipboard_history/clipboard_history_submenu_model.h"
#include "chromeos/ui/clipboard_history/clipboard_history_types.h"
#include "chromeos/ui/clipboard_history/clipboard_history_util.h"
#include "ui/aura/window.h"
#endif

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/devtools/devtools_policy_dialog.h"
#include "chrome/browser/enterprise/data_protection/clipboard_toast_tracker.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/browser/ui/views/context_hub/memory_banks_palette_bubble_controller.h"
#include "chrome/browser/ui/views/context_hub/save_to_memory_bank_bubble_controller.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/base/page_transition_types.h"
#endif

using base::UserMetricsAction;
using blink::ContextMenuData;
using blink::ContextMenuDataEditFlags;
using blink::mojom::ContextMenuDataMediaType;
using content::BrowserContext;
using content::ChildProcessSecurityPolicy;
using content::DownloadManager;
using content::NavigationEntry;
using content::OpenURLParams;
using content::RenderFrameHost;
using content::RenderViewHost;
using content::SSLStatus;
using content::WebContents;
using download::DownloadUrlParameters;
using extensions::ContextMenuMatcher;
using extensions::Extension;
using extensions::MenuItem;
using extensions::MenuManager;

namespace {

constexpr int kMaxContentCustomCommands = 1000;
constexpr int IDC_CONTENT_CONTEXT_CUSTOM_LAST =
    IDC_CONTENT_CONTEXT_CUSTOM_FIRST + kMaxContentCustomCommands;

constexpr int kMaxProtocolHandlers = 200;
constexpr int IDC_CONTENT_CONTEXT_PROTOCOL_HANDLER_LAST =
    IDC_CONTENT_CONTEXT_PROTOCOL_HANDLER_FIRST + kMaxProtocolHandlers - 1;

constexpr int kMaxOpenLinkInProfileItems = 100;
constexpr int IDC_OPEN_LINK_IN_PROFILE_LAST =
    IDC_OPEN_LINK_IN_PROFILE_FIRST + kMaxOpenLinkInProfileItems - 1;

constexpr int kMaxSpellingSuggestionsLimit = 5;
constexpr int IDC_SPELLCHECK_SUGGESTION_LAST =
    IDC_SPELLCHECK_SUGGESTION_0 + kMaxSpellingSuggestionsLimit - 1;

constexpr int kMaxLanguages = 100;
constexpr int IDC_SPELLCHECK_LANGUAGES_LAST =
    IDC_SPELLCHECK_LANGUAGES_FIRST + kMaxLanguages - 1;

constexpr int kTabMenuIconSize = 16;

// If enabled, editing commands and "Reload frame" from the context menu only
// act on the frame the menu was opened on.
BASE_FEATURE(kContextMenuCommandsTargetSourceFrame,
             base::FEATURE_ENABLED_BY_DEFAULT);

base::OnceCallback<void(RenderViewContextMenu*)>* GetMenuShownCallback() {
  static base::NoDestructor<base::OnceCallback<void(RenderViewContextMenu*)>>
      callback;
  return callback.get();
}

// This IDC_ "value" is a sentinel for the UMA max value.
constexpr int kUmaMaxValueKey = 0;

// LINT.IfChange(GlicWebContentsContextMenuResult)
enum class GlicWebContentsContextMenuResult {
  kShownAndIgnored = 0,
  kExecuted = 1,
  kMaxValue = kExecuted,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicWebContentsContextMenuResult)

std::string_view GetGlicWebContentsContextToken(
    const content::ContextMenuParams& params) {
  if (params.selection_text.empty() && params.link_url.is_empty()) {
    return "Page";
  }
  if (!params.selection_text.empty() && !params.link_url.is_empty()) {
    return "TextSelectionWithLink";
  }
  if (!params.link_url.is_empty()) {
    return "Link";
  }
  return "TextSelection";
}

// Records whether the Glic item for `token` was executed or ignored.
void RecordGlicWebContentsContextMenuResult(Profile* profile,
                                            std::string_view token,
                                            bool executed) {
  glic::GlicMetricReporter(profile).RecordEnumeration(
      base::StrCat({"WebContentsContextMenu.", token}),
      executed ? GlicWebContentsContextMenuResult::kExecuted
               : GlicWebContentsContextMenuResult::kShownAndIgnored);
}

ui::ImageModel GetLensContextMenuIcon() {
#if BUILDFLAG(IS_MAC)
  if (!base::FeatureList::IsEnabled(
          lens::features::kShowContextualTasksMenuIcon)) {
    return ui::ImageModel();
  }
#endif

  return ui::ImageModel::FromVectorIcon(
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
      vector_icons::kGoogleLensMonochromeLogoIcon
#else
      features::IsRoundedIconsEnabled()
          ? vector_icons::kSearchIcon
          : vector_icons::kSearchChromeRefreshOldIcon
#endif
  );
}

// Returns the `ReadingListModel` for `browser_context` if it is loaded and
// supports `url`, or `nullptr` otherwise.
ReadingListModel* GetLoadedReadingListModelForUrl(
    content::BrowserContext* browser_context,
    const GURL& url) {
  if (!url.is_valid()) {
    return nullptr;
  }
  ReadingListModel* model =
      ReadingListModelFactory::GetForBrowserContext(browser_context);
  if (!model || !model->loaded() || !model->IsUrlSupported(url)) {
    return nullptr;
  }
  return model;
}

enum class UmaEnumIdLookupType {
  GeneralEnumId,
  ContextSpecificEnumId,
};

// Returns the UMA enum value for `key` in the map for `type`, or -1 if not
// found.
int UmaEnumForCommand(int key, UmaEnumIdLookupType type) {
  // These maps are from IDC_* -> UMA value. Never alter UMA ids. You may remove
  // items, but add a line to keep the old value from being reused.

  // LINT.IfChange(RenderViewContextMenuItem)
  // These UMA values are for the RenderViewContextMenuItem enum, used for
  // the RenderViewContextMenu.Shown and RenderViewContextMenu.Used histograms.
  static constexpr auto kGeneralMap = base::MakeFixedFlatMap<int, int>(
      {// NB: UMA values for 0 and 1 are detected using
       // RenderViewContextMenu::IsContentCustomCommandId() and
       // ContextMenuMatcher::IsExtensionsCustomCommandId()
       {IDC_CONTENT_CONTEXT_PROTOCOL_HANDLER_FIRST, 2},
       {IDC_CONTENT_CONTEXT_OPENLINKNEWTAB, 3},
       {IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW, 4},
       {IDC_CONTENT_CONTEXT_OPENLINKOFFTHERECORD, 5},
       {IDC_CONTENT_CONTEXT_SAVELINKAS, 6},
       {IDC_CONTENT_CONTEXT_SAVEAVAS, 7},
       {IDC_CONTENT_CONTEXT_SAVEIMAGEAS, 8},
       {IDC_CONTENT_CONTEXT_COPYLINKLOCATION, 9},
       {IDC_CONTENT_CONTEXT_COPYIMAGELOCATION, 10},
       {IDC_CONTENT_CONTEXT_COPYAVLOCATION, 11},
       {IDC_CONTENT_CONTEXT_COPYIMAGE, 12},
       {IDC_CONTENT_CONTEXT_OPENIMAGENEWTAB, 13},
       {IDC_CONTENT_CONTEXT_OPENAVNEWTAB, 14},
       // Removed: {IDC_CONTENT_CONTEXT_PLAYPAUSE, 15},
       // Removed: {IDC_CONTENT_CONTEXT_MUTE, 16},
       {IDC_CONTENT_CONTEXT_LOOP, 17},
       {IDC_CONTENT_CONTEXT_CONTROLS, 18},
       {IDC_CONTENT_CONTEXT_ROTATECW, 19},
       {IDC_CONTENT_CONTEXT_ROTATECCW, 20},
       {IDC_BACK, 21},
       {IDC_FORWARD, 22},
       {IDC_SAVE_PAGE, 23},
       {IDC_RELOAD, 24},
       {IDC_CONTENT_CONTEXT_RELOAD_PACKAGED_APP, 25},
       {IDC_CONTENT_CONTEXT_RESTART_PACKAGED_APP, 26},
       {IDC_PRINT, 27},
       {IDC_VIEW_SOURCE, 28},
       {IDC_CONTENT_CONTEXT_INSPECTELEMENT, 29},
       {IDC_CONTENT_CONTEXT_INSPECTBACKGROUNDPAGE, 30},
       // Removed: {IDC_CONTENT_CONTEXT_VIEWPAGEINFO, 31},
       {IDC_CONTENT_CONTEXT_TRANSLATE, 32},
       {IDC_CONTENT_CONTEXT_RELOADFRAME, 33},
       {IDC_CONTENT_CONTEXT_VIEWFRAMESOURCE, 34},
       // Removed: {IDC_CONTENT_CONTEXT_VIEWFRAMEINFO, 35},
       {IDC_CONTENT_CONTEXT_UNDO, 36},
       {IDC_CONTENT_CONTEXT_REDO, 37},
       {IDC_CONTENT_CONTEXT_CUT, 38},
       {IDC_CONTENT_CONTEXT_COPY, 39},
       {IDC_CONTENT_CONTEXT_PASTE, 40},
       {IDC_CONTENT_CONTEXT_PASTE_AND_MATCH_STYLE, 41},
       {IDC_CONTENT_CONTEXT_DELETE, 42},
       {IDC_CONTENT_CONTEXT_SELECTALL, 43},
       {IDC_CONTENT_CONTEXT_SEARCHWEBFOR, 44},
       {IDC_CONTENT_CONTEXT_GOTOURL, 45},
       {IDC_CONTENT_CONTEXT_LANGUAGE_SETTINGS, 46},
       {IDC_CONTENT_CONTEXT_PROTOCOL_HANDLER_SETTINGS, 47},
       {IDC_CONTENT_CONTEXT_OPENLINKWITH, 52},
       {IDC_CHECK_SPELLING_WHILE_TYPING, 53},
       {IDC_SPELLCHECK_MENU, 54},
       {IDC_CONTENT_CONTEXT_SPELLING_TOGGLE, 55},
       {IDC_SPELLCHECK_LANGUAGES_FIRST, 56},
       {IDC_CONTENT_CONTEXT_SEARCHWEBFORIMAGE, 57},
       {IDC_SPELLCHECK_SUGGESTION_0, 58},
       {IDC_SPELLCHECK_ADD_TO_DICTIONARY, 59},
       // Removed: {IDC_SPELLPANEL_TOGGLE, 60},
       {IDC_CONTENT_CONTEXT_OPEN_ORIGINAL_IMAGE_NEW_TAB, 61},
       {IDC_WRITING_DIRECTION_MENU, 62},
       {IDC_WRITING_DIRECTION_DEFAULT, 63},
       {IDC_WRITING_DIRECTION_LTR, 64},
       {IDC_WRITING_DIRECTION_RTL, 65},
       {IDC_CONTENT_CONTEXT_LOAD_IMAGE, 66},
       {IDC_ROUTE_MEDIA, 68},
       {IDC_CONTENT_CONTEXT_COPYLINKTEXT, 69},
       {IDC_CONTENT_CONTEXT_OPENLINKINPROFILE, 70},
       {IDC_OPEN_LINK_IN_PROFILE_FIRST, 71},
       {IDC_CONTENT_CONTEXT_GENERATEPASSWORD, 72},
       {IDC_SPELLCHECK_MULTI_LINGUAL, 73},
       {IDC_CONTENT_CONTEXT_OPEN_WITH1, 74},
       {IDC_CONTENT_CONTEXT_OPEN_WITH1 + 1, 75},
       {IDC_CONTENT_CONTEXT_OPEN_WITH1 + 2, 76},
       {IDC_CONTENT_CONTEXT_OPEN_WITH1 + 3, 77},
       {IDC_CONTENT_CONTEXT_OPEN_WITH1 + 4, 78},
       {IDC_CONTENT_CONTEXT_OPEN_WITH1 + 5, 79},
       {IDC_CONTENT_CONTEXT_OPEN_WITH1 + 6, 80},
       {IDC_CONTENT_CONTEXT_OPEN_WITH1 + 7, 81},
       {IDC_CONTENT_CONTEXT_OPEN_WITH1 + 8, 82},
       {IDC_CONTENT_CONTEXT_OPEN_WITH1 + 9, 83},
       {IDC_CONTENT_CONTEXT_OPEN_WITH1 + 10, 84},
       {IDC_CONTENT_CONTEXT_OPEN_WITH1 + 11, 85},
       {IDC_CONTENT_CONTEXT_OPEN_WITH1 + 12, 86},
       {IDC_CONTENT_CONTEXT_OPEN_WITH1 + 13, 87},
       {IDC_CONTENT_CONTEXT_EXIT_FULLSCREEN, 88},
       {IDC_CONTENT_CONTEXT_OPENLINKBOOKMARKAPP, 89},
       {IDC_CONTENT_CONTEXT_SHOWALLSAVEDPASSWORDS, 90},
       {IDC_CONTENT_CONTEXT_PICTUREINPICTURE, 91},
       {IDC_CONTENT_CONTEXT_EMOJI, 92},
       {IDC_CONTENT_CONTEXT_START_SMART_SELECTION_ACTION1, 93},
       {IDC_CONTENT_CONTEXT_START_SMART_SELECTION_ACTION1 + 1, 94},
       {IDC_CONTENT_CONTEXT_START_SMART_SELECTION_ACTION1 + 2, 95},
       {IDC_CONTENT_CONTEXT_START_SMART_SELECTION_ACTION1 + 3, 96},
       {IDC_CONTENT_CONTEXT_START_SMART_SELECTION_ACTION1 + 4, 97},
       {IDC_CONTENT_CONTEXT_LOOK_UP, 98},
       {IDC_CONTENT_CONTEXT_ACCESSIBILITY_LABELS_TOGGLE, 99},
       {IDC_CONTENT_CONTEXT_ACCESSIBILITY_LABELS_TOGGLE_ONCE, 100},
       {IDC_CONTENT_CONTEXT_ACCESSIBILITY_LABELS, 101},
       {IDC_SEND_TAB_TO_SELF, 102},
       // Removed: {IDC_CONTENT_CONTEXT_SHARING_SHARED_CLIPBOARD_SINGLE_DEVICE,
       // 108}, Removed:
       // {IDC_CONTENT_CONTEXT_SHARING_SHARED_CLIPBOARD_MULTIPLE_DEVICES, 109},
       {IDC_CONTENT_CONTEXT_GENERATE_QR_CODE, 110},
       // Removed: {IDC_CONTENT_CLIPBOARD_HISTORY_MENU, 111},
       {IDC_CONTENT_CONTEXT_COPYLINKTOTEXT, 112},
       {IDC_CONTENT_CONTEXT_SEARCHLENSFORIMAGE, 113},
       {IDC_CONTENT_CONTEXT_REMOVELINKTOTEXT, 114},
       {IDC_CONTENT_CONTEXT_LENS_REGION_SEARCH, 115},
       {IDC_CONTENT_CONTEXT_WEB_REGION_SEARCH, 116},
       {IDC_CONTENT_CONTEXT_RESHARELINKTOTEXT, 117},
       {IDC_CONTENT_CONTEXT_OPEN_IN_READING_MODE, 118},
       // Removed: {IDC_FOLLOW, 119},
       // Removed: {IDC_UNFOLLOW, 120},
       // Removed: {IDC_CONTENT_CONTEXT_AUTOFILL_CUSTOM_FIRST, 121},
       {IDC_CONTENT_CONTEXT_PARTIAL_TRANSLATE, 123},
       // Removed: {IDC_CONTENT_CONTEXT_ADD_A_NOTE, 124},
       {IDC_LIVE_CAPTION, 125},
       // Removed: {IDC_CONTENT_CONTEXT_PDF_OCR, 126},
       // Removed: {IDC_CONTENT_CONTEXT_PDF_OCR_ALWAYS, 127},
       // Removed: {IDC_CONTENT_CONTEXT_PDF_OCR_ONCE, 128},
       {IDC_CONTENT_CONTEXT_AUTOFILL_FEEDBACK, 129},
       // Removed: {IDC_CONTENT_CONTEXT_TRANSLATEIMAGEWITHWEB, 130},
       // Removed: {IDC_CONTENT_CONTEXT_TRANSLATEIMAGEWITHLENS, 131},
       {IDC_CONTENT_CONTEXT_COPYVIDEOFRAME, 132},
       {IDC_CONTENT_CONTEXT_SAVEPLUGINAS, 133},
       // Removed: {IDC_CONTENT_CONTEXT_AUTOFILL_FALLBACK_ADDRESS, 134},
       {IDC_CONTENT_CONTEXT_SEARCHWEBFORNEWTAB, 135},
       // Removed: {IDC_CONTENT_CONTEXT_ORCA, 136},
       // Removed: {IDC_CONTENT_CONTEXT_RUN_LAYOUT_EXTRACTION, 137},
       {IDC_CONTENT_PASTE_FROM_CLIPBOARD, 138},
       {IDC_CONTEXT_COMPOSE, 139},
       // Removed: {IDC_CONTENT_CONTEXT_AUTOFILL_FALLBACK_PAYMENTS, 140},
       {IDC_CONTENT_CONTEXT_SAVEVIDEOFRAMEAS, 141},
       {IDC_CONTENT_CONTEXT_SEARCHLENSFORVIDEOFRAME, 142},
       {IDC_CONTENT_CONTEXT_SEARCHWEBFORVIDEOFRAME, 143},
       // Removed: {IDC_CONTENT_CONTEXT_AUTOFILL_FALLBACK_PLUS_ADDRESS, 145},
       // Removed: {IDC_CONTENT_CONTEXT_AUTOFILL_FALLBACK_PASSWORDS, 146},
       {IDC_CONTENT_CONTEXT_AUTOFILL_FALLBACK_PASSWORDS_SELECT_PASSWORD, 147},
       {IDC_CONTENT_CONTEXT_AUTOFILL_FALLBACK_PASSWORDS_IMPORT_PASSWORDS, 148},
       {IDC_CONTENT_CONTEXT_AUTOFILL_FALLBACK_PASSWORDS_SUGGEST_PASSWORD, 149},
       // Removed:
       // {IDC_CONTENT_CONTEXT_AUTOFILL_FALLBACK_PASSWORDS_NO_SAVED_PASSWORDS,
       // 150},
       // Removed: {IDC_CONTENT_CONTEXT_AUTOFILL_PREDICTION_IMPROVEMENTS, 151},
       {IDC_CONTENT_CONTEXT_AUTOFILL_FALLBACK_PASSWORDS_USE_PASSKEY_FROM_ANOTHER_DEVICE,
        152},
       {IDC_CONTENT_CONTEXT_USE_PASSKEY_FROM_ANOTHER_DEVICE, 153},
       {IDC_CONTENT_CONTEXT_RELOAD_GLIC, 154},
       // Removed: {IDC_CONTENT_CONTEXT_CLOSE_GLIC, 155},
       {IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW, 156},
       {IDC_CONTENT_CONTEXT_GLICSHAREIMAGE, 157},
       {IDC_CONTENT_CONTEXT_ARCHIVE_GLIC, 158},
       // Removed: {IDC_CONTENT_CONTEXT_INSPECTELEMENT_WITH_GEMINI, 159},
       {IDC_CONTENT_CONTEXT_INSPECTELEMENT_WITH_DEVTOOLS, 160},
       // Removed: {IDC_CONTENT_CONTEXT_AUTOFILL_FALLBACK_AT_MEMORY, 161},
       {IDC_CONTENT_CONTEXT_GLIC, 162},
       {IDC_CONTENT_CONTEXT_VIDEO_FRAME, 163},
       {IDC_CONTENT_CONTEXT_LISTEN_TO_THIS_PAGE, 164},
       {IDC_CONTENT_CONTEXT_DICTATION, 165},
       {IDC_CONTENT_CONTEXT_ADD_LINK_TO_READING_LIST, 166},
       {IDC_SPELLCHECK_REMOVE_FROM_DICTIONARY, 167},
       {IDC_CONTENT_CONTEXT_SAVE_TO_MEMORY_BANKS, 168},
       {IDC_CONTENT_CONTEXT_OPENLINK_ISOLATED, 169},
       {IDC_CONTENT_CONTEXT_ASK_GOOGLE_ABOUT_THIS_PAGE, 170},
       {IDC_CONTENT_CONTEXT_CONTEXTUAL_TASKS_SUBMENU, 171},
       {IDC_CONTENT_CONTEXT_GLIC_SMART_SUGGESTION, 172},
       {IDC_CONTENT_CONTEXT_INDIGO, 173},
       {IDC_CONTENT_CONTEXT_BROWSE_MEMORY_BANKS, 174},
       // To add new items:
       //   - Add one more line above this comment block, using the UMA value
       //     from the line below this comment block.
       //   - Increment the UMA value in that latter line.
       //   - Add the new item to the RenderViewContextMenuItem enum in
       //     tools/metrics/histograms/metadata/ui/enums.xml.
       {kUmaMaxValueKey, 175}});
  // LINT.ThenChange(//tools/metrics/histograms/metadata/ui/enums.xml:RenderViewContextMenuItem)

  // LINT.IfChange(ContextMenuOptionDesktop)
  // These UMA values are for the ContextMenuOptionDesktop enum, used for
  // the ContextMenu.SelectedOptionDesktop histograms.
  static constexpr auto kSpecificMap = base::MakeFixedFlatMap<int, int>(
      {{IDC_CONTENT_CONTEXT_OPENLINKNEWTAB, 0},
       {IDC_CONTENT_CONTEXT_OPENLINKOFFTHERECORD, 1},
       {IDC_CONTENT_CONTEXT_COPYLINKLOCATION, 2},
       {IDC_CONTENT_CONTEXT_COPY, 3},
       {IDC_CONTENT_CONTEXT_SAVELINKAS, 4},
       {IDC_CONTENT_CONTEXT_SAVEIMAGEAS, 5},
       {IDC_CONTENT_CONTEXT_OPENIMAGENEWTAB, 6},
       {IDC_CONTENT_CONTEXT_COPYIMAGE, 7},
       {IDC_CONTENT_CONTEXT_COPYIMAGELOCATION, 8},
       {IDC_CONTENT_CONTEXT_SEARCHWEBFORIMAGE, 9},
       {IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW, 10},
       {IDC_PRINT, 11},
       {IDC_CONTENT_CONTEXT_SEARCHWEBFOR, 12},
       {IDC_CONTENT_CONTEXT_SAVEAVAS, 13},
       {IDC_SPELLCHECK_SUGGESTION_0, 14},
       {IDC_SPELLCHECK_ADD_TO_DICTIONARY, 15},
       {IDC_CONTENT_CONTEXT_SPELLING_TOGGLE, 16},
       {IDC_CONTENT_CONTEXT_CUT, 17},
       {IDC_CONTENT_CONTEXT_PASTE, 18},
       {IDC_CONTENT_CONTEXT_GOTOURL, 19},
       {IDC_CONTENT_CONTEXT_COPYLINKTOTEXT, 20},
       {IDC_CONTENT_CONTEXT_SEARCHLENSFORIMAGE, 21},
       {IDC_CONTENT_CONTEXT_LENS_REGION_SEARCH, 22},
       {IDC_CONTENT_CONTEXT_WEB_REGION_SEARCH, 23},
       {IDC_CONTENT_CONTEXT_RESHARELINKTOTEXT, 24},
       {IDC_OPEN_LINK_IN_PROFILE_FIRST, 25},
       // Removed: {IDC_CONTENT_CONTEXT_ADD_A_NOTE, 26},
       // Removed: {IDC_CONTENT_CONTEXT_TRANSLATEIMAGEWITHWEB, 27},
       // Removed: {IDC_CONTENT_CONTEXT_TRANSLATEIMAGEWITHLENS, 28},
       {IDC_CONTENT_CONTEXT_SEARCHWEBFORNEWTAB, 29},
       {IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW, 31},
       {IDC_CONTENT_CONTEXT_GLICSHAREIMAGE, 32},
       {IDC_SPELLCHECK_REMOVE_FROM_DICTIONARY, 33},
       {IDC_CONTENT_CONTEXT_OPENLINK_ISOLATED, 34},
       {IDC_CONTENT_CONTEXT_ASK_GOOGLE_ABOUT_THIS_PAGE, 35},
       {IDC_CONTENT_CONTEXT_INDIGO, 36},
       // To add new items:
       //   - Add one more line above this comment block, using the UMA value
       //     from the line below this comment block.
       //   - Increment the UMA value in that latter line.
       //   - Add the new item to the ContextMenuOptionDesktop enum in
       //     tools/metrics/histograms/metadata/ui/enums.xml.
       {kUmaMaxValueKey, 37}});
  // LINT.ThenChange(//tools/metrics/histograms/metadata/ui/enums.xml:ContextMenuOptionDesktop)

  switch (type) {
    case UmaEnumIdLookupType::GeneralEnumId: {
      auto it = kGeneralMap.find(key);
      return it != kGeneralMap.end() ? it->second : -1;
    }
    case UmaEnumIdLookupType::ContextSpecificEnumId: {
      auto it = kSpecificMap.find(key);
      return it != kSpecificMap.end() ? it->second : -1;
    }
  }
  NOTREACHED();
}

int GetUmaValueMax(UmaEnumIdLookupType type) {
  return UmaEnumForCommand(kUmaMaxValueKey, type);
}

// Collapses large ranges of ids before looking for UMA enum.
int CollapseCommandsForUMA(int id) {
  CHECK(!RenderViewContextMenu::IsContentCustomCommandId(id),
        base::NotFatalUntil::M163);
  CHECK(!ContextMenuMatcher::IsExtensionsCustomCommandId(id),
        base::NotFatalUntil::M163);

  if (id >= IDC_CONTENT_CONTEXT_PROTOCOL_HANDLER_FIRST &&
      id <= IDC_CONTENT_CONTEXT_PROTOCOL_HANDLER_LAST) {
    return IDC_CONTENT_CONTEXT_PROTOCOL_HANDLER_FIRST;
  }

  if (id >= IDC_SPELLCHECK_LANGUAGES_FIRST &&
      id <= IDC_SPELLCHECK_LANGUAGES_LAST) {
    return IDC_SPELLCHECK_LANGUAGES_FIRST;
  }

  if (id >= IDC_SPELLCHECK_SUGGESTION_0 &&
      id <= IDC_SPELLCHECK_SUGGESTION_LAST) {
    return IDC_SPELLCHECK_SUGGESTION_0;
  }

  if (id >= IDC_OPEN_LINK_IN_PROFILE_FIRST &&
      id <= IDC_OPEN_LINK_IN_PROFILE_LAST) {
    return IDC_OPEN_LINK_IN_PROFILE_FIRST;
  }

  return id;
}

// Returns UMA enum value for command specified by `id` or -1 if not found.
int FindUMAEnumValueForCommand(int id, UmaEnumIdLookupType type) {
  if (RenderViewContextMenu::IsContentCustomCommandId(id)) {
    return 0;
  }

  if (ContextMenuMatcher::IsExtensionsCustomCommandId(id)) {
    return 1;
  }

  id = CollapseCommandsForUMA(id);
  return UmaEnumForCommand(id, type);
}

// Returns true if the command id is for opening a link.
bool IsCommandForOpenLink(int id) {
  return id == IDC_CONTENT_CONTEXT_OPENLINKNEWTAB ||
         id == IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW ||
         id == IDC_CONTENT_CONTEXT_OPENLINKOFFTHERECORD ||
         id == IDC_CONTENT_CONTEXT_OPENLINK_ISOLATED ||
         id == IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW ||
         (id >= IDC_OPEN_LINK_IN_PROFILE_FIRST &&
          id <= IDC_OPEN_LINK_IN_PROFILE_LAST);
}

// Returns the preference of the profile represented by the |context|.
PrefService* GetPrefs(content::BrowserContext* context) {
  return user_prefs::UserPrefs::Get(context);
}

content::Referrer CreateReferrer(const GURL& url,
                                 const content::ContextMenuParams& params) {
  const GURL& referring_url = params.frame_url;
  return content::Referrer::SanitizeForRequest(
      url,
      content::Referrer(referring_url.GetAsReferrer(), params.referrer_policy));
}

content::WebContents* GetWebContentsToUse(
    content::RenderFrameHost* render_frame_host) {
#if BUILDFLAG(ENABLE_EXTENSIONS)
  // If we're viewing in a MimeHandlerViewGuest, use its embedder WebContents.
  auto* guest_view =
      extensions::MimeHandlerViewGuest::FromRenderFrameHost(render_frame_host);
  if (guest_view) {
    return guest_view->embedder_web_contents();
  }
#endif
  return content::WebContents::FromRenderFrameHost(render_frame_host);
}

bool g_custom_id_ranges_initialized = false;

#if !BUILDFLAG(IS_CHROMEOS)
void AddAvatarToLastMenuItem(const gfx::Image& icon,
                             ui::SimpleMenuModel* menu) {
  // Don't try to scale too small icons.
  if (icon.Width() < 16 || icon.Height() < 16) {
    return;
  }
  int target_dip_width = icon.Width();
  int target_dip_height = icon.Height();
  gfx::CalculateFaviconTargetSize(&target_dip_width, &target_dip_height);
  gfx::Image sized_icon = profiles::GetSizedAvatarIcon(
      icon, target_dip_width, target_dip_height, profiles::SHAPE_CIRCLE);
  menu->SetIcon(menu->GetItemCount() - 1,
                ui::ImageModel::FromImage(sized_icon));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

void OnBrowserCreated(const GURL& link_url,
                      url::Origin initiator_origin,
                      BrowserWindowInterface* browser) {
  if (!browser) {
    // TODO(crbug.com/40242414): Make sure we do something or log an error if
    // opening a browser window was not possible.
    return;
  }

  NavigateParams nav_params(
      browser, link_url,
      /* |ui::PAGE_TRANSITION_TYPED| is used rather than
         |ui::PAGE_TRANSITION_LINK| since this ultimately opens the link in
         another browser. This parameter is used within the tab strip model of
         the browser it opens in implying a link from the active tab in the
         destination browser which is not correct. */
      ui::PAGE_TRANSITION_TYPED);
  nav_params.initiator_origin = initiator_origin;
  nav_params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  // We are opening the link across profiles, so sending the referer
  // header is a privacy risk.
  nav_params.referrer = content::Referrer();
  nav_params.window_action = NavigateParams::WindowAction::kShowWindow;
  if (auto navigation_handle = Navigate(&nav_params)) {
    page_load_metrics::NavigationInitiatorHolder::CreateForNavigationHandle(
        *navigation_handle, chrome_navigation_initiator::kContextMenuOpenLink);
  }
}

bool DoesFormControlTypeSupportEmoji(
    blink::mojom::FormControlType form_control_type) {
  switch (form_control_type) {
    case blink::mojom::FormControlType::kInputEmail:
    case blink::mojom::FormControlType::kInputPassword:
    case blink::mojom::FormControlType::kInputSearch:
    case blink::mojom::FormControlType::kInputText:
    case blink::mojom::FormControlType::kInputUrl:
    case blink::mojom::FormControlType::kTextArea:
      return true;
    default:
      return false;
  }
}

#if BUILDFLAG(IS_CHROMEOS)
// If the link points to a system web app (in |profile|), return its type.
// Otherwise nullopt.
std::optional<ash::SystemWebAppType> GetLinkSystemAppType(Profile* profile,
                                                          const GURL& url) {
  std::optional<webapps::AppId> link_app_id =
      web_app::FindInstalledAppWithUrlInScope(profile, url);

  if (!link_app_id) {
    return std::nullopt;
  }

  return ash::GetSystemWebAppTypeForAppId(profile, *link_app_id);
}

bool IsCaptivePortalProfile(Profile* profile) {
  return profile->IsOffTheRecord() &&
         profile->GetOTRProfileID().IsCaptivePortal();
}
#endif  // BUILDFLAG(IS_CHROMEOS)

bool IsFrameInPdfViewer(content::RenderFrameHost* rfh) {
  if (!rfh) {
    return false;
  }

  if (IsPdfExtensionOrigin(rfh->GetLastCommittedOrigin())) {
    return true;
  }

  content::RenderFrameHost* parent_rfh = rfh->GetParent();
  return parent_rfh &&
         IsPdfExtensionOrigin(parent_rfh->GetLastCommittedOrigin());
}

BrowserWindowInterface* FindNormalBrowser(const Profile* profile) {
  BrowserWindowInterface* normal_browser = nullptr;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* browser) {
        if (browser->GetType() == BrowserWindowInterface::TYPE_NORMAL &&
            browser->GetProfile() == profile) {
          normal_browser = browser;
          return false;  // stop iterating
        }
        return true;  // continue iterating
      });
  return normal_browser;
}

#if BUILDFLAG(ENABLE_PDF)
// Returns true if the PDF viewer is handling the save, false otherwise.
bool MaybePdfViewerHandlesSave(RenderFrameHost* frame_host) {
  if (!IsFrameInPdfViewer(frame_host)) {
    return false;
  }

  // Get the PDF embedder host, either from the PDF extension host or from the
  // PDF content host.
  // If `frame_host` is the PDF extension host, then the parent host is the
  // embedder host. Otherwise, `frame_host` is the PDF content host.
  RenderFrameHost* embedder_host =
      IsPdfExtensionOrigin(frame_host->GetLastCommittedOrigin())
          ? frame_host->GetParent()
          : pdf_frame_util::GetEmbedderHost(frame_host);
  CHECK(embedder_host);

  return pdf_extension_util::MaybeDispatchSaveEvent(embedder_host);
}
#endif  // BUILDFLAG(ENABLE_PDF)

bool IsLensOptionEnteredThroughKeyboard(int event_flags) {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  // This check must be done inside the BUILDFLAG block because
  // GetMenuSourceType is only available in this case.
  return ui::GetMenuSourceType(event_flags) ==
         ui::mojom::MenuSourceType::kKeyboard;
#else
  return false;
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)
}

bool IsAnyGlicWebContents(const RenderViewContextMenu* menu) {
  return glic::GlicEnabling::IsEnabledByGlobalCriteria() &&
         glic::IsAnyGlicWebContents(menu->GetWebContents());
}

bool IsPageContextEligible(content::WebContents* web_contents) {
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents);
  tabs::PageContextEligibilityHelper* helper =
      tab ? tabs::PageContextEligibilityHelper::From(tab) : nullptr;
  return helper &&
         helper->IsPageContextEligible() ==
             optimization_guide::PageContextEligibilityStatus::kEligible;
}

bool IsPrintPreviewContent(const GURL& current_url) {
#if BUILDFLAG(ENABLE_PRINT_PREVIEW)
  return printing::PrintPreviewDialogController::IsPrintPreviewContentURL(
      current_url);
#else
  return false;
#endif
}

#if !BUILDFLAG(IS_ANDROID)
std::pair<int, const gfx::VectorIcon*> GetOpenLinkInSplitStringAndIcon(
    tabs::TabInterface* tab,
    BrowserWindowInterface* const browser) {
  int string_id = IDS_CONTENT_CONTEXT_OPENLINKSPLITVIEW;
  const gfx::VectorIcon* icon = &(
      features::IsRoundedIconsEnabled() ? kSplitSceneIcon : kSplitSceneOldIcon);
  if (tab && tab->IsSplit()) {
    split_tabs::SplitTabData* split_data =
        browser->GetTabStripModel()->GetSplitData(tab->GetSplit().value());
    switch (split_data->visual_data()->split_layout()) {
      case split_tabs::SplitTabLayout::kSideBySide:
        if (split_data->ListTabs()[base::i18n::IsRTL() ? 1 : 0] == tab) {
          string_id = IDS_CONTENT_CONTEXT_OPENLINKRIGHTVIEW;
          icon = &(features::IsRoundedIconsEnabled() ? kSplitSceneRightIcon
                                                     : kSplitSceneRightOldIcon);
        } else {
          string_id = IDS_CONTENT_CONTEXT_OPENLINKLEFTVIEW;
          icon = &(features::IsRoundedIconsEnabled() ? kSplitSceneLeftIcon
                                                     : kSplitSceneLeftOldIcon);
        }
        break;
      case split_tabs::SplitTabLayout::kStacked:
        if (split_data->ListTabs()[0] == tab) {
          string_id = IDS_CONTENT_CONTEXT_OPENLINKBOTTOMVIEW;
          icon = &(features::IsRoundedIconsEnabled() ? kSplitSceneDownIcon
                                                     : kSplitSceneDownOldIcon);
        } else {
          string_id = IDS_CONTENT_CONTEXT_OPENLINKTOPVIEW;
          icon = &(features::IsRoundedIconsEnabled() ? kSplitSceneUpIcon
                                                     : kSplitSceneUpOldIcon);
        }
        break;
      default:
        NOTREACHED();
    }
  }
  return {string_id, icon};
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Resolves a blink::FrameToken from a renderer process to its corresponding
// RenderFrameHost. Handles both same-process (LocalFrameToken) and
// cross-process OOPIF (RemoteFrameToken) subframes.
content::RenderFrameHost* GetRenderFrameHostForFrameToken(
    content::ChildProcessId process_id,
    const blink::FrameToken& frame_token) {
  if (frame_token.Is<blink::LocalFrameToken>()) {
    return content::RenderFrameHost::FromFrameToken(
        content::GlobalRenderFrameHostToken(
            process_id, frame_token.GetAs<blink::LocalFrameToken>()));
  }
  if (frame_token.Is<blink::RemoteFrameToken>()) {
    return content::RenderFrameHost::FromPlaceholderToken(
        process_id.GetUnsafeValue(),
        frame_token.GetAs<blink::RemoteFrameToken>());
  }
  return nullptr;
}

bool HasSearchProviderItem(const ui::SimpleMenuModel& menu_model) {
  return menu_model.GetIndexOfCommandId(IDC_CONTENT_CONTEXT_SEARCHWEBFOR)
             .has_value() ||
         menu_model.GetIndexOfCommandId(IDC_CONTENT_CONTEXT_GOTOURL)
             .has_value();
}

}  // namespace

// static
bool RenderViewContextMenu::IsDevToolsURL(const GURL& url) {
  return url.SchemeIs(content::kChromeDevToolsScheme);
}

// static
void RenderViewContextMenu::AddSpellCheckServiceItem(ui::SimpleMenuModel* menu,
                                                     bool is_checked) {
  if (is_checked) {
    menu->AddCheckItemWithStringId(IDC_CONTENT_CONTEXT_SPELLING_TOGGLE,
                                   IDS_CONTENT_CONTEXT_SPELLING_ASK_GOOGLE);
  } else {
    menu->AddItemWithStringId(IDC_CONTENT_CONTEXT_SPELLING_TOGGLE,
                              IDS_CONTENT_CONTEXT_SPELLING_ASK_GOOGLE);
  }
}

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(RenderViewContextMenu,
                                      kExitFullscreenMenuItem);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(RenderViewContextMenu, kComposeMenuItem);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(RenderViewContextMenu,
                                      kGlicReloadMenuItem);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(RenderViewContextMenu,
                                      kGlicArchiveConversationMenuItem);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(RenderViewContextMenu,
                                      kGlicShareImageMenuItem);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(RenderViewContextMenu,
                                      kOpenLinkInSplitMenuItem);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(RenderViewContextMenu, kRegionSearchItem);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(RenderViewContextMenu,
                                      kAskGoogleAboutThisPageItem);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(RenderViewContextMenu,
                                      kContextualTasksSubmenuItem);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(RenderViewContextMenu,
                                      kSearchForImageItem);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(RenderViewContextMenu,
                                      kSearchForTextItem);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(RenderViewContextMenu,
                                      kSearchForVideoFrameItem);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(RenderViewContextMenu,
                                      kVideoFrameSubmenuItem);

RenderViewContextMenu::RenderViewContextMenu(
    content::RenderFrameHost& render_frame_host,
    const content::ContextMenuParams& params,
    bool is_paste_enabled,
    bool is_paste_and_match_style_enabled)
    : RenderViewContextMenuBase(render_frame_host, params),
      extension_items_(
          browser_context_,
          this,
          &menu_model_,
          base::BindRepeating(
              extensions::context_menu_helpers::MenuItemMatchesParams,
              params_)),
      current_url_(render_frame_host.GetLastCommittedURL()),
      main_frame_url_(render_frame_host.GetMainFrame()->GetLastCommittedURL()),
      profile_link_submenu_model_(this),
      multiple_profiles_open_(false),
      protocol_handler_submenu_model_(this),
      protocol_handler_registry_(
          ProtocolHandlerRegistryFactory::GetForBrowserContext(GetProfile())),
      inspect_submenu_model_(this),
      contextual_tasks_submenu_model_(this),
      video_frame_submenu_model_(this),
      accessibility_labels_submenu_model_(this),
      embedder_web_contents_(GetWebContentsToUse(&render_frame_host)),
      autofill_context_menu_manager_(this, &menu_model_),
      is_paste_enabled_(is_paste_enabled),
      is_paste_and_match_style_enabled_(is_paste_and_match_style_enabled),
      source_document_at_menu_open_(render_frame_host.GetWeakDocumentPtr())
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
      ,
      is_source_pdf_process_(render_frame_host.GetProcess()->IsPdf())
#endif
{
  if (!g_custom_id_ranges_initialized) {
    g_custom_id_ranges_initialized = true;
    SetContentCustomCommandIdRange(IDC_CONTENT_CONTEXT_CUSTOM_FIRST,
                                   IDC_CONTENT_CONTEXT_CUSTOM_LAST);
  }
  set_content_type(
      ContextMenuContentTypeFactory::Create(&render_frame_host, params));

#if BUILDFLAG(IS_CHROMEOS)
  web_app::AppBrowserController* app_controller =
      GetBrowser() ? web_app::AppBrowserController::From(GetBrowser())
                   : nullptr;
  system_app_ = app_controller ? app_controller->system_app() : nullptr;
#endif  // BUILDFLAG(IS_CHROMEOS)

  observers_.AddObserver(&autofill_context_menu_manager_);
}

RenderViewContextMenu::~RenderViewContextMenu() = default;

void RenderViewContextMenu::MenuClosed(ui::SimpleMenuModel* source) {
  if (source == &menu_model_) {
    if (glic_item_shown_) {
      RecordGlicWebContentsContextMenuResult(
          GetProfile(), GetGlicWebContentsContextToken(params_),
          glic_item_executed_);
    }
    if (glic_share_image_item_shown_) {
      RecordGlicWebContentsContextMenuResult(GetProfile(), "Image",
                                             glic_share_image_item_executed_);
    }
    glic_item_shown_ = false;
    glic_item_executed_ = false;
    glic_share_image_item_shown_ = false;
    glic_share_image_item_executed_ = false;
  }
  RenderViewContextMenuBase::MenuClosed(source);
}

// Menu construction functions -------------------------------------------------

#if BUILDFLAG(ENABLE_EXTENSIONS)
void RenderViewContextMenu::AppendCurrentExtensionItems() {
  // Avoid appending extension related items when |extension| is null.
  // For Panel, this happens when the panel is navigated to a url outside of the
  // extension's package.
  const Extension* extension = GetExtension();
  extensions::WebViewGuest* web_view_guest =
      extensions::WebViewGuest::FromRenderFrameHost(
          content::RenderFrameHost::FromID(render_process_id_,
                                           render_frame_id_));
  MenuItem::ExtensionKey key;
  std::u16string title;
  if (web_view_guest) {
    const std::string& extension_id =
        extension ? extension->id() : std::string();
    title = extension ? base::UTF8ToUTF16(extension->name())
                      : web_view_guest->owner_web_contents()->GetTitle();
    key = MenuItem::ExtensionKey(
        extension_id,
        web_view_guest->owner_rfh()->GetProcess()->GetDeprecatedID(),
        web_view_guest->owner_rfh()->GetRoutingID(),
        web_view_guest->view_instance_id());
  } else {
    key = MenuItem::ExtensionKey(extension->id());
  }

  // Only add extension items from this extension.
  int index = 0;
  extension_items_.AppendExtensionItems(key, PrintableSelectionText(), &index,
                                        /*is_action_menu=*/false, title);
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

std::u16string RenderViewContextMenu::FormatURLForClipboard(const GURL& url) {
  CHECK(url.is_valid(), base::NotFatalUntil::M163);

  GURL url_to_format = url;
  url_formatter::FormatUrlTypes format_types;
  base::UnescapeRule::Type unescape_rules;
  if (url.SchemeIs(url::kMailToScheme)) {
    GURL::Replacements replacements;
    replacements.ClearQuery();
    url_to_format = url.ReplaceComponents(replacements);
    format_types = url_formatter::kFormatUrlOmitMailToScheme;
    unescape_rules =
        base::UnescapeRule::PATH_SEPARATORS |
        base::UnescapeRule::URL_SPECIAL_CHARS_EXCEPT_PATH_SEPARATORS;
  } else {
    format_types = url_formatter::kFormatUrlOmitNothing;
    unescape_rules = base::UnescapeRule::NONE;
  }

  return url_formatter::FormatUrl(url_to_format, format_types, unescape_rules,
                                  nullptr, nullptr, nullptr);
}

void RenderViewContextMenu::WriteURLToClipboard(const GURL& url, int id) {
  if (!url.is_valid()) {
    return;
  }

  ui::ScopedClipboardWriter scw(
      ui::ClipboardBuffer::kCopyPaste,
      CreateDataEndpoint(/*notify_if_restricted=*/true));
  scw.SetDataSourceURL(main_frame_url_, current_url_);
  scw.WriteText(FormatURLForClipboard(url));

#if !BUILDFLAG(IS_ANDROID)
  if (id == IDC_CONTENT_CONTEXT_COPYLINKLOCATION) {
    auto* const toast_controller = GetToastController();
    if (toast_controller) {
      ToastParams params(ToastId::kLinkCopied);
      params.body_string_cardinality_param = 1;
      toast_controller->MaybeShowToast(std::move(params));
    }
  }
#endif
}

void RenderViewContextMenu::IssuePreconnectionToUrl(
    const std::string& anonymization_key_url,
    const std::string& preconnect_url) {
  Profile* profile = Profile::FromBrowserContext(browser_context_);
  if (prefetch::IsSomePreloadingEnabled(*profile->GetPrefs()) !=
      content::PreloadingEligibility::kEligible) {
    return;
  }

  auto* loading_predictor =
      predictors::LoadingPredictorFactory::GetForProfile(profile);
  if (!loading_predictor) {
    return;
  }

  GURL anonymization_key_gurl(anonymization_key_url);
  net::SchemefulSite anonymization_key_schemeful_site(anonymization_key_gurl);
  auto network_anonymization_key =
      net::NetworkAnonymizationKey::CreateCrossSite(
          std::move(anonymization_key_schemeful_site));
  loading_predictor->PreconnectURLIfAllowed(
      GURL(preconnect_url), /*allow_credentials=*/true,
      network_anonymization_key, network::GetNoOpNetworkRestrictionsId());
}

ui::IsNewFeatureAtValue RenderViewContextMenu::GetIsNewFeatureAtValue(
    const std::string& feature_name) const {
  Profile* profile = Profile::FromBrowserContext(browser_context_);
  UserEducationService* user_education_service =
      UserEducationServiceFactory::GetForBrowserContext(profile);
  if (!user_education_service ||
      !user_education_service->new_badge_registry()) {
    return ui::IsNewFeatureAtValue();
  }
  auto& feature_data =
      user_education_service->new_badge_registry()->feature_data();
  for (const auto& [feature, spec] : feature_data) {
    if (feature_name == feature->name) {
      return UserEducationService::MaybeShowNewBadge(browser_context_,
                                                     *feature);
    }
  }
  return ui::IsNewFeatureAtValue();
}

bool RenderViewContextMenu::IsInProgressiveWebApp() const {
  const BrowserWindowInterface* browser = GetBrowser();
  return browser &&
         (browser->GetType() == BrowserWindowInterface::TYPE_APP ||
          browser->GetType() == BrowserWindowInterface::TYPE_APP_POPUP);
}

void RenderViewContextMenu::InitMenu() {
  RenderViewContextMenuBase::InitMenu();

  MaybeAppendGlicSmartSuggestionItem();

  const bool use_simplified_menu_for_text_selection =
      ShouldUseSimplifiedTextSelection();

  bool took_simplified_page_items_path = false;
  if (content_type_->SupportsGroup(ContextMenuContentType::ITEM_GROUP_PAGE)) {
    took_simplified_page_items_path = features::IsMenuSimplificationEnabled() &&
                                      params_.selection_text.empty() &&
                                      !params_.is_editable;
    AppendPageItems();
  }

  if (content_type_->SupportsGroup(ContextMenuContentType::ITEM_GROUP_LINK)) {
    AppendLinkItems();
    if (params_.media_type != ContextMenuDataMediaType::kNone) {
      menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
    }
  } else {
    // Add "Copy Link Address" menu option for Glic Multi instance. Link
    // options are not supported by default (since Glic uses WebView's context
    // menu).
    if (IsAnyGlicWebContents(this) && !params_.link_url.is_empty()) {
      AppendCopyLinkLocationItem();
      menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
    }
  }

  bool media_image = content_type_->SupportsGroup(
      ContextMenuContentType::ITEM_GROUP_MEDIA_IMAGE);
  if (media_image) {
    AppendImageItems();
  }

  if (features::IsMenuSimplificationEnabled()) {
    if (!took_simplified_page_items_path) {
      AppendLensGeminiSection();
    }
  } else {
    const bool glic_below_search =
        base::FeatureList::IsEnabled(features::kGlicContextMenuBelowSearch);
    if (!glic_below_search &&
        content_type_->SupportsGroup(
            ContextMenuContentType::ITEM_GROUP_GLICSHAREIMAGE)) {
      AppendGlicShareImageItem();
    }

    if (content_type_->SupportsGroup(
            ContextMenuContentType::ITEM_GROUP_SEARCHWEBFORIMAGE)) {
      AppendSearchWebForImageItems();
    }

    if (glic_below_search &&
        content_type_->SupportsGroup(
            ContextMenuContentType::ITEM_GROUP_GLICSHAREIMAGE)) {
      AppendGlicShareImageItem();
    }

    if (media_image) {
      AppendIndigoItem();
    }
  }

  if (content_type_->SupportsGroup(
          ContextMenuContentType::ITEM_GROUP_MEDIA_VIDEO)) {
    AppendVideoItems();
  }

  if (content_type_->SupportsGroup(
          ContextMenuContentType::ITEM_GROUP_MEDIA_AUDIO)) {
    AppendAudioItems();
  }

  if (content_type_->SupportsGroup(
          ContextMenuContentType::ITEM_GROUP_MEDIA_CANVAS)) {
    AppendCanvasItems();
  }

  if (content_type_->SupportsGroup(
          ContextMenuContentType::ITEM_GROUP_MEDIA_PLUGIN)) {
    AppendPluginItems();
  }

  // ITEM_GROUP_MEDIA_FILE has no specific items.

  bool editable =
      content_type_->SupportsGroup(ContextMenuContentType::ITEM_GROUP_EDITABLE);

  if (editable) {
    AppendSpellingAndSearchSuggestionItems();
  }

  if (content_type_->SupportsGroup(
          ContextMenuContentType::ITEM_GROUP_AUTOFILL)) {
    // Add a separator if the previous item is not already a separator.
    size_t count = menu_model_.GetItemCount();
    if (features::IsMenuSimplificationEnabled() && count > 0 &&
        menu_model_.GetTypeAt(count - 1) != ui::MenuModel::TYPE_SEPARATOR) {
      menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
    }
    autofill_context_menu_manager_.AppendItems();
  }

  if (editable) {
    AppendOtherEditableItems();
  }

  AppendGlicItems();

  if (use_simplified_menu_for_text_selection &&
      !(params_.has_image_contents && !params_.link_url.is_empty())) {
    AppendRevisedTextSelectionSection();
  } else if (content_type_->SupportsGroup(
                 ContextMenuContentType::ITEM_GROUP_COPY)) {
    CHECK(!editable, base::NotFatalUntil::M163);
    AppendCopyItem();
    AppendLinkToTextItems();
  }

  if (content_type_->SupportsGroup(
          ContextMenuContentType::ITEM_GROUP_EXISTING_LINK_TO_TEXT)) {
    AppendLinkToTextItems();
  }

  if (!content_type_->SupportsGroup(ContextMenuContentType::ITEM_GROUP_LINK)) {
    AppendSharingItems();
  }

  bool show_glic = !params_.selection_text.empty() &&
                   !use_simplified_menu_for_text_selection;

  const bool glic_below_search =
      base::FeatureList::IsEnabled(features::kGlicContextMenuBelowSearch);

  if (show_glic && !glic_below_search) {
    MaybeAppendOpenGlicItem(/*add_separator=*/false);
  }

  if (!use_simplified_menu_for_text_selection &&
      !(features::IsMenuSimplificationEnabled() && editable) &&
      content_type_->SupportsGroup(
          ContextMenuContentType::ITEM_GROUP_SEARCH_PROVIDER) &&
      params_.misspelled_word.empty() &&
      (params_.page_url != GetGooglePasswordManagerSubPageURLStr() &&
       params_.page_url != chrome::kChromeUIPasswordManagerCheckupURL &&
       params_.page_url != chrome::kChromeUIPasswordManagerSettingsURL)) {
    AppendSearchProvider();
  }

  if (show_glic && glic_below_search) {
    MaybeAppendOpenGlicItem(/*add_separator=*/false);
  }

  if (!use_simplified_menu_for_text_selection &&
      !params_.selection_text.empty()) {
    AppendSaveToMemoryBanksItem();
  }

  if (!use_simplified_menu_for_text_selection && !media_image &&
      !(features::IsMenuSimplificationEnabled() && editable) &&
      content_type_->SupportsGroup(ContextMenuContentType::ITEM_GROUP_PRINT)) {
    AppendPrintItem();
  } else if (IsAnyGlicWebContents(this)) {
    AppendPrintItem();
  }

  // ITEM_GROUP_SMART_SELECTION is for selected text that is not a link.
  if (content_type_->SupportsGroup(
          ContextMenuContentType::ITEM_GROUP_SMART_SELECTION) &&
      !content_type_->SupportsGroup(ContextMenuContentType::ITEM_GROUP_PAGE)) {
    if (!use_simplified_menu_for_text_selection) {
      AppendReadAnythingItem();
    }
  }

  // Partial Translate is not supported on ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS)
  if (content_type_->SupportsGroup(
          ContextMenuContentType::ITEM_GROUP_PARTIAL_TRANSLATE) &&
      !features::IsMenuSimplificationEnabled()) {
    AppendTranslateOrPartialTranslateItem();
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)

  // Spell check, language settings, and writing direction.
  if (editable && params_.misspelled_word.empty()) {
    menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);

    // Spell check and language settings are not supported by media plugins.
    if (!content_type_->SupportsGroup(
            ContextMenuContentType::ITEM_GROUP_MEDIA_PLUGIN)) {
      AppendLanguageSettings();
    }

    // Only append writing direction options if they are supported by
    // the focused element (HTML text fields or editable plugins).
    if ((params_.writing_direction_default &
         blink::ContextMenuData::kCheckableMenuItemEnabled) ||
        (params_.writing_direction_left_to_right &
         blink::ContextMenuData::kCheckableMenuItemEnabled) ||
        (params_.writing_direction_right_to_left &
         blink::ContextMenuData::kCheckableMenuItemEnabled)) {
      AppendPlatformEditableItems();
    }
  }

  if (content_type_->SupportsGroup(
          ContextMenuContentType::ITEM_GROUP_MEDIA_PLUGIN)) {
    AppendRotationItems();
  }

  bool supports_smart_text_selection = false;
#if BUILDFLAG(IS_CHROMEOS)
  if (content_type_->SupportsGroup(
          ContextMenuContentType::ITEM_GROUP_SMART_SELECTION)) {
    supports_smart_text_selection =
        arc::IsArcPlayStoreEnabledForProfile(GetProfile());
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
  if (supports_smart_text_selection) {
    AppendSmartSelectionActionItems();
  }

  extension_items_.set_smart_text_selection_enabled(
      supports_smart_text_selection);

  if (content_type_->SupportsGroup(
          ContextMenuContentType::ITEM_GROUP_ALL_EXTENSION)) {
    CHECK(!content_type_->SupportsGroup(
              ContextMenuContentType::ITEM_GROUP_CURRENT_EXTENSION),
          base::NotFatalUntil::M163);
    extensions::context_menu_helpers::PopulateExtensionItems(
        browser_context_, params_, extension_items_);
  }

  if (content_type_->SupportsGroup(
          ContextMenuContentType::ITEM_GROUP_CURRENT_EXTENSION)) {
    CHECK(!content_type_->SupportsGroup(
              ContextMenuContentType::ITEM_GROUP_ALL_EXTENSION),
          base::NotFatalUntil::M163);
    AppendCurrentExtensionItems();
  }

  // Accessibility label items are appended to all menus (with the exception of
  // within the dev tools and PDF Viewer) when a screen reader is enabled. It
  // can be difficult to open a specific context menu with a screen reader, so
  // this is a UX approved solution.
  bool added_accessibility_labels_items = false;
  if (!IsDevToolsURL(params_.page_url) &&
      !IsFrameInPdfViewer(GetRenderFrameHost())) {
    added_accessibility_labels_items = AppendAccessibilityLabelsItems();
  }

  if (content_type_->SupportsGroup(
          ContextMenuContentType::ITEM_GROUP_DEVELOPER)) {
    AppendDeveloperItems();
  }

  if (content_type_->SupportsGroup(
          ContextMenuContentType::ITEM_GROUP_DEVTOOLS_UNPACKED_EXT)) {
    AppendDevtoolsForUnpackedExtensions();
  }

  if (content_type_->SupportsGroup(
          ContextMenuContentType::ITEM_GROUP_PRINT_PREVIEW)) {
    AppendPrintPreviewItems();
  }

  // Remove any redundant trailing separator.
  size_t count = menu_model_.GetItemCount();
  if (count > 0 &&
      menu_model_.GetTypeAt(count - 1) == ui::MenuModel::TYPE_SEPARATOR) {
    menu_model_.RemoveItemAt(count - 1);
  }

  // If there is only one item and it is the Accessibility labels item, remove
  // it. We only show this item when it is not the only item.
  // Note that the separator added in AppendAccessibilityLabelsItems will not
  // actually be added if this is the first item in the list, so we don't need
  // to check for or remove the initial separator.
  if (added_accessibility_labels_items && menu_model_.GetItemCount() == 1) {
    menu_model_.RemoveItemAt(0);
  }

  // Always add read write cards UI last, as it is rendered next to the context
  // menu, meaning that each menu item added/removed in this function will cause
  // it to visibly jump on the screen (see b/173569669).
  AppendReadWriteCardItems();

  // If the autofill popup is shown the context menu could
  // overlap with the autofill popup, therefore we hide the autofill popup.
  content::WebContents* web_contents = GetWebContents();
  autofill::AutofillClient* autofill_client =
      autofill::ContentAutofillClient::FromWebContents(web_contents);
  if (autofill_client) {
    autofill_client->HideSuggestions(
        autofill::SuggestionHidingReason::kContextMenuOpened,
        /*product=*/std::nullopt);
  }

  if (auto* selection_observer = glic::GlicSelectionObserver::From(
          tabs::TabInterface::MaybeGetFromContents(web_contents))) {
    selection_observer->DismissUI(
        glic::GlicSelectionObserver::DismissReason::kExternal);
  }

  if (features::IsReadAnythingMenuShuffleExperimentEnabled() &&
      features::GetReadAnythingMenuShuffleExperimentGroup() ==
          features::ReadAnythingMenuShuffleExperimentGroup::kPlaceAtBottom &&
      content_type_->SupportsGroup(ContextMenuContentType::ITEM_GROUP_PAGE)) {
    if (!use_simplified_menu_for_text_selection &&
        !took_simplified_page_items_path) {
      AppendReadAnythingItem();
    }
  }
}

Profile* RenderViewContextMenu::GetProfile() const {
  return Profile::FromBrowserContext(browser_context_);
}

int RenderViewContextMenu::GetSearchForImageIdc() const {
  return lens::IsDefaultSearchProviderGoogleForLens(GetProfile())
             ? IDC_CONTENT_CONTEXT_SEARCHLENSFORIMAGE
             : IDC_CONTENT_CONTEXT_SEARCHWEBFORIMAGE;
}

int RenderViewContextMenu::GetRegionSearchIdc() const {
  return lens::IsDefaultSearchProviderGoogleForLens(GetProfile())
             ? IDC_CONTENT_CONTEXT_LENS_REGION_SEARCH
             : IDC_CONTENT_CONTEXT_WEB_REGION_SEARCH;
}

int RenderViewContextMenu::GetSearchForVideoFrameIdc() const {
  return lens::IsDefaultSearchProviderGoogleForLens(GetProfile())
             ? IDC_CONTENT_CONTEXT_SEARCHLENSFORVIDEOFRAME
             : IDC_CONTENT_CONTEXT_SEARCHWEBFORVIDEOFRAME;
}

const TemplateURL* RenderViewContextMenu::GetImageSearchProvider() const {
  if (!GetBrowser()) {
    return nullptr;
  }

  // TODO(b/266624865): Image Search items do not function correctly when
  // |GetBrowser| returns nullptr, as is the case for a context menu in the
  // side panel, so for now we do not append image items in that case.
  // TODO(nguyenbryan): Refactor to use lens_region_search_helper.cc after PDF
  // support is cleaned up.
  auto* service = TemplateURLServiceFactory::GetForProfile(GetProfile());
  if (!service) {
    return nullptr;
  }

  const TemplateURL* provider = service->GetDefaultSearchProvider();
  if (!provider) {
    return nullptr;
  }

  if (!provider->IsImageURLValid(service->search_terms_data())) {
    return nullptr;
  }

  return provider;
}

std::u16string RenderViewContextMenu::GetImageSearchProviderName(
    const TemplateURL* provider) const {
  if (lens::IsDefaultSearchProviderGoogleForLens(GetProfile())) {
    // The image search branding label should always be 'Google'.
    return provider->short_name();
  }

  // image_search_branding_label() returns the provider short name if no
  // image_search_branding_label is set.
  return provider->image_search_branding_label();
}

void RenderViewContextMenu::RecordUsedItem(int id) {
  // Log general ID.

  int enum_id =
      FindUMAEnumValueForCommand(id, UmaEnumIdLookupType::GeneralEnumId);
  if (enum_id == -1) {
    NOTREACHED() << "Update UmaEnumForCommand(). Unhandled IDC: " << id;
  }

  UMA_HISTOGRAM_EXACT_LINEAR(
      "RenderViewContextMenu.Used", enum_id,
      GetUmaValueMax(UmaEnumIdLookupType::GeneralEnumId));

  // Log a user action for the SEARCHWEBFOR case. This value is used as part of
  // a high-level guiding metric, which is being migrated to user actions.
  if (id == IDC_CONTENT_CONTEXT_SEARCHWEBFOR) {
    base::RecordAction(base::UserMetricsAction(
        "RenderViewContextMenu.Used.IDC_CONTENT_CONTEXT_SEARCHWEBFOR"));
    base::i18n::BreakIterator break_iter(params_.selection_text,
                                         base::i18n::BreakIterator::BREAK_WORD);
    if (break_iter.Init()) {
      int word_count = 0;
      while (break_iter.Advance()) {
        if (break_iter.IsWord()) {
          word_count++;
        }
      }
      base::UmaHistogramCounts1000(
          "RenderViewContextMenu.SelectedTextWordCount.SearchWeb", word_count);
    }
  }

  // Log other situations.

  if (content_type_->SupportsGroup(ContextMenuContentType::ITEM_GROUP_LINK) &&
      // Ignore link-related commands that don't actually open a link.
      IsCommandForOpenLink(id) &&
      // Ignore using right click + open in new tab for internal links.
      !params_.link_url.SchemeIs(content::kChromeUIScheme)) {
    const GURL doc_url = params_.frame_url;
    const GURL history_url = GURL(chrome::kChromeUIHistoryURL);
    if (doc_url == history_url.Resolve(chrome::kChromeUIHistorySyncedTabs)) {
      UMA_HISTOGRAM_ENUMERATION(
          "HistoryPage.OtherDevicesMenu",
          browser_sync::SyncedTabsHistogram::OPENED_LINK_VIA_CONTEXT_MENU,
          browser_sync::SyncedTabsHistogram::LIMIT);
    } else if (doc_url == GURL(chrome::kChromeUIDownloadsURL)) {
      base::RecordAction(base::UserMetricsAction(
          "Downloads_OpenUrlOfDownloadedItemFromContextMenu"));
    } else if (doc_url.DeprecatedGetOriginAsURL() ==
               chrome::kChromeSearchMostVisitedUrl) {
      base::RecordAction(
          base::UserMetricsAction("MostVisited_ClickedFromContextMenu"));
    } else if (search::IsNewTabPageOrigin(doc_url) ||
               doc_url.DeprecatedGetOriginAsURL() ==
                   GURL(chrome::kChromeUIUntrustedNewTabPageUrl)) {
      base::RecordAction(base::UserMetricsAction(
          "NewTabPage.LinkOpenedFromContextMenu.WebUI"));
    }
  }

  // Log UKM for Lens context menu items.
  if (id == IDC_CONTENT_CONTEXT_LENS_REGION_SEARCH ||
      id == IDC_CONTENT_CONTEXT_ASK_GOOGLE_ABOUT_THIS_PAGE ||
      id == IDC_CONTENT_CONTEXT_SEARCHLENSFORIMAGE) {
    // Enum id should correspond to the RenderViewContextMenuItem enum.
    ukm::SourceId source_id =
        source_web_contents_->GetPrimaryMainFrame()->GetPageUkmSourceId();
    ukm::builders::RenderViewContextMenu_Used(source_id)
        .SetSelectedMenuItem(enum_id)
        .Record(ukm::UkmRecorder::Get());
  }

  // Log for specific contexts. Note that since the menu is displayed for
  // contexts (all of the ContextMenuContentType::SupportsXXX() functions),
  // these UMA metrics are necessarily best-effort in distilling into a context.

  enum_id = FindUMAEnumValueForCommand(
      id, UmaEnumIdLookupType::ContextSpecificEnumId);
  if (enum_id == -1) {
    return;
  }

  const int uma_value_max =
      GetUmaValueMax(UmaEnumIdLookupType::ContextSpecificEnumId);
  if (content_type_->SupportsGroup(
          ContextMenuContentType::ITEM_GROUP_MEDIA_VIDEO)) {
    UMA_HISTOGRAM_EXACT_LINEAR("ContextMenu.SelectedOptionDesktop.Video",
                               enum_id, uma_value_max);
  } else if (content_type_->SupportsGroup(
                 ContextMenuContentType::ITEM_GROUP_LINK) &&
             content_type_->SupportsGroup(
                 ContextMenuContentType::ITEM_GROUP_MEDIA_IMAGE)) {
    UMA_HISTOGRAM_EXACT_LINEAR("ContextMenu.SelectedOptionDesktop.ImageLink",
                               enum_id, uma_value_max);
  } else if (content_type_->SupportsGroup(
                 ContextMenuContentType::ITEM_GROUP_MEDIA_IMAGE)) {
    UMA_HISTOGRAM_EXACT_LINEAR("ContextMenu.SelectedOptionDesktop.Image",
                               enum_id, uma_value_max);
  } else if (!params_.misspelled_word.empty()) {
    UMA_HISTOGRAM_EXACT_LINEAR(
        "ContextMenu.SelectedOptionDesktop.MisspelledWord", enum_id,
        uma_value_max);
  } else if ((!params_.selection_text.empty() ||
              params_.annotation_type.has_value()) &&
             params_.media_type == ContextMenuDataMediaType::kNone) {
    // Probably just text.
    UMA_HISTOGRAM_EXACT_LINEAR("ContextMenu.SelectedOptionDesktop.SelectedText",
                               enum_id, uma_value_max);
  } else {
    UMA_HISTOGRAM_EXACT_LINEAR("ContextMenu.SelectedOptionDesktop.Other",
                               enum_id, uma_value_max);
  }
}

void RenderViewContextMenu::RecordShownItem(int id, bool is_submenu) {
  // The "RenderViewContextMenu.Shown" histogram is not recorded for submenus.
  if (is_submenu) {
    return;
  }

  int enum_id =
      FindUMAEnumValueForCommand(id, UmaEnumIdLookupType::GeneralEnumId);
  if (enum_id == -1) {
    // Just warning here. It's harder to maintain list of all possibly
    // visible items than executable items.
    DLOG(ERROR) << "Update UmaEnumForCommand(). Unhandled IDC: " << id;
    return;
  }

  UMA_HISTOGRAM_EXACT_LINEAR(
      "RenderViewContextMenu.Shown", enum_id,
      GetUmaValueMax(UmaEnumIdLookupType::GeneralEnumId));
}

bool RenderViewContextMenu::IsHTML5Fullscreen() const {
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(
          embedder_web_contents_);
  if (!browser) {
    return false;
  }

  FullscreenController* controller =
      ExclusiveAccessManager::From(browser)->fullscreen_controller();
  return controller->IsTabFullscreen();
}

bool RenderViewContextMenu::IsPressAndHoldEscRequiredToExitFullscreen() const {
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(
          source_web_contents_);
  if (!browser) {
    return false;
  }

  KeyboardLockController* controller =
      ExclusiveAccessManager::From(browser)->keyboard_lock_controller();
  return controller->RequiresPressAndHoldEscToExit();
}

#if BUILDFLAG(ENABLE_PLUGINS)
void RenderViewContextMenu::HandleAuthorizeAllPlugins() {
  ChromePluginServiceFilter::GetInstance()->AuthorizeAllPlugins(
      source_web_contents_->GetPrimaryMainFrame(), false, std::string());
}
#endif

void RenderViewContextMenu::AppendPrintPreviewItems() {
#if BUILDFLAG(ENABLE_PRINT_PREVIEW)
  if (!print_preview_menu_observer_) {
    print_preview_menu_observer_ =
        std::make_unique<PrintPreviewContextMenuObserver>(source_web_contents_);
  }

  observers_.AddObserver(print_preview_menu_observer_.get());
#endif
}

const Extension* RenderViewContextMenu::GetExtension() const {
  return extensions::ProcessManager::Get(browser_context_)
      ->GetExtensionForWebContents(source_web_contents_);
}

std::u16string RenderViewContextMenu::GetTargetLanguageDisplayName(
    bool is_full_page_translation) const {
  std::string source;
  std::string target;

  ChromeTranslateClient::FromWebContents(embedder_web_contents_)
      ->GetTranslateLanguages(embedder_web_contents_, &source, &target,
                              is_full_page_translation);
  return l10n_util::GetDisplayNameForLocale(target, target, true);
}

#if BUILDFLAG(ENABLE_COMPOSE)
ChromeComposeClient* RenderViewContextMenu::GetChromeComposeClient() const {
  return ChromeComposeClient::FromWebContents(source_web_contents_);
}
#endif  // BUILDFLAG(ENABLE_COMPOSE)

void RenderViewContextMenu::AppendDeveloperItems() {
  // Do not Show Inspect Element for DevTools unless DevTools runs with the
  // debugFrontend query param.
  bool hide_developer_items = IsDevToolsURL(params_.page_url) &&
                              params_.page_url.GetQuery().find(
                                  "debugFrontend=true") == std::string::npos;
  if (hide_developer_items) {
    return;
  }

  // In the DevTools popup menu, "developer items" is normally the only
  // section, so omit the separator there.
  menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
  if (content_type_->SupportsGroup(ContextMenuContentType::ITEM_GROUP_PAGE)) {
    menu_model_.AddItemWithStringId(IDC_VIEW_SOURCE,
                                    IDS_CONTENT_CONTEXT_VIEWPAGESOURCE);
  }
  if (content_type_->SupportsGroup(ContextMenuContentType::ITEM_GROUP_FRAME)) {
    menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_VIEWFRAMESOURCE,
                                    IDS_CONTENT_CONTEXT_VIEWFRAMESOURCE);
    bool should_add_reload_frame_item = true;
#if BUILDFLAG(ENABLE_PDF)
    // Do not add the "reload frame" item for PDF frames.
    should_add_reload_frame_item = !IsFrameInPdfViewer(GetRenderFrameHost());
#endif  // BUILDFLAG(ENABLE_PDF)
    if (should_add_reload_frame_item) {
      menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_RELOADFRAME,
                                      IDS_CONTENT_CONTEXT_RELOADFRAME);
    }
  }

  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_INSPECTELEMENT,
                                  IDS_CONTENT_CONTEXT_INSPECTELEMENT);
}

void RenderViewContextMenu::AppendDevtoolsForUnpackedExtensions() {
  // Add a separator if there are any items already in the menu.
  menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);

  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_RELOAD_PACKAGED_APP,
                                  IDS_CONTENT_CONTEXT_RELOAD_PACKAGED_APP);
  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_RESTART_PACKAGED_APP,
                                  IDS_CONTENT_CONTEXT_RESTART_APP);
  AppendDeveloperItems();
  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_INSPECTBACKGROUNDPAGE,
                                  IDS_CONTENT_CONTEXT_INSPECTBACKGROUNDPAGE);
}

void RenderViewContextMenu::AppendLinkItems() {
  if (!params_.link_url.is_empty()) {
    const bool in_app = IsInProgressiveWebApp();

    bool show_open_in_new_tab = true;
    bool show_open_in_new_window = true;
    bool show_open_link_off_the_record = true;

    if (in_app) {
      show_open_in_new_window = false;
    }

#if BUILDFLAG(IS_CHROMEOS)
    Profile* profile = GetProfile();

    // Disable opening links in a new tab or window for captive portal signin.
    if (IsCaptivePortalProfile(profile)) {
      show_open_in_new_tab = false;
      show_open_in_new_window = false;
      show_open_link_off_the_record = false;
    }

    const bool in_system_web_dialog =
        ash::SystemWebDialogDelegate::HasInstance(current_url_);

    std::optional<ash::SystemWebAppType> link_system_app_type =
        GetLinkSystemAppType(profile, params_.link_url);

    // true if the link points to a WebUI page, including SWA.
    const bool link_to_webui = content::HasWebUIScheme(params_.link_url);

    // Opening a WebUI page in an incognito window makes little sense, so we
    // don't show the item.
    if (link_to_webui) {
      show_open_link_off_the_record = false;
    }

    // Basically, we don't show "Open link in new tab" and "Open link in new
    // window" items inside SWAs/SystemWebDialogs if that link is to WebUI.
    if ((system_app_ || in_system_web_dialog) && link_to_webui) {
      // We don't show "Open in new tab" if the current app doesn't have a tab
      // strip.
      //
      // Even if the app has a tab strip, we don't show the item for
      // links to a different SWA, because two SWAs can't share the same browser
      // window.
      if (in_system_web_dialog || !system_app_->ShouldHaveTabStrip() ||
          system_app_->GetType() != link_system_app_type) {
        show_open_in_new_tab = false;
      }

      // Don't show "open in new window", this is instead handled below in
      // |AppendOpenInWebAppLinkItems| (which includes app's name and icon).
      show_open_in_new_window = false;
    }

    // If the current browser is a system app or a SystemWebDialog, hide "Open
    // link in ..." items on button-like links i.e. links that have a href='#'.
    // Since most of those links are used to do something in their JavaScript
    // click handlers, opening '#' links in another browser tab/window makes
    // little sense.
    const bool button_like_link =
        current_url_.EqualsIgnoringRef(params_.link_url) &&
        params_.link_url.has_ref() && params_.link_url.GetRef().empty();
    if ((system_app_ || in_system_web_dialog) && button_like_link) {
      show_open_in_new_tab = false;
      show_open_in_new_window = false;
      show_open_link_off_the_record = false;
    }
#endif  // BUILDFLAG(IS_CHROMEOS)

    const bool is_link_to_iwa = IsLinkToIsolatedWebApp();
    // Opening links to IWAs in Chrome windows is not supported - opening in
    // new instance of app itself is already handled below, in
    // `AppendOpenInWebAppLinkItems()`.
    if (is_link_to_iwa) {
      show_open_in_new_tab = false;
      show_open_in_new_window = false;
      show_open_link_off_the_record = false;
    }

    if (show_open_in_new_tab) {
      menu_model_.AddItemWithStringId(
          IDC_CONTENT_CONTEXT_OPENLINKNEWTAB,
          in_app ? IDS_CONTENT_CONTEXT_OPENLINKNEWTAB_INAPP
                 : IDS_CONTENT_CONTEXT_OPENLINKNEWTAB);
    }

    if (show_open_in_new_window) {
      AddItemWithOptionalIcon(IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW,
                              IDS_CONTENT_CONTEXT_OPENLINKNEWWINDOW,
                              features::IsRoundedIconsEnabled()
                                  ? kOpenInNewIcon
                                  : kOpenInNewOldIcon);
    }

#if !BUILDFLAG(IS_ANDROID)
    if (show_open_in_new_tab) {
      // Opening a link in split view should also go through the same
      // constraints as opening a link in a new tab since a split view tab is a
      // new tab that is then joined with the current active tab.
      if (IsNormalBrowser()) {
        tabs::TabInterface* tab =
            tabs::TabInterface::MaybeGetFromContents(GetWebContents());
        auto [string_id, icon] =
            GetOpenLinkInSplitStringAndIcon(tab, GetBrowser());

        menu_model_.AddItemWithStringIdAndIcon(
            IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW, string_id,
            ui::ImageModel::FromVectorIcon(*icon, ui::kColorMenuIcon,
                                           kTabMenuIconSize));

        const int command_index =
            menu_model_
                .GetIndexOfCommandId(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW)
                .value();
        menu_model_.SetElementIdentifierAt(command_index,
                                           kOpenLinkInSplitMenuItem);
      }
    }
#endif

    if (params_.link_url.is_valid()) {
      AppendProtocolHandlerSubMenu();
    }

    if (show_open_link_off_the_record) {
      if (features::IsMenuSimplificationEnabled()) {
        AddItemWithOptionalIcon(
            IDC_CONTENT_CONTEXT_OPENLINKOFFTHERECORD,
            in_app ? IDS_CONTENT_CONTEXT_OPENLINKOFFTHERECORD_INAPP_V2
                   : IDS_CONTENT_CONTEXT_OPENLINKOFFTHERECORD_V2,
            features::IsRoundedIconsEnabled() ? kIncognitoIcon
                                              : kIncognitoRefreshMenuOldIcon);
      } else {
        AddItemWithOptionalIcon(
            IDC_CONTENT_CONTEXT_OPENLINKOFFTHERECORD,
            in_app ? IDS_CONTENT_CONTEXT_OPENLINKOFFTHERECORD_INAPP
                   : IDS_CONTENT_CONTEXT_OPENLINKOFFTHERECORD,
            features::IsRoundedIconsEnabled() ? kIncognitoIcon
                                              : kIncognitoRefreshMenuOldIcon);
      }
    }

    bool isolated_mode_enabled =
        enterprise_isolated_mode::IsolatedModeReplacesIncognito(GetProfile());

    if (show_open_link_off_the_record && isolated_mode_enabled) {
      AddItemWithOptionalIcon(
          IDC_CONTENT_CONTEXT_OPENLINK_ISOLATED,
          features::IsMenuSimplificationEnabled()
              ? IDS_CONTENT_CONTEXT_OPENLINK_ISOLATED_V2
              : IDS_CONTENT_CONTEXT_OPENLINK_ISOLATED,
          features::IsRoundedIconsEnabled()
              ? vector_icons::kDomainIcon
              : vector_icons::kBusinessChromeRefreshOldIcon);
    }

    AppendOpenInWebAppLinkItems();
    AppendOpenWithLinkItems();

    // ChromeOS supports multiple profiles, but only one can be open at a time.
#if !BUILDFLAG(IS_CHROMEOS)
    // g_browser_process->profile_manager() is null during unit tests.
    if (g_browser_process->profile_manager() &&
        !GetProfile()->IsOffTheRecord()) {
      ProfileManager* profile_manager = g_browser_process->profile_manager();
      // Find all regular profiles other than the current one which have at
      // least one open window.
      std::vector<ProfileAttributesEntry*> entries =
          profile_manager->GetProfileAttributesStorage()
              .GetAllProfilesAttributesSortedByNameWithCheck();
      std::vector<ProfileAttributesEntry*> target_profiles_entries;
      bool has_active_profiles = false;
      for (ProfileAttributesEntry* entry : entries) {
        base::FilePath profile_path = entry->GetPath();
        Profile* profile_for_path =
            profile_manager->GetProfileByPath(profile_path);
        if (profile_for_path != GetProfile() && !entry->IsOmitted() &&
            !entry->IsSigninRequired()) {
          target_profiles_entries.push_back(entry);
          ProfileBrowserCollection* collection =
              ProfileBrowserCollection::GetForProfile(profile_for_path);
          if (collection && collection->GetLastActiveBrowser()) {
            multiple_profiles_open_ = true;
          }
          if (ProfileMetrics::IsProfileActive(entry)) {
            has_active_profiles = true;
          }
        }
      }

      if (multiple_profiles_open_ || has_active_profiles) {
        CHECK(!target_profiles_entries.empty(), base::NotFatalUntil::M163);
        profiles::PlaceholderAvatarIconParams icon_params =
            GetPlaceholderAvatarIconParamsVisibleAgainstColor(
                GetWebContents()->GetColorProvider().GetColor(
                    ui::kColorMenuBackground));
        if (target_profiles_entries.size() == 1) {
          int menu_index = static_cast<int>(profile_link_paths_.size());
          ProfileAttributesEntry* entry = target_profiles_entries.front();
          profile_link_paths_.push_back(entry->GetPath());
          menu_model_.AddItem(
              IDC_OPEN_LINK_IN_PROFILE_FIRST + menu_index,
              l10n_util::GetStringFUTF16(IDS_CONTENT_CONTEXT_OPENLINKINPROFILE,
                                         entry->GetName()));
          AddAvatarToLastMenuItem(
              entry->GetAvatarIcon(kDefaultSizeForPlaceholderAvatar,
                                   /*use_high_res_file=*/true, icon_params),
              &menu_model_);
        } else {
          for (ProfileAttributesEntry* entry : target_profiles_entries) {
            int menu_index = static_cast<int>(profile_link_paths_.size());
            // In extreme cases, we might have more profiles than available
            // command ids. In that case, just stop creating new entries - the
            // menu is probably useless at this point already.
            if (IDC_OPEN_LINK_IN_PROFILE_FIRST + menu_index >
                IDC_OPEN_LINK_IN_PROFILE_LAST) {
              break;
            }
            profile_link_paths_.push_back(entry->GetPath());
            profile_link_submenu_model_.AddItem(
                IDC_OPEN_LINK_IN_PROFILE_FIRST + menu_index, entry->GetName());
            AddAvatarToLastMenuItem(
                entry->GetAvatarIcon(kDefaultSizeForPlaceholderAvatar,
                                     /*use_high_res_file=*/true, icon_params),
                &profile_link_submenu_model_);
          }

          const int open_link_in_profiles_string =
              features::IsMenuSimplificationEnabled()
                  ? IDS_CONTENT_CONTEXT_OPENLINKINPROFILES_V2
                  : IDS_CONTENT_CONTEXT_OPENLINKINPROFILES;
          menu_model_.AddSubMenuWithStringId(
              IDC_CONTENT_CONTEXT_OPENLINKINPROFILE,
              open_link_in_profiles_string, &profile_link_submenu_model_);
        }
      }
    }
#endif  // !BUILDFLAG(IS_CHROMEOS)

    menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);

    // For links (without a text selection or valid image), the Glic smart
    // suggestion item is added here rather than at the top of the menu via
    // `MaybeAppendGlicSmartSuggestionItem` so that it does not appear before
    // the "Open link..." items.
    const bool is_broken_image =
        params_.media_type == ContextMenuDataMediaType::kImage &&
        !params_.has_image_contents;
    if (CanAppendGlicSmartSuggestionItem() && !IsPasswordField() &&
        !is_broken_image && !params_.node_bounds.IsEmpty() &&
        !menu_model_
             .GetIndexOfCommandId(IDC_CONTENT_CONTEXT_GLIC_SMART_SUGGESTION)
             .has_value()) {
      AppendGlicSmartSuggestionItem(
          l10n_util::GetStringUTF16(IDS_GLIC_CONTEXT_MENU_ASK_ABOUT_THIS));
    }

    // Send-Tab-To-Self (user's other devices), link level.
    if (GetBrowser() && send_tab_to_self::ShouldDisplayEntryPoint(
                            embedder_web_contents_, params_.link_url)) {
      AppendSendTabToSelfItem(/*add_separator=*/false);
    }

    // Place QR Generator close to send-tab-to-self feature for link images.
    if (params_.has_image_contents) {
      AppendQRCodeGeneratorItem(/*for_image=*/true, /*draw_icon=*/true,
                                /*add_separator=*/false);
    }

    menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_SAVELINKAS,
                                    IDS_CONTENT_CONTEXT_SAVELINKAS);
  }

  AppendCopyLinkLocationItem();
  if (params_.source_type == ui::mojom::MenuSourceType::kTouch &&
      params_.media_type != ContextMenuDataMediaType::kImage &&
      !params_.link_text.empty()) {
    menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_COPYLINKTEXT,
                                    IDS_CONTENT_CONTEXT_COPYLINKTEXT);
  }
}

void RenderViewContextMenu::AppendCopyLinkLocationItem() {
  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_COPYLINKLOCATION,
                                  params_.link_url.SchemeIs(url::kMailToScheme)
                                      ? IDS_CONTENT_CONTEXT_COPYEMAILADDRESS
                                      : IDS_CONTENT_CONTEXT_COPYLINKLOCATION);
  if (features::IsMenuSimplificationEnabled() && !params_.has_image_contents &&
      GetLoadedReadingListModelForUrl(browser_context_, params_.link_url)) {
    menu_model_.AddItemWithStringIdAndIcon(
        IDC_CONTENT_CONTEXT_ADD_LINK_TO_READING_LIST,
        IDS_CONTENT_CONTEXT_ADD_LINK_TO_READING_LIST,
        ui::ImageModel::FromVectorIcon(features::IsRoundedIconsEnabled()
                                           ? kListAltIcon
                                           : kReadingListOldIcon));
  }
}

void RenderViewContextMenu::AppendOpenWithLinkItems() {
#if BUILDFLAG(IS_CHROMEOS)
  open_with_menu_observer_ =
      std::make_unique<arc::OpenWithMenu>(browser_context_, this);
  observers_.AddObserver(open_with_menu_observer_.get());
  open_with_menu_observer_->InitMenu(params_);
#endif
}

void RenderViewContextMenu::AppendReadWriteCardItems() {
#if BUILDFLAG(IS_CHROMEOS)
  if (!read_write_card_observer_) {
    read_write_card_observer_ =
        ReadWriteCardObserver::MaybeCreate(this, GetProfile());
  }

  // The browser context has no user behind it, so there are no cards.
  if (!read_write_card_observer_) {
    return;
  }

  observers_.AddObserver(read_write_card_observer_.get());
  read_write_card_observer_->InitMenu(params_);
#endif
}

void RenderViewContextMenu::AppendSmartSelectionActionItems() {
#if BUILDFLAG(IS_CHROMEOS)
  start_smart_selection_action_menu_observer_ =
      std::make_unique<arc::StartSmartSelectionActionMenu>(
          browser_context_, this,
          std::make_unique<arc::ArcIntentHelperMojoAsh>());
  observers_.AddObserver(start_smart_selection_action_menu_observer_.get());

  if (menu_model_.GetItemCount()) {
    menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
  }
  start_smart_selection_action_menu_observer_->InitMenu(params_);
#endif
}

void RenderViewContextMenu::AppendOpenInWebAppLinkItems() {
  Profile* const profile = Profile::FromBrowserContext(browser_context_);
  if (!apps::AppServiceProxyFactory::IsAppServiceAvailableForProfile(profile)) {
    return;
  }

  auto* const provider =
      web_app::WebAppProvider::GetForLocalAppsUnchecked(profile);
  if (!provider) {
    return;
  }

  std::optional<webapps::AppId> link_app_id =
      web_app::FindInstalledAppWithUrlInScope(profile, params_.link_url);
  if (!link_app_id) {
    return;
  }

#if BUILDFLAG(IS_CHROMEOS)
  // Don't show "Open link in new app window", if the link points to the
  // current app, and the app would reuse an existing window.
  if (system_app_ &&
      system_app_->GetType() ==
          ash::GetSystemWebAppTypeForAppId(profile, *link_app_id) &&
      system_app_->GetWindowForLaunch(profile, params_.link_url) != nullptr) {
    return;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  // Only applies to apps that open in an app window.
  if (provider->registrar_unsafe().GetAppUserDisplayMode(*link_app_id) ==
      web_app::mojom::UserDisplayMode::kBrowser) {
    return;
  }

  int open_in_app_string_id;
  web_app::AppBrowserController* app_controller =
      GetBrowser() ? web_app::AppBrowserController::From(GetBrowser())
                   : nullptr;
  if (app_controller && app_controller->app_id() == *link_app_id) {
    // Prevent-close apps cannot open another window or navigate this one.
    if (app_controller->IsPreventCloseEnabled()) {
      return;
    }
    if (provider->registrar_unsafe().IsTabbedWindowModeEnabled(*link_app_id)) {
      if (app_controller->IsUrlInHomeTabScope(params_.link_url)) {
        // Clicking on a link captured in the home tab will always focus and/or
        // navigate that tab, and not a new tab. Thus this right-click menu
        // entry should not be included in that case.
        return;
      }
      open_in_app_string_id = IDS_CONTENT_CONTEXT_OPENLINKWEBAPP_NEWTAB;
    } else {
      open_in_app_string_id = IDS_CONTENT_CONTEXT_OPENLINKBOOKMARKAPP_SAMEAPP;
    }
  } else {
    open_in_app_string_id = IDS_CONTENT_CONTEXT_OPENLINKBOOKMARKAPP;
  }

  menu_model_.AddItem(
      IDC_CONTENT_CONTEXT_OPENLINKBOOKMARKAPP,
      l10n_util::GetStringFUTF16(
          open_in_app_string_id,
          base::UTF8ToUTF16(
              provider->registrar_unsafe().GetAppShortName(*link_app_id))));

  gfx::Image icon = gfx::Image::CreateFrom1xBitmap(
      provider->icon_manager().GetFavicon(*link_app_id));
  menu_model_.SetIconForCommandId(IDC_CONTENT_CONTEXT_OPENLINKBOOKMARKAPP,
                                  ui::ImageModel::FromImage(icon));
}

void RenderViewContextMenu::AppendImageItems() {
  if (!params_.has_image_contents) {
    menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_LOAD_IMAGE,
                                    IDS_CONTENT_CONTEXT_LOAD_IMAGE);
  }
  if (!IsAnyGlicWebContents(this)) {
    // Glic doesn't have tabs, to this option doesn't make sense there.
    AddItemWithOptionalIcon(IDC_CONTENT_CONTEXT_OPENIMAGENEWTAB,
                            IDS_CONTENT_CONTEXT_OPENIMAGENEWTAB, kImageIcon);
  }
  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_SAVEIMAGEAS,
                                  IDS_CONTENT_CONTEXT_SAVEIMAGEAS);
  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_COPYIMAGE,
                                  IDS_CONTENT_CONTEXT_COPYIMAGE);
  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_COPYIMAGELOCATION,
                                  IDS_CONTENT_CONTEXT_COPYIMAGELOCATION);

  // Don't double-add for linked images, which also add the item.
  if (params_.link_url.is_empty()) {
    AppendQRCodeGeneratorItem(/*for_image=*/true, /*draw_icon=*/false,
                              /*add_separator=*/false);
  }
  if (CanSaveImageToMemoryBanks()) {
    AppendSaveToMemoryBanksItem();
  }
}

void RenderViewContextMenu::AppendSearchWebForImageItems() {
  if (!params_.has_image_contents) {
    return;
  }

  if (!IsSearchAllowedByPolicy()) {
    return;
  }

  const int search_for_image_idc = GetSearchForImageIdc();
  auto* entry_point_controller =
      GetBrowser() ? lens::LensOverlayEntryPointController::From(GetBrowser())
                   : nullptr;
  ui::ImageModel icon = GetLensContextMenuIcon();
  if (entry_point_controller && entry_point_controller->IsEnabled() &&
      lens::features::UseLensOverlayForImageSearch()) {
    // If the entrypoint is ephermally hidden, don't add the item.
    if (!entry_point_controller->AreVisible()) {
      return;
    }
    menu_model_.AddItemWithStringIdAndIcon(
        search_for_image_idc, IDS_LENS_OVERLAY_IMAGE_ENTRYPOINT_LABEL_ALT3,
        icon);
  } else {
    const auto* provider = GetImageSearchProvider();
    if (!provider) {
      return;
    }
    menu_model_.AddItemWithIcon(
        search_for_image_idc,
        l10n_util::GetStringFUTF16(IDS_CONTENT_CONTEXT_SEARCHLENSFORIMAGE,
                                   provider->short_name()),
        icon);
  }
  const int command_index =
      menu_model_.GetIndexOfCommandId(search_for_image_idc).value();
  menu_model_.SetElementIdentifierAt(command_index, kSearchForImageItem);

  MaybePrepareForLensQuery();
}

void RenderViewContextMenu::AppendGlicShareImageItem() {
  if (!CanAppendGlicShareImageItem()) {
    return;
  }
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(source_web_contents_);
  // Ensure we're in a tab for these items.
  if (tab) {
    menu_model_.AddItemWithIcon(
        IDC_CONTENT_CONTEXT_GLICSHAREIMAGE,
        l10n_util::GetStringUTF16(IDS_GLIC_CONTEXT_MENU_ASK_GEMINI_ABOUT_IMAGE),
        ui::ImageModel::FromVectorIcon(
            glic::GlicVectorIconManager::GetVectorIcon(
                IDR_GLIC_BUTTON_VECTOR_ICON),
            ui::kColorMenuIcon, kTabMenuIconSize));
    menu_model_.SetElementIdentifierAt(
        menu_model_.GetIndexOfCommandId(IDC_CONTENT_CONTEXT_GLICSHAREIMAGE)
            .value(),
        kGlicShareImageMenuItem);
    glic_share_image_item_shown_ = true;
  }
}

void RenderViewContextMenu::AppendIndigoItem() {
  if (!CanAppendIndigoItem()) {
    return;
  }
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(source_web_contents_);
  auto* controller = indigo::IndigoPageActionController::From(tab);
  CHECK(controller);
  menu_model_.AddItemWithStringIdAndIcon(
      IDC_CONTENT_CONTEXT_INDIGO, IDS_INDIGO_CONTEXT_MENU_TEXT,
      ui::ImageModel::FromVectorIcon(
          indigo::IndigoPageActionController::GetEntryPointVectorIcon(),
          ui::kColorMenuIcon, kTabMenuIconSize));
  menu_model_.SetIsNewFeatureAt(
      menu_model_.GetItemCount() - 1,
      UserEducationService::MaybeShowNewBadge(GetBrowserContext(),
                                              features::kIndigoContextMenu));
  controller->OnContextMenuShown();
}

void RenderViewContextMenu::AppendAudioItems() {
  AppendMediaItems();
  menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_OPENAVNEWTAB,
                                  IDS_CONTENT_CONTEXT_OPENAUDIONEWTAB);
  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_SAVEAVAS,
                                  IDS_CONTENT_CONTEXT_SAVEAUDIOAS);
  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_COPYAVLOCATION,
                                  IDS_CONTENT_CONTEXT_COPYAUDIOLOCATION);
  AppendMediaRouterItem();
}

void RenderViewContextMenu::AppendCanvasItems() {
  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_SAVEIMAGEAS,
                                  IDS_CONTENT_CONTEXT_SAVEIMAGEAS);
  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_COPYIMAGE,
                                  IDS_CONTENT_CONTEXT_COPYIMAGE);
}

void RenderViewContextMenu::AppendVideoItems() {
  const bool use_submenu =
      base::FeatureList::IsEnabled(features::kMenuSimplification);

  if (use_submenu) {
    menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_PICTUREINPICTURE,
                                    IDS_CONTENT_CONTEXT_PICTUREINPICTURE);

    if (media_router::MediaRouterEnabled(browser_context_)) {
      menu_model_.AddItemWithStringIdAndIcon(
          IDC_ROUTE_MEDIA, IDS_MEDIA_ROUTER_MENU_ITEM_TITLE,
          ui::ImageModel::FromVectorIcon(features::IsRoundedIconsEnabled()
                                             ? kCastIcon
                                             : kCastChromeRefreshOldIcon,
                                         ui::kColorMenuIcon, kTabMenuIconSize));
    }

    menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
  }

  AppendMediaItems();
  menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_OPENAVNEWTAB,
                                  IDS_CONTENT_CONTEXT_OPENVIDEONEWTAB);

  ui::SimpleMenuModel* target_model = &menu_model_;
  if (use_submenu) {
    target_model = &video_frame_submenu_model_;
  }

  target_model->AddItemWithStringId(IDC_CONTENT_CONTEXT_SAVEVIDEOFRAMEAS,
                                    IDS_CONTENT_CONTEXT_SAVEVIDEOFRAMEAS);

  if (!use_submenu) {
    menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_SAVEAVAS,
                                    IDS_CONTENT_CONTEXT_SAVEVIDEOAS);
  }

  target_model->AddItemWithStringId(IDC_CONTENT_CONTEXT_COPYVIDEOFRAME,
                                    IDS_CONTENT_CONTEXT_COPYVIDEOFRAME);

  if (use_submenu) {
    menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_SAVEAVAS,
                                    IDS_CONTENT_CONTEXT_SAVEVIDEOAS);
  }

  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_COPYAVLOCATION,
                                  IDS_CONTENT_CONTEXT_COPYVIDEOLOCATION);

  if (!use_submenu) {
    menu_model_.AddCheckItemWithStringId(IDC_CONTENT_CONTEXT_PICTUREINPICTURE,
                                         IDS_CONTENT_CONTEXT_PICTUREINPICTURE);
    AppendMediaRouterItem();
  }

  // Search for video frame menu item.
  if (base::FeatureList::IsEnabled(media::kContextMenuSearchForVideoFrame) &&
      IsSearchAllowedByPolicy()) {
    const int search_for_video_frame_idc = GetSearchForVideoFrameIdc();
    auto* entry_point_controller =
        GetBrowser() ? lens::LensOverlayEntryPointController::From(GetBrowser())
                     : nullptr;
    bool item_added = false;
    ui::ImageModel icon = GetLensContextMenuIcon();

    if (entry_point_controller && entry_point_controller->IsEnabled() &&
        lens::features::UseLensOverlayForVideoFrameSearch()) {
      // Add the item only if the entrypoint is visible.
      if (entry_point_controller->AreVisible()) {
        target_model->AddItemWithStringIdAndIcon(
            search_for_video_frame_idc,
            IDS_LENS_OVERLAY_VIDEO_ENTRYPOINT_LABEL_ALT3, icon);
        item_added = true;
      }
    } else {
      const auto* provider = GetImageSearchProvider();
      if (provider) {
        target_model->AddItemWithIcon(
            search_for_video_frame_idc,
            l10n_util::GetStringFUTF16(IDS_CONTENT_CONTEXT_SEARCHFORVIDEOFRAME,
                                       GetImageSearchProviderName(provider)),
            icon);
        item_added = true;
      }
    }

    if (item_added) {
      // Used for interactive tests. See LensOverlayControllerCUJTest.
      target_model->SetElementIdentifierAt(target_model->GetItemCount() - 1,
                                           kSearchForVideoFrameItem);

      MaybePrepareForLensQuery();
    }
  }

  if (use_submenu && video_frame_submenu_model_.GetItemCount() > 0) {
    menu_model_.AddSubMenu(
        IDC_CONTENT_CONTEXT_VIDEO_FRAME,
        l10n_util::GetStringUTF16(IDS_CONTENT_CONTEXT_VIDEO_FRAME),
        &video_frame_submenu_model_);
    menu_model_.SetElementIdentifierAt(menu_model_.GetItemCount() - 1,
                                       kVideoFrameSubmenuItem);
  }
}

void RenderViewContextMenu::AppendMediaItems() {
  menu_model_.AddCheckItemWithStringId(IDC_CONTENT_CONTEXT_LOOP,
                                       IDS_CONTENT_CONTEXT_LOOP);
  menu_model_.AddCheckItemWithStringId(IDC_CONTENT_CONTEXT_CONTROLS,
                                       IDS_CONTENT_CONTEXT_CONTROLS);
}

void RenderViewContextMenu::AppendPluginItems() {
  if (IsFullPagePlugin()) {
    // Both full page and embedded plugins are hosted as guest now,
    // the difference is a full page plugin is not considered as savable.
    // For full page plugin, we show page menu items so long as focus is not
    // within an editable text area.
    if (params_.link_url.is_empty() && params_.selection_text.empty() &&
        !params_.is_editable) {
      AppendPageItems();
    }
  } else {
    menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_SAVEPLUGINAS,
                                    IDS_CONTENT_CONTEXT_SAVEPAGEAS);
    // The "Print" menu item should always be included for plugins. If
    // content_type_->SupportsGroup(ContextMenuContentType::ITEM_GROUP_PRINT)
    // is true the item will be added inside AppendPrintItem(). Otherwise we
    // add "Print" here.
    if (!content_type_->SupportsGroup(
            ContextMenuContentType::ITEM_GROUP_PRINT)) {
      menu_model_.AddItemWithStringId(IDC_PRINT, IDS_CONTENT_CONTEXT_PRINT);
    }
  }
}

bool RenderViewContextMenu::IsFullPagePlugin() const {
  bool is_full_page_pdf_viewer = false;
#if BUILDFLAG(ENABLE_PDF)
  is_full_page_pdf_viewer =
      embedder_web_contents_ &&
      embedder_web_contents_->GetContentsMimeType() == pdf::kPDFMimeType;
#endif  // BUILDFLAG(ENABLE_PDF)

  return params_.page_url == params_.src_url ||
         ((is_full_page_pdf_viewer ||
           guest_view::GuestViewBase::IsGuest(GetRenderFrameHost())) &&
          (!embedder_web_contents_ || !embedder_web_contents_->IsSavable()));
}

void RenderViewContextMenu::AppendPageItems() {
  AppendExitFullscreenItem();

  const bool glic_below_search =
      base::FeatureList::IsEnabled(features::kGlicContextMenuBelowSearch);

  if (features::IsMenuSimplificationEnabled() &&
      params_.selection_text.empty() && !params_.is_editable) {
    const bool glic_search_above_save_and_print =
        features::kMenuSimplificationGlicSearchAboveSaveAndPrint.Get();

    // Navigation
    menu_model_.AddItemWithStringId(IDC_BACK, IDS_CONTENT_CONTEXT_BACK);
    menu_model_.AddItemWithStringId(IDC_FORWARD, IDS_CONTENT_CONTEXT_FORWARD);
    menu_model_.AddItemWithStringId(IDC_RELOAD, IDS_CONTENT_CONTEXT_RELOAD);
    menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);

    if (!glic_search_above_save_and_print) {
      // Save as & Print
      menu_model_.AddItemWithStringId(IDC_SAVE_PAGE,
                                      IDS_CONTENT_CONTEXT_SAVEPAGEAS);
      menu_model_.AddItemWithStringId(IDC_PRINT, IDS_CONTENT_CONTEXT_PRINT);

      AppendLiveCaptionItem();
      menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
    }

    if (!glic_below_search) {
      // Ask gemini
      MaybeAppendOpenGlicItem(/*add_separator=*/false);

      // Save to Memory Banks
      AppendSaveToMemoryBanksItem();
      AppendBrowseMemoryBanksItem();

      // Search with google lens
      if (IsRegionSearchEnabled()) {
        AppendRegionSearchItem();
      }
    } else {
      // Search with google lens
      if (IsRegionSearchEnabled()) {
        AppendRegionSearchItem();
      }

      // Ask gemini
      MaybeAppendOpenGlicItem(/*add_separator=*/false);

      // Save to Memory Banks
      AppendSaveToMemoryBanksItem();
      AppendBrowseMemoryBanksItem();
    }

    // Indigo (Try it on)
    AppendIndigoItem();

    menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);

    if (glic_search_above_save_and_print) {
      // Save as & Print
      menu_model_.AddItemWithStringId(IDC_SAVE_PAGE,
                                      IDS_CONTENT_CONTEXT_SAVEPAGEAS);
      menu_model_.AddItemWithStringId(IDC_PRINT, IDS_CONTENT_CONTEXT_PRINT);

      AppendLiveCaptionItem();
      menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
    }

    // Open in reading mode & Listen to this page
    AppendReadAnythingItem();

    // Cast
    AppendMediaRouterItem();

    // Send to your device
    if (GetBrowser() &&
        send_tab_to_self::ShouldDisplayEntryPoint(embedder_web_contents_)) {
      AppendSendTabToSelfItem(/*add_separator=*/false);
    }

    // Create QR code for this page
    AppendQRCodeGeneratorItem(/*for_image=*/false, /*draw_icon=*/true,
                              /*add_separator=*/false,
                              /*ignore_simplification=*/true);

    // Translate to language
    if (CanTranslate(/*menu_logging=*/true)) {
      AppendTranslateItem();
    }

    menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
    return;
  }

  const bool use_simplified_text_selection = ShouldUseSimplifiedTextSelection();

  menu_model_.AddItemWithStringId(IDC_BACK, IDS_CONTENT_CONTEXT_BACK);
  menu_model_.AddItemWithStringId(IDC_FORWARD, IDS_CONTENT_CONTEXT_FORWARD);
  menu_model_.AddItemWithStringId(IDC_RELOAD, IDS_CONTENT_CONTEXT_RELOAD);
  menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
  if (!glic_below_search) {
    MaybeAppendOpenGlicItem();
  }
  menu_model_.AddItemWithStringId(IDC_SAVE_PAGE,
                                  IDS_CONTENT_CONTEXT_SAVEPAGEAS);
  menu_model_.AddItemWithStringId(IDC_PRINT, IDS_CONTENT_CONTEXT_PRINT);
  AppendLiveCaptionItem();
  AppendMediaRouterItem();

  if (features::IsReadAnythingMenuShuffleExperimentEnabled()) {
    // This will be set to false in AppendRegionSearchItem() if it is called.
    const auto experiment_group =
        features::GetReadAnythingMenuShuffleExperimentGroup();

    if (IsRegionSearchEnabled()) {
      AppendRegionSearchItem();
    }
    if (glic_below_search) {
      MaybeAppendOpenGlicItem(/*add_separator=*/false);
    }
    AppendIndigoItem();

    if (experiment_group ==
        features::ReadAnythingMenuShuffleExperimentGroup::kDefault) {
      if (!use_simplified_text_selection) {
        AppendReadAnythingItem();
      }
    } else if (experiment_group ==
               features::ReadAnythingMenuShuffleExperimentGroup::
                   kPlaceWithSeparation) {
      menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
      if (!use_simplified_text_selection) {
        AppendReadAnythingItem();
      }
    }
  } else {  // No ReadAnythingMenuShuffleExperiment -- keep default code.
    if (!features::IsMenuSimplificationEnabled()) {
      if (IsRegionSearchEnabled()) {
        AppendRegionSearchItem();
      }
      if (glic_below_search) {
        MaybeAppendOpenGlicItem(/*add_separator=*/false);
      }
      AppendIndigoItem();
    }
    if (!use_simplified_text_selection) {
      AppendReadAnythingItem();
    }
  }

  AppendSaveToMemoryBanksItem();
  AppendBrowseMemoryBanksItem();

  // Note: `has_sharing_menu_items = true` also implies a separator was added
  // for sharing section.
  bool has_sharing_menu_items = false;
  // Send-Tab-To-Self (user's other devices), page level.
  if (GetBrowser() &&
      send_tab_to_self::ShouldDisplayEntryPoint(embedder_web_contents_)) {
    AppendSendTabToSelfItem(/*add_separator=*/!has_sharing_menu_items);
    has_sharing_menu_items = true;
  }

  // Context menu item for QR Code Generator.
  has_sharing_menu_items |=
      AppendQRCodeGeneratorItem(/*for_image=*/false, /*draw_icon=*/true,
                                /*add_separator=*/!has_sharing_menu_items);

  // Close out sharing section if appropriate.
  if (has_sharing_menu_items) {
    menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
  }

  if (CanTranslate(/*menu_logging=*/true)) {
    AppendTranslateItem();
  }
}

void RenderViewContextMenu::AppendExitFullscreenItem() {
  BrowserWindowInterface* browser = GetBrowser();
  if (!browser) {
    return;
  }

  // Only show item if in fullscreen mode.
  ExclusiveAccessManager* manager = ExclusiveAccessManager::From(browser);
  if (!manager ||
      !manager->fullscreen_controller()->IsControllerInitiatedFullscreen()) {
    return;
  }

  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_EXIT_FULLSCREEN,
                                  IDS_CONTENT_CONTEXT_EXIT_FULLSCREEN);
  menu_model_.SetElementIdentifierAt(
      menu_model_.GetIndexOfCommandId(IDC_CONTENT_CONTEXT_EXIT_FULLSCREEN)
          .value(),
      kExitFullscreenMenuItem);
  menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
}

void RenderViewContextMenu::AppendCopyItem() {
  if (menu_model_.GetItemCount()) {
    menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
  }
  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_COPY,
                                  IDS_CONTENT_CONTEXT_COPY);
}

void RenderViewContextMenu::AppendLinkToTextItems() {
  if (!GetPrefs(browser_context_)
           ->GetBoolean(prefs::kScrollToTextFragmentEnabled)) {
    return;
  }

  // Disable for glic.
  if (IsAnyGlicWebContents(this)) {
    return;
  }

  // Only show copy link to highlight for publicly accessible web pages.
  if (!params_.page_url.SchemeIsHTTPOrHTTPS()) {
    return;
  }

  if (link_to_text_menu_observer_) {
    return;
  }

  link_to_text_menu_observer_ = LinkToTextMenuObserver::Create(
      this,
      content::GlobalRenderFrameHostId(render_process_id_, render_frame_id_),
      GetToastController());
  if (link_to_text_menu_observer_) {
    observers_.AddObserver(link_to_text_menu_observer_.get());
    link_to_text_menu_observer_->InitMenu(params_);
  }
}

void RenderViewContextMenu::AppendPrintItem() {
  if (features::IsMenuSimplificationEnabled() && IsPasswordField() &&
      (!params_.selection_text.empty() || params_.is_editable)) {
    return;
  }

#if BUILDFLAG(ENABLE_PRINTING)
  if (GetPrefs(browser_context_)->GetBoolean(prefs::kPrintingEnabled) &&
      (params_.media_type == ContextMenuDataMediaType::kNone ||
       params_.media_flags & ContextMenuData::kMediaCanPrint) &&
      params_.misspelled_word.empty()) {
    if (ShouldUseSimplifiedTextSelection() &&
        !PrintableSelectionText().empty()) {
      menu_model_.AddItemWithStringId(IDC_PRINT,
                                      IDS_CONTENT_CONTEXT_PRINT_SELECTION);
    } else {
      menu_model_.AddItemWithStringId(IDC_PRINT, IDS_CONTENT_CONTEXT_PRINT);
    }
  }
#endif  // BUILDFLAG(ENABLE_PRINTING)
}

void RenderViewContextMenu::AppendPartialTranslateItem() {
  const bool is_menu_simplification_enabled =
      features::IsMenuSimplificationEnabled();
  if (is_menu_simplification_enabled && IsPasswordField()) {
    return;
  }

  std::u16string label;
  if (is_menu_simplification_enabled) {
    label = l10n_util::GetStringUTF16(IDS_CONTENT_CONTEXT_PARTIAL_TRANSLATE_V2);
  } else {
    label = l10n_util::GetStringFUTF16(
        IDS_CONTENT_CONTEXT_PARTIAL_TRANSLATE,
        GetTargetLanguageDisplayName(/*is_full_page_translation=*/false));
  }

  menu_model_.AddItem(IDC_CONTENT_CONTEXT_PARTIAL_TRANSLATE, label);

  if (is_menu_simplification_enabled) {
    menu_model_.SetIconForCommandId(
        IDC_CONTENT_CONTEXT_PARTIAL_TRANSLATE,
        ui::ImageModel::FromVectorIcon(vector_icons::kGTranslateIcon,
                                       ui::kColorMenuIcon, kTabMenuIconSize));
  }
}

void RenderViewContextMenu::AppendTranslateItem() {
  if (features::IsMenuSimplificationEnabled() && IsPasswordField()) {
    return;
  }

  menu_model_.AddItemWithIcon(
      IDC_CONTENT_CONTEXT_TRANSLATE,
      l10n_util::GetStringFUTF16(
          IDS_CONTENT_CONTEXT_TRANSLATE,
          GetTargetLanguageDisplayName(/*is_full_page_translation=*/true)),
      ui::ImageModel::FromVectorIcon(vector_icons::kGTranslateIcon,
                                     ui::kColorMenuIcon, kTabMenuIconSize));
}

void RenderViewContextMenu::AppendTranslateOrPartialTranslateItem() {
#if !BUILDFLAG(IS_CHROMEOS)
  if (search::DefaultSearchProviderIsGoogle(GetProfile())) {
    // If the target language isn't supported in partial translation, fall
    // back to showing the full page translate menu item. Partial translate
    // uses a different backend that supports a subset of translation
    // languages, so the current full page target language may not be
    // supported.
    if (CanPartiallyTranslate()) {
      AppendPartialTranslateItem();
    } else if (CanTranslate(/*menu_logging=*/false)) {
      AppendTranslateItem();
    }
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)
}

void RenderViewContextMenu::AppendMediaRouterItem() {
  if (media_router::MediaRouterEnabled(browser_context_)) {
    AddItemWithOptionalIcon(IDC_ROUTE_MEDIA, IDS_MEDIA_ROUTER_MENU_ITEM_TITLE,
                            features::IsRoundedIconsEnabled()
                                ? kCastIcon
                                : kCastChromeRefreshOldIcon);
  }
}

void RenderViewContextMenu::AppendReadAnythingItem() {
  if (menu_model_.GetIndexOfCommandId(IDC_CONTENT_CONTEXT_OPEN_IN_READING_MODE)
          .has_value()) {
    return;
  }

  const bool is_menu_simplification_enabled =
      features::IsMenuSimplificationEnabled();
  if (is_menu_simplification_enabled && params_.is_editable) {
    return;
  }

  // Show Read Anything option if it's not already open.
  if (IsNormalBrowser() &&
      !read_anything::ReadAnythingEntryPointController::IsUIShowing(
          GetBrowser())) {
    menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_OPEN_IN_READING_MODE,
                                    IDS_CONTENT_CONTEXT_READING_MODE);
    menu_model_.SetElementIdentifierAt(
        menu_model_.GetItemCount() - 1,
        kReadAnythingEntryPointContextMenuElementId);

    if (is_menu_simplification_enabled) {
      menu_model_.SetIconForCommandId(
          IDC_CONTENT_CONTEXT_OPEN_IN_READING_MODE,
          ui::ImageModel::FromVectorIcon(features::IsRoundedIconsEnabled()
                                             ? kMenuBookIcon
                                             : kMenuBookChromeRefreshOldIcon,
                                         ui::kColorMenuIcon, kTabMenuIconSize));
    }

    if (features::IsReadAnythingImprovedUiEnabled()) {
      menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_LISTEN_TO_THIS_PAGE,
                                      IDS_CONTENT_CONTEXT_LISTEN_TO_THIS_PAGE);
      if (is_menu_simplification_enabled) {
        menu_model_.SetIconForCommandId(
            IDC_CONTENT_CONTEXT_LISTEN_TO_THIS_PAGE,
            ui::ImageModel::FromVectorIcon(kPlayCircleIcon, ui::kColorMenuIcon,
                                           kTabMenuIconSize));
      }
    }
  }
}

void RenderViewContextMenu::AppendSaveToMemoryBanksItem() {
  if (base::FeatureList::IsEnabled(context_hub::features::kMemoryBanks) &&
      !menu_model_.GetIndexOfCommandId(IDC_CONTENT_CONTEXT_SAVE_TO_MEMORY_BANKS)
           .has_value()) {
    menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_SAVE_TO_MEMORY_BANKS,
                                    IDS_CONTENT_CONTEXT_SAVE_TO_MEMORY_BANKS);
  }
}

void RenderViewContextMenu::AppendBrowseMemoryBanksItem() {
  if (base::FeatureList::IsEnabled(context_hub::features::kMemoryBanks) &&
      base::FeatureList::IsEnabled(
          browser::context_hub::mojom::kMemoryBanksSearchPalette) &&
      !menu_model_.GetIndexOfCommandId(IDC_CONTENT_CONTEXT_BROWSE_MEMORY_BANKS)
           .has_value()) {
    menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_BROWSE_MEMORY_BANKS,
                                    IDS_CONTENT_CONTEXT_BROWSE_MEMORY_BANKS);
  }
}

bool RenderViewContextMenu::CanSaveImageToMemoryBanks() const {
  return params_.media_type == ContextMenuDataMediaType::kImage &&
         params_.has_image_contents && params_.src_url.SchemeIsHTTPOrHTTPS();
}

void RenderViewContextMenu::AppendGlicItems() {
  if (IsAnyGlicWebContents(this)) {
    menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_RELOAD_GLIC,
                                    IDS_CONTENT_CONTEXT_RELOAD);
    menu_model_.SetElementIdentifierAt(
        menu_model_.GetIndexOfCommandId(IDC_CONTENT_CONTEXT_RELOAD_GLIC)
            .value(),
        kGlicReloadMenuItem);
    if (base::FeatureList::IsEnabled(features::kGlicArchiveConversation)) {
      // Archive  Glic conversation.
      menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_ARCHIVE_GLIC,
                                      IDS_CONTENT_CONTEXT_ARCHIVE_GLIC);
      menu_model_.SetElementIdentifierAt(
          menu_model_.GetIndexOfCommandId(IDC_CONTENT_CONTEXT_ARCHIVE_GLIC)
              .value(),
          kGlicArchiveConversationMenuItem);
    }
  }
}

void RenderViewContextMenu::AppendRotationItems() {
  if (params_.media_flags & ContextMenuData::kMediaCanRotate) {
    menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
    menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_ROTATECW,
                                    IDS_CONTENT_CONTEXT_ROTATECW);
    menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_ROTATECCW,
                                    IDS_CONTENT_CONTEXT_ROTATECCW);
  }
}

void RenderViewContextMenu::AppendSearchProvider() {
  CHECK(browser_context_, base::NotFatalUntil::M163);

  if (!IsSearchAllowedByPolicy()) {
    return;
  }

  if (features::IsMenuSimplificationEnabled() &&
      (IsPasswordField() || params_.form_control_type ==
                                blink::mojom::FormControlType::kInputEmail)) {
    return;
  }

  base::TrimWhitespace(params_.selection_text, base::TRIM_ALL,
                       &params_.selection_text);
  if (params_.selection_text.empty()) {
    return;
  }

  base::ReplaceChars(params_.selection_text, AutocompleteInput::kInvalidChars,
                     u" ", &params_.selection_text);

  AutocompleteMatch match;
  AutocompleteClassifierFactory::GetForProfile(GetProfile())
      ->Classify(params_.selection_text, false, false,
                 metrics::OmniboxEventProto::INVALID_SPEC, &match, nullptr);
  selection_navigation_url_ = match.destination_url;
  if (!selection_navigation_url_.is_valid()) {
    return;
  }

  std::u16string printable_selection_text = PrintableSelectionText();
  EscapeAmpersands(&printable_selection_text);

  if (AutocompleteMatch::IsSearchType(match.type)) {
    const TemplateURL* const default_provider =
        TemplateURLServiceFactory::GetForProfile(GetProfile())
            ->GetDefaultSearchProvider();
    if (!default_provider) {
      return;
    }

    if (!params_.properties.contains(
            prefs::kDefaultSearchProviderContextMenuAccessAllowed)) {
      return;
    }

    // When the Lens text selection entrypoint flag is enabled, checking for the
    // availability of Lens requires the browser, so hide the menu item if the
    // flag is enabled and there is no browser (e.g. when selecting in the side
    // panel). However, show the menu item in print preview.
    if (!lens::features::
            IsLensOverlayTextSelectionContextMenuEntrypointEnabled() ||
        GetBrowser() || IsPrintPreviewContent(current_url_)) {
      menu_model_.AddItem(
          IDC_CONTENT_CONTEXT_SEARCHWEBFOR,
          l10n_util::GetStringFUTF16(IDS_CONTENT_CONTEXT_SEARCHWEBFOR,
                                     default_provider->short_name(),
                                     printable_selection_text));
      menu_model_.SetElementIdentifierAt(
          menu_model_.GetIndexOfCommandId(IDC_CONTENT_CONTEXT_SEARCHWEBFOR)
              .value(),
          kSearchForTextItem);
      if (features::IsMenuSimplificationEnabled()) {
        menu_model_.SetIconForCommandId(
            IDC_CONTENT_CONTEXT_SEARCHWEBFOR,
            ui::ImageModel::FromVectorIcon(
                features::IsRoundedIconsEnabled()
                    ? vector_icons::kSearchIcon
                    : vector_icons::kSearchChromeRefreshOldIcon,
                ui::kColorMenuIcon, kTabMenuIconSize));
      }
    }
  } else {
    if ((selection_navigation_url_ != params_.link_url) &&
        ChildProcessSecurityPolicy::GetInstance()->IsWebSafeScheme(
            selection_navigation_url_.GetScheme())) {
      menu_model_.AddItem(
          IDC_CONTENT_CONTEXT_GOTOURL,
          l10n_util::GetStringFUTF16(IDS_CONTENT_CONTEXT_GOTOURL,
                                     printable_selection_text));
    }
  }
}

void RenderViewContextMenu::AppendSpellingAndSearchSuggestionItems() {
  const bool use_spelling = !IsRunningInForcedAppMode();
  if (use_spelling) {
    AppendSpellingSuggestionItems();
  }

  if (!params_.misspelled_word.empty() &&
      !features::IsMenuSimplificationEnabled()) {
    bool show_glic = !params_.selection_text.empty();
    const bool glic_below_search =
        base::FeatureList::IsEnabled(features::kGlicContextMenuBelowSearch);
    if (show_glic && !glic_below_search) {
      MaybeAppendOpenGlicItem(/*add_separator=*/false);
    }
    AppendSearchProvider();
    if (show_glic && glic_below_search) {
      MaybeAppendOpenGlicItem(/*add_separator=*/false);
    }
    menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
  }
  bool render_separator = false;
  if (params_.misspelled_word.empty()) {
    if ((!params_.form_control_type ||
         DoesFormControlTypeSupportEmoji(*params_.form_control_type)) &&
        ui::IsEmojiPanelSupported()) {
      render_separator = true;
      menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_EMOJI,
                                      IDS_CONTENT_CONTEXT_EMOJI);
    }
  }
#if BUILDFLAG(ENABLE_COMPOSE)
  RenderFrameHost* render_frame_host = GetRenderFrameHost();
  if (render_frame_host) {
    auto* compose_client = GetChromeComposeClient();
    if (compose_client &&
        compose_client->ShouldTriggerContextMenu(render_frame_host, params_)) {
      compose::LogComposeContextMenuCtr(
          compose::ComposeContextMenuCtrEvent::kMenuItemDisplayed);
      base::RecordAction(
          base::UserMetricsAction("Compose.ContextMenu.ItemSeen"));
      menu_model_.AddItemWithStringId(IDC_CONTEXT_COMPOSE,
                                      IDS_COMPOSE_CONTEXT_MENU_TEXT);
      menu_model_.SetElementIdentifierAt(
          menu_model_.GetIndexOfCommandId(IDC_CONTEXT_COMPOSE).value(),
          kComposeMenuItem);
      render_separator = true;
    }

    AppendDictationItems();
  }
#endif  // BUILDFLAG(ENABLE_COMPOSE)
  if (render_separator) {
    menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
  }
}

void RenderViewContextMenu::AppendOtherEditableItems() {
// 'Undo' and 'Redo' for text input with no suggestions and no text selected.
// We make an exception for OS X as context clicking will select the closest
// word. In this case both items are always shown.
#if BUILDFLAG(IS_MAC)
  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_UNDO,
                                  IDS_CONTENT_CONTEXT_UNDO);
  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_REDO,
                                  IDS_CONTENT_CONTEXT_REDO);
  menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
#else
  // Also want to show 'Undo' and 'Redo' if 'Emoji' is the only item in the menu
  // so far.
  if (!IsDevToolsURL(params_.page_url) &&
      !content_type_->SupportsGroup(ContextMenuContentType::ITEM_GROUP_PRINT) &&
      (!menu_model_.GetItemCount() ||
       menu_model_.GetIndexOfCommandId(IDC_CONTENT_CONTEXT_EMOJI)
           .has_value())) {
    menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_UNDO,
                                    IDS_CONTENT_CONTEXT_UNDO);
    menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_REDO,
                                    IDS_CONTENT_CONTEXT_REDO);
    menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
  }
#endif

  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_CUT,
                                  IDS_CONTENT_CONTEXT_CUT);
  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_COPY,
                                  IDS_CONTENT_CONTEXT_COPY);
  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_PASTE,
                                  IDS_CONTENT_CONTEXT_PASTE);

  const bool has_misspelled_word = !params_.misspelled_word.empty();
  if (!has_misspelled_word) {
    menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_PASTE_AND_MATCH_STYLE,
                                    IDS_CONTENT_CONTEXT_PASTE_AND_MATCH_STYLE);
  }

#if BUILDFLAG(IS_CHROMEOS)
  // Insert a submenu of clipboard history descriptors.
  // `submenu_model_` is a class member. Therefore, it is safe to use `this`
  // pointer in the callback.
  submenu_model_ = chromeos::clipboard_history::ClipboardHistorySubmenuModel::
      CreateClipboardHistorySubmenuModel(
          chromeos::clipboard_history::ShowSource::kRenderViewContextSubmenu,
          base::BindRepeating(&RenderViewContextMenu::ShowClipboardHistoryMenu,
                              base::Unretained(this)),
          base::BindRepeating(&RenderViewContextMenu::PasteClipboardHistoryItem,
                              base::Unretained(this)));
  menu_model_.AddSubMenuWithStringId(IDC_CONTENT_PASTE_FROM_CLIPBOARD,
                                     IDS_CONTEXT_MENU_PASTE_FROM_CLIPBOARD,
                                     submenu_model_.get());
#endif  // BUILDFLAG(IS_CHROMEOS)

  if (!has_misspelled_word) {
    menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_SELECTALL,
                                    IDS_CONTENT_CONTEXT_SELECTALL);
  }

  if (features::IsMenuSimplificationEnabled() &&
      !params_.selection_text.empty()) {
    const bool glic_below_search =
        base::FeatureList::IsEnabled(features::kGlicContextMenuBelowSearch);
    menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
    if (!glic_below_search) {
      MaybeAppendOpenGlicItem(/*add_separator=*/false);
    }
    AppendSearchProvider();
    if (glic_below_search) {
      MaybeAppendOpenGlicItem(/*add_separator=*/false);
    }
    // Glic and search should be within the same section in the menu.
    if (glic_item_shown_ || HasSearchProviderItem(menu_model_)) {
      menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
    }
    AppendPrintItem();
    AppendTranslateOrPartialTranslateItem();
  }

  if (!menu_model_.GetIndexOfCommandId(IDC_CONTENT_CONTEXT_OPEN_IN_READING_MODE)
           .has_value()) {
    AppendReadAnythingItem();
  }

  menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
}

void RenderViewContextMenu::AppendLanguageSettings() {
  if (features::IsMenuSimplificationEnabled() && IsPasswordField()) {
    return;
  }

  const bool use_spelling = !IsRunningInForcedAppMode();
  if (!use_spelling) {
    return;
  }

#if BUILDFLAG(IS_MAC)
  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_LANGUAGE_SETTINGS,
                                  IDS_CONTENT_CONTEXT_LANGUAGE_SETTINGS);
#else
  if (!spelling_options_submenu_observer_) {
    const int kLanguageRadioGroup = 1;
    spelling_options_submenu_observer_ =
        std::make_unique<SpellingOptionsSubMenuObserver>(this, this,
                                                         kLanguageRadioGroup);
  }

  spelling_options_submenu_observer_->InitMenu(params_);
  observers_.AddObserver(spelling_options_submenu_observer_.get());
#endif
}

void RenderViewContextMenu::AppendSpellingSuggestionItems() {
  if (features::IsMenuSimplificationEnabled() && IsPasswordField()) {
    return;
  }

  if (!spelling_suggestions_menu_observer_) {
    spelling_suggestions_menu_observer_ =
        std::make_unique<SpellingMenuObserver>(this);
  }
  observers_.AddObserver(spelling_suggestions_menu_observer_.get());
  spelling_suggestions_menu_observer_->InitMenu(params_);
}

bool RenderViewContextMenu::AppendAccessibilityLabelsItems() {
  menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
  if (!accessibility_labels_menu_observer_) {
    accessibility_labels_menu_observer_ =
        std::make_unique<AccessibilityLabelsMenuObserver>(this);
  }
  observers_.AddObserver(accessibility_labels_menu_observer_.get());
  accessibility_labels_menu_observer_->InitMenu(params_);
  return accessibility_labels_menu_observer_->ShouldShowLabelsItem();
}

void RenderViewContextMenu::AppendDictationItems() {
  if (!base::FeatureList::IsEnabled(dictation::kDictation)) {
    return;
  }

  if (!params_.misspelled_word.empty()) {
    return;
  }

  if (!dictation_menu_observer_) {
    dictation_menu_observer_ =
        std::make_unique<dictation::DictationMenuObserver>(this);
  }
  observers_.AddObserver(dictation_menu_observer_.get());
  dictation_menu_observer_->InitMenu(params_);

  auto index = menu_model_.GetIndexOfCommandId(IDC_CONTENT_CONTEXT_DICTATION);
  if (index.has_value()) {
    menu_model_.SetIsNewFeatureAt(
        index.value(), UserEducationService::MaybeShowNewBadge(
                           GetBrowserContext(), dictation::kDictation));
  }
}

void RenderViewContextMenu::AppendProtocolHandlerSubMenu() {
  const custom_handlers::ProtocolHandlerRegistry::ProtocolHandlerList handlers =
      GetHandlersForLinkUrl();
  if (handlers.empty()) {
    return;
  }

  protocol_handler_registry_observation_.Observe(
      protocol_handler_registry_.get());
  is_protocol_submenu_valid_ = true;

  size_t max = IDC_CONTENT_CONTEXT_PROTOCOL_HANDLER_LAST -
               IDC_CONTENT_CONTEXT_PROTOCOL_HANDLER_FIRST;
  for (size_t i = 0; i < handlers.size() && i <= max; i++) {
    protocol_handler_submenu_model_.AddItem(
        IDC_CONTENT_CONTEXT_PROTOCOL_HANDLER_FIRST + i,
        base::UTF8ToUTF16(handlers[i].url().GetHost()));
  }
  protocol_handler_submenu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
  protocol_handler_submenu_model_.AddItem(
      IDC_CONTENT_CONTEXT_PROTOCOL_HANDLER_SETTINGS,
      l10n_util::GetStringUTF16(IDS_CONTENT_CONTEXT_OPENLINKWITH_CONFIGURE));

  menu_model_.AddSubMenu(
      IDC_CONTENT_CONTEXT_OPENLINKWITH,
      l10n_util::GetStringUTF16(IDS_CONTENT_CONTEXT_OPENLINKWITH),
      &protocol_handler_submenu_model_);
}

void RenderViewContextMenu::AppendSharingItems() {
  size_t items_initial = menu_model_.GetItemCount();
  menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
  // Check if the starting separator got added.
  size_t items_before_sharing = menu_model_.GetItemCount();
  bool starting_separator_added = items_before_sharing > items_initial;

  // Add an ending separator if there are sharing items, otherwise remove the
  // starting separator iff we added one above.
  size_t sharing_items = menu_model_.GetItemCount() - items_before_sharing;
  if (sharing_items > 0) {
    menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
  } else if (starting_separator_added) {
    menu_model_.RemoveItemAt(items_initial);
  }
}

void RenderViewContextMenu::AppendRegionSearchItem() {
  auto* entry_point_controller =
      GetBrowser() ? lens::LensOverlayEntryPointController::From(GetBrowser())
                   : nullptr;
  ui::ImageModel icon = GetLensContextMenuIcon();

  if (entry_point_controller && entry_point_controller->IsEnabled()) {
    // If the entrypoint is ephermally hidden, exit early so the item is not
    // added.
    if (!entry_point_controller->AreVisible()) {
      return;
    }

    Profile* const profile = GetProfile();
    const bool show_ask_google =
        contextual_tasks::ShouldShowAskGoogleContextMenu(profile);
    const bool use_submenu =
        contextual_tasks::ShouldUseContextualTasksContextMenuSubmenu(profile);
    ui::SimpleMenuModel* target_model =
        use_submenu ? &contextual_tasks_submenu_model_ : &menu_model_;

    const ui::ImageModel ask_google_icon = ui::ImageModel::FromVectorIcon(
        features::IsRoundedIconsEnabled() ? omnibox::kSearchSparkIcon
                                          : omnibox::kSearchSparkOldIcon,
        ui::kColorMenuIcon, kTabMenuIconSize);

    if (show_ask_google) {
      target_model->AddItemWithStringIdAndIcon(
          IDC_CONTENT_CONTEXT_ASK_GOOGLE_ABOUT_THIS_PAGE,
          IDS_CONTEXTUAL_SEARCH_ASK_GOOGLE_ABOUT_THIS_PAGE, ask_google_icon);
      const int ask_google_command_index =
          target_model
              ->GetIndexOfCommandId(
                  IDC_CONTENT_CONTEXT_ASK_GOOGLE_ABOUT_THIS_PAGE)
              .value();
      target_model->SetElementIdentifierAt(ask_google_command_index,
                                           kAskGoogleAboutThisPageItem);
      target_model->SetIsNewFeatureAt(
          ask_google_command_index,
          UserEducationService::MaybeShowNewBadge(
              GetBrowserContext(),
              contextual_tasks::kContextualTasksUpdatedEntryPoints));
    }

    target_model->AddItemWithStringIdAndIcon(
        IDC_CONTENT_CONTEXT_LENS_REGION_SEARCH,
        lens::GetLensOverlayEntrypointLabelAltIds(/*is_context_menu=*/true),
        icon);
    const int command_index =
        target_model
            ->GetIndexOfCommandId(IDC_CONTENT_CONTEXT_LENS_REGION_SEARCH)
            .value();
    target_model->SetElementIdentifierAt(command_index, kRegionSearchItem);

    // If using the submenu, attach it to the parent menu model.
    if (use_submenu) {
      menu_model_.AddSubMenuWithStringIdAndIcon(
          IDC_CONTENT_CONTEXT_CONTEXTUAL_TASKS_SUBMENU,
          IDS_CONTEXTUAL_SEARCH_SEARCH_WITH_GOOGLE,
          &contextual_tasks_submenu_model_, ask_google_icon);
      const int submenu_index =
          menu_model_
              .GetIndexOfCommandId(IDC_CONTENT_CONTEXT_CONTEXTUAL_TASKS_SUBMENU)
              .value();
      menu_model_.SetElementIdentifierAt(submenu_index,
                                         kContextualTasksSubmenuItem);
    }

    return;
  }

  // GetImageSearchProvider can return null in unit tests or when the default
  // search provider is disabled by policy. In these cases, we align with the
  // search web for image menu item by not adding the region search menu item.
  const TemplateURL* provider = GetImageSearchProvider();
  if (provider) {
    const int region_search_idc = GetRegionSearchIdc();
    const int resource_id = IDS_CONTENT_CONTEXT_LENS_REGION_SEARCH;

    ui::ImageModel fallback_icon = icon;
    if (!lens::IsDefaultSearchProviderGoogleForLens(GetProfile())) {
      fallback_icon = ui::ImageModel();
    }

    menu_model_.AddItemWithIcon(
        region_search_idc,
        l10n_util::GetStringFUTF16(resource_id,
                                   GetImageSearchProviderName(provider)),
        fallback_icon);

    menu_model_.SetElementIdentifierAt(
        menu_model_.GetIndexOfCommandId(region_search_idc).value(),
        kRegionSearchItem);

    MaybePrepareForLensQuery();
  }
}

void RenderViewContextMenu::AppendLiveCaptionItem() {
  if (captions::IsLiveCaptionFeatureSupported() &&
      base::FeatureList::IsEnabled(media::kLiveCaptionRightClick)) {
    PrefService* prefs = GetPrefs(browser_context_);
    int string_id = prefs->GetBoolean(prefs::kLiveCaptionEnabled)
                        ? IDS_CONTENT_CONTEXT_LIVE_CAPTION_DISABLE
                        : IDS_CONTENT_CONTEXT_LIVE_CAPTION_ENABLE;
    menu_model_.AddItemWithStringId(IDC_LIVE_CAPTION, string_id);
  }
}

// Menu delegate functions -----------------------------------------------------

bool RenderViewContextMenu::IsCommandIdEnabled(int id) const {
#if BUILDFLAG(IS_CHROMEOS)
  // Disable context menu in locked fullscreen mode to prevent users from
  // exiting this mode (the menu is not really disabled as the user can still
  // open it, but all the individual context menu entries are disabled / greyed
  // out). We also extend the same restrictions with or without locked
  // fullscreen mode for OnTask to enforce consistency in UX, with the exception
  // of page navigation commands as well as extension ones being enabled in this
  // setup (only relevant for non-web browser scenarios).
  //
  // NOTE: If new commands are being added, please disable them by default and
  // notify the ChromeOS team by filing a bug under this component --
  // b/?q=componentid:1389107.
  BrowserWindowInterface* const browser_window = GetBrowser();
  if (features::IsUseUnifiedLockedStateControllerEnabled()) {
    if (browser_window && !chromeos::LockedStateController::From(browser_window)
                               ->IsCommandIdEnabled(id)) {
      return false;
    }
  } else {
    bool should_disable_command_for_locked_fullscreen_or_on_task = false;
    if (browser_window &&
        platform_util::IsBrowserLockedFullscreen(browser_window)) {
      should_disable_command_for_locked_fullscreen_or_on_task = true;
    }
    if (browser_window &&
        ash::boca::OnTaskLockedController::From(browser_window)
            ->is_locked_for_on_task()) {
      bool is_page_nav_command =
          (id == IDC_BACK) || (id == IDC_FORWARD) || (id == IDC_RELOAD);
      bool is_allowed_content_context_command =
          (id == IDC_CONTENT_CONTEXT_COPYIMAGE) ||
          (id == IDC_CONTENT_CONTEXT_COPYIMAGELOCATION);
      should_disable_command_for_locked_fullscreen_or_on_task =
          !is_page_nav_command && !is_allowed_content_context_command &&
          !ContextMenuMatcher::IsExtensionsCustomCommandId(id);
    }
    if (should_disable_command_for_locked_fullscreen_or_on_task) {
      return false;
    }
  }
#endif

  bool enabled = false;
  if (RenderViewContextMenuBase::IsCommandIdKnown(id, &enabled)) {
    return enabled;
  }

  CoreTabHelper* core_tab_helper =
      CoreTabHelper::FromWebContents(source_web_contents_);
  int content_restrictions = 0;
  if (core_tab_helper) {
    content_restrictions = core_tab_helper->content_restrictions();
  }
  if (id == IDC_PRINT && (content_restrictions & CONTENT_RESTRICTION_PRINT)) {
    return false;
  }

  if (id == IDC_SAVE_PAGE &&
      (content_restrictions & CONTENT_RESTRICTION_SAVE)) {
    return false;
  }

  PrefService* prefs = GetPrefs(browser_context_);

  // Allow Spell Check language items on sub menu for text area context menu.
  if ((id >= IDC_SPELLCHECK_LANGUAGES_FIRST) &&
      (id <= IDC_SPELLCHECK_LANGUAGES_LAST)) {
    return prefs->GetBoolean(spellcheck::prefs::kSpellCheckEnable);
  }

  // Extension items.
  if (ContextMenuMatcher::IsExtensionsCustomCommandId(id)) {
    return extension_items_.IsCommandIdEnabled(id);
  }

  if (id >= IDC_CONTENT_CONTEXT_PROTOCOL_HANDLER_FIRST &&
      id <= IDC_CONTENT_CONTEXT_PROTOCOL_HANDLER_LAST) {
    return true;
  }

  if (id >= IDC_OPEN_LINK_IN_PROFILE_FIRST &&
      id <= IDC_OPEN_LINK_IN_PROFILE_LAST) {
    return params_.link_url.is_valid();
  }

  // On ChromeOS a dedicated OTR profile is used for captive portal signin to
  // protect user privacy. Since some policies prevent Incognito browsing,
  // disable options that trigger navigation in the context menu.
  bool navigation_allowed = true;
#if BUILDFLAG(IS_CHROMEOS)
  Profile* profile = GetProfile();
  if (IsCaptivePortalProfile(profile)) {
    navigation_allowed = false;
  }
#endif
  bool isolated_mode_enabled =
      enterprise_isolated_mode::IsolatedModeReplacesIncognito(GetProfile());

  switch (id) {
    case IDC_BACK:
      return embedder_web_contents_->GetController().CanGoBack();

    case IDC_FORWARD:
      return embedder_web_contents_->GetController().CanGoForward();

    case IDC_RELOAD:
      return IsReloadEnabled();

    case IDC_LIVE_CAPTION:
      return true;

    case IDC_VIEW_SOURCE:
    case IDC_CONTENT_CONTEXT_VIEWFRAMESOURCE:
      return IsViewSourceEnabled();

    case IDC_CONTENT_CONTEXT_INSPECTELEMENT:
    case IDC_CONTENT_CONTEXT_INSPECTBACKGROUNDPAGE:
    case IDC_CONTENT_CONTEXT_INSPECTELEMENT_WITH_DEVTOOLS:
    case IDC_CONTENT_CONTEXT_RELOAD_PACKAGED_APP:
    case IDC_CONTENT_CONTEXT_RESTART_PACKAGED_APP:
      return IsDevCommandEnabled(id);

    case IDC_CONTENT_CONTEXT_TRANSLATE:
      return navigation_allowed && IsTranslateEnabled();

    case IDC_CONTENT_CONTEXT_PARTIAL_TRANSLATE:
      return navigation_allowed;

    case IDC_CONTENT_CONTEXT_OPENLINKBOOKMARKAPP:
    case IDC_CONTENT_CONTEXT_OPENLINKINPROFILE:
    case IDC_CONTENT_CONTEXT_OPENLINKNEWTAB:
    case IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW:
      return navigation_allowed && params_.link_url.is_valid() &&
             IsOpenLinkAllowedByDlp(params_.link_url);

    case IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW:
      return navigation_allowed && params_.link_url.is_valid() &&
             params_.link_url.IsStandard() &&
             IsOpenLinkAllowedByDlp(params_.link_url);

    case IDC_CONTENT_CONTEXT_COPYLINKLOCATION:
      return params_.unfiltered_link_url.is_valid();

    case IDC_CONTENT_CONTEXT_ADD_LINK_TO_READING_LIST:
      return GetLoadedReadingListModelForUrl(browser_context_,
                                             params_.link_url) != nullptr;

    case IDC_CONTENT_CONTEXT_COPYLINKTEXT:
      return true;

    case IDC_CONTENT_CONTEXT_SAVELINKAS:
      return IsSaveLinkAsEnabled();

    case IDC_CONTENT_CONTEXT_SAVEIMAGEAS:
      return IsSaveImageAsEnabled();

    // The images shown in the most visited thumbnails can't be opened or
    // searched for conventionally.
    case IDC_CONTENT_CONTEXT_OPEN_ORIGINAL_IMAGE_NEW_TAB:
    case IDC_CONTENT_CONTEXT_LOAD_IMAGE:
    case IDC_CONTENT_CONTEXT_OPENIMAGENEWTAB:
    case IDC_CONTENT_CONTEXT_SEARCHWEBFORIMAGE:
    case IDC_CONTENT_CONTEXT_SEARCHLENSFORIMAGE:
    case IDC_CONTENT_CONTEXT_GLICSHAREIMAGE:
      return navigation_allowed && params_.src_url.is_valid() &&
             (params_.src_url.GetScheme() != content::kChromeUIScheme);

    case IDC_CONTENT_CONTEXT_COPYIMAGE:
      return params_.has_image_contents;

    // Loop command should be disabled if the player is in an error state.
    case IDC_CONTENT_CONTEXT_LOOP:
      return (params_.media_flags & ContextMenuData::kMediaCanLoop) != 0 &&
             (params_.media_flags & ContextMenuData::kMediaInError) == 0;

    case IDC_CONTENT_CONTEXT_CONTROLS:
      return (params_.media_flags & ContextMenuData::kMediaCanToggleControls) !=
             0;

    case IDC_CONTENT_CONTEXT_ROTATECW:
    case IDC_CONTENT_CONTEXT_ROTATECCW: {
      // Rotate commands should be disabled when in PDF Viewer's Presentation
      // mode.
      bool is_pdf_viewer_fullscreen =
          IsFrameInPdfViewer(GetRenderFrameHost()) && IsHTML5Fullscreen();
      return !is_pdf_viewer_fullscreen &&
             (params_.media_flags & ContextMenuData::kMediaCanRotate) != 0;
    }

    case IDC_CONTENT_CONTEXT_SAVEVIDEOFRAMEAS:
    case IDC_CONTENT_CONTEXT_COPYVIDEOFRAME:
    case IDC_CONTENT_CONTEXT_SEARCHLENSFORVIDEOFRAME:
    case IDC_CONTENT_CONTEXT_SEARCHWEBFORVIDEOFRAME:
      return IsVideoFrameItemEnabled(id);

    case IDC_CONTENT_CONTEXT_COPYAVLOCATION:
      return params_.src_url.is_valid() && !params_.src_url.SchemeIsBlob();

    case IDC_CONTENT_CONTEXT_COPYIMAGELOCATION:
      return params_.src_url.is_valid();

    case IDC_CONTENT_CONTEXT_SAVEAVAS:
    case IDC_CONTENT_CONTEXT_SAVEPLUGINAS:
      return IsSaveAsEnabled();

    case IDC_CONTENT_CONTEXT_OPENAVNEWTAB:
      // Currently, a media element can be opened in a new tab iff it can
      // be saved. So rather than duplicating the MediaCanSave flag, we rely
      // on that here. `src_url` may be empty, e.g. for a data: URL too long to
      // be sent over Mojo.
      return navigation_allowed && params_.src_url.is_valid() &&
             !!(params_.media_flags & ContextMenuData::kMediaCanSave);

    case IDC_SAVE_PAGE:
      return IsSavePageEnabled();

    case IDC_CONTENT_CONTEXT_RELOADFRAME:
      return params_.is_subframe &&
             params_.frame_url.DeprecatedGetOriginAsURL() !=
                 chrome::kChromeUIPrintURL;

    case IDC_CONTENT_CONTEXT_UNDO:
      return !!(params_.edit_flags & ContextMenuDataEditFlags::kCanUndo);

    case IDC_CONTENT_CONTEXT_REDO:
      return !!(params_.edit_flags & ContextMenuDataEditFlags::kCanRedo);

    case IDC_CONTENT_CONTEXT_CUT:
      return !!(params_.edit_flags & ContextMenuDataEditFlags::kCanCut);

    case IDC_CONTENT_CONTEXT_COPY:
      return !!(params_.edit_flags & ContextMenuDataEditFlags::kCanCopy);

    case IDC_CONTENT_CONTEXT_PASTE:
      return IsPasteEnabled();

    case IDC_CONTENT_CONTEXT_PASTE_AND_MATCH_STYLE:
      return IsPasteAndMatchStyleEnabled();

    case IDC_CONTENT_CONTEXT_DELETE:
      return !!(params_.edit_flags & ContextMenuDataEditFlags::kCanDelete);

    case IDC_CONTENT_CONTEXT_SELECTALL:
      return !!(params_.edit_flags & ContextMenuDataEditFlags::kCanSelectAll);

    case IDC_CONTENT_CONTEXT_OPENLINKOFFTHERECORD: {
      return navigation_allowed &&
             IsOpenLinkOTREnabled(GetProfile(), params_.link_url) &&
             !isolated_mode_enabled;
    }

    case IDC_CONTENT_CONTEXT_OPENLINK_ISOLATED: {
      return navigation_allowed && isolated_mode_enabled;
    }

    case IDC_PRINT:
      return IsPrintPreviewEnabled();

    case IDC_CONTENT_CONTEXT_SEARCHWEBFOR:
    case IDC_CONTENT_CONTEXT_SEARCHWEBFORNEWTAB:
      return navigation_allowed &&
             IsOpenLinkAllowedByDlp(selection_navigation_url_);

    case IDC_CONTENT_CONTEXT_GOTOURL:
      return navigation_allowed &&
             IsOpenLinkAllowedByDlp(selection_navigation_url_);

    case IDC_CONTENT_CONTEXT_LANGUAGE_SETTINGS:
    case IDC_SEND_TAB_TO_SELF:
      return true;

    case IDC_CONTENT_CONTEXT_LENS_REGION_SEARCH:
    case IDC_CONTENT_CONTEXT_ASK_GOOGLE_ABOUT_THIS_PAGE:
    case IDC_CONTENT_CONTEXT_WEB_REGION_SEARCH:
      // These region search items will not be added if there is no default
      // search provider available.
      return navigation_allowed;

    case IDC_CONTENT_CONTEXT_GENERATE_QR_CODE:
      return IsQRCodeGeneratorEnabled();

    case IDC_CONTENT_CONTEXT_SHARING_SUBMENU:
      return true;

    case IDC_CHECK_SPELLING_WHILE_TYPING:
      return prefs->GetBoolean(spellcheck::prefs::kSpellCheckEnable);

#if !BUILDFLAG(IS_MAC) && BUILDFLAG(IS_POSIX)
    // TODO(suzhe): this should not be enabled for password fields.
    case IDC_INPUT_METHODS_MENU:
      return true;
#endif

    case IDC_CONTENT_CONTEXT_CONTEXTUAL_TASKS_SUBMENU:
    case IDC_CONTENT_CONTEXT_VIDEO_FRAME:
    case IDC_SPELLCHECK_MENU:
    case IDC_CONTENT_CONTEXT_OPENLINKWITH:
    case IDC_CONTENT_CONTEXT_PROTOCOL_HANDLER_SETTINGS:
    case IDC_CONTENT_CONTEXT_GENERATEPASSWORD:
    case IDC_CONTENT_CONTEXT_SHOWALLSAVEDPASSWORDS:
    case IDC_CONTENT_CONTEXT_USE_PASSKEY_FROM_ANOTHER_DEVICE:
      return true;

    case IDC_ROUTE_MEDIA:
      return IsRouteMediaEnabled();

    case IDC_CONTENT_CONTEXT_OPEN_IN_READING_MODE:
    case IDC_CONTENT_CONTEXT_LISTEN_TO_THIS_PAGE:
      return navigation_allowed;

    case IDC_CONTENT_CONTEXT_RELOAD_GLIC:
    case IDC_CONTENT_CONTEXT_ARCHIVE_GLIC:
    case IDC_CONTENT_CONTEXT_GLIC:
    case IDC_CONTENT_CONTEXT_GLIC_SMART_SUGGESTION:
    case IDC_CONTENT_CONTEXT_INDIGO:
      return true;

    case IDC_CONTENT_CONTEXT_EXIT_FULLSCREEN:
      return true;

    case IDC_CONTENT_CONTEXT_PICTUREINPICTURE:
      return !!(params_.media_flags &
                ContextMenuData::kMediaCanPictureInPicture);

    case IDC_CONTENT_CONTEXT_EMOJI:
      return params_.is_editable;
    case IDC_CONTEXT_COMPOSE:
      return params_.is_editable;

    case IDC_CONTENT_CONTEXT_START_SMART_SELECTION_ACTION1:
    case IDC_CONTENT_CONTEXT_START_SMART_SELECTION_ACTION1 + 1:
    case IDC_CONTENT_CONTEXT_START_SMART_SELECTION_ACTION1 + 2:
    case IDC_CONTENT_CONTEXT_START_SMART_SELECTION_ACTION1 + 3:
    case IDC_CONTENT_CONTEXT_START_SMART_SELECTION_ACTION1 + 4:
      return true;

    case IDC_CONTENT_CONTEXT_SAVE_TO_MEMORY_BANKS:
    case IDC_CONTENT_CONTEXT_BROWSE_MEMORY_BANKS:
      return true;

    case IDC_CONTENT_PASTE_FROM_CLIPBOARD:
#if BUILDFLAG(IS_CHROMEOS)
      return ash::ClipboardHistoryController::Get()->HasAvailableHistoryItems();
#else
      NOTREACHED() << "Unhandled id: " << id;
#endif

    default:
      DUMP_WILL_BE_NOTREACHED() << "Unhandled id: " << id;
      return false;
  }
}

bool RenderViewContextMenu::IsCommandIdChecked(int id) const {
  if (RenderViewContextMenuBase::IsCommandIdChecked(id)) {
    return true;
  }

  // See if the video is set to looping.
  if (id == IDC_CONTENT_CONTEXT_LOOP) {
    return (params_.media_flags & ContextMenuData::kMediaLoop) != 0;
  }

  if (id == IDC_CONTENT_CONTEXT_CONTROLS) {
    return (params_.media_flags & ContextMenuData::kMediaControls) != 0;
  }

  if (id == IDC_CONTENT_CONTEXT_PICTUREINPICTURE) {
    return (params_.media_flags & ContextMenuData::kMediaPictureInPicture) != 0;
  }

  if (id == IDC_CONTENT_CONTEXT_EMOJI || id == IDC_CONTENT_CONTEXT_GLIC) {
    return false;
  }

  // Extension items.
  if (ContextMenuMatcher::IsExtensionsCustomCommandId(id)) {
    return extension_items_.IsCommandIdChecked(id);
  }

  return false;
}

bool RenderViewContextMenu::IsItemForCommandIdDynamic(int command_id) const {
  if (command_id == IDC_CONTENT_CONTEXT_PICTUREINPICTURE &&
      base::FeatureList::IsEnabled(features::kMenuSimplification)) {
    return true;
  }
  return RenderViewContextMenuBase::IsItemForCommandIdDynamic(command_id);
}

std::u16string RenderViewContextMenu::GetLabelForCommandId(
    int command_id) const {
  if (command_id == IDC_CONTENT_CONTEXT_PICTUREINPICTURE &&
      base::FeatureList::IsEnabled(features::kMenuSimplification)) {
    return l10n_util::GetStringUTF16(IDS_CONTENT_CONTEXT_PICTUREINPICTURE);
  }
  return RenderViewContextMenuBase::GetLabelForCommandId(command_id);
}

ui::ImageModel RenderViewContextMenu::GetIconForCommandId(
    int command_id) const {
  if (command_id == IDC_CONTENT_CONTEXT_PICTUREINPICTURE &&
      base::FeatureList::IsEnabled(features::kMenuSimplification)) {
    return ui::ImageModel::FromVectorIcon(
        IsCommandIdChecked(IDC_CONTENT_CONTEXT_PICTUREINPICTURE)
            ? features::IsRoundedIconsEnabled() ? vector_icons::kPipExitIcon
                                                : vector_icons::kPipExitOldIcon
        : features::IsRoundedIconsEnabled()
            ? vector_icons::kPictureInPictureIcon
            : vector_icons::kPictureInPictureOldIcon,
        ui::kColorMenuIcon, kTabMenuIconSize);
  }
  return RenderViewContextMenuBase::GetIconForCommandId(command_id);
}

bool RenderViewContextMenu::IsCommandIdVisible(int id) const {
  if (ContextMenuMatcher::IsExtensionsCustomCommandId(id)) {
    return extension_items_.IsCommandIdVisible(id);
  }
  return RenderViewContextMenuBase::IsCommandIdVisible(id);
}

void RenderViewContextMenu::OpenURLWithExtraHeaders(
    const GURL& url,
    const GURL& referring_url,
    const url::Origin& initiator,
    ui::mojom::WindowOpenDisposition disposition,
    ui::PageTransition transition,
    const std::string& extra_headers,
    bool started_from_context_menu,
    base::OnceCallback<void(content::NavigationHandle&)>
        navigation_handle_callback) {
  RenderViewContextMenuBase::OpenURLWithExtraHeaders(
      url, referring_url, initiator, disposition, transition, extra_headers,
      started_from_context_menu, std::move(navigation_handle_callback));
}

void RenderViewContextMenu::ExecuteCommand(int id, int event_flags) {
  RenderViewContextMenuBase::ExecuteCommand(id, event_flags);
  if (command_executed_) {
    return;
  }
  command_executed_ = true;

  // Process extension menu items.
  if (ContextMenuMatcher::IsExtensionsCustomCommandId(id)) {
    RenderFrameHost* render_frame_host = GetRenderFrameHost();
    if (render_frame_host) {
      extension_items_.ExecuteCommand(id, source_web_contents_,
                                      render_frame_host, params_);
    }
    return;
  }

  if (id >= IDC_CONTENT_CONTEXT_PROTOCOL_HANDLER_FIRST &&
      id <= IDC_CONTENT_CONTEXT_PROTOCOL_HANDLER_LAST) {
    ExecProtocolHandler(event_flags,
                        id - IDC_CONTENT_CONTEXT_PROTOCOL_HANDLER_FIRST);
    return;
  }

  if (id >= IDC_OPEN_LINK_IN_PROFILE_FIRST &&
      id <= IDC_OPEN_LINK_IN_PROFILE_LAST) {
    ExecOpenLinkInProfile(id - IDC_OPEN_LINK_IN_PROFILE_FIRST);
    return;
  }

  switch (id) {
    case IDC_CONTENT_CONTEXT_OPENLINKNEWTAB: {
      ui::mojom::WindowOpenDisposition new_tab_disposition =
          ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
      BrowserWindowInterface* browser = nullptr;
      if (IsInProgressiveWebApp()) {
        browser = FindNormalBrowser(GetProfile());
        new_tab_disposition =
            browser ? ui::mojom::WindowOpenDisposition::kNewForegroundTab
                    : ui::mojom::WindowOpenDisposition::kNewWindow;
      }

      OpenURLParams params = GetOpenURLParamsWithExtraHeaders(
          params_.link_url, params_.frame_url, GetInitiatorOrigin(),
          new_tab_disposition, ui::PAGE_TRANSITION_LINK,
          /*extra_headers=*/std::string(), /*started_from_context_menu=*/true);

      if (browser) {
        browser->OpenURL(
            params,
            page_load_metrics::NavigationInitiatorHolder::AttacherCallback(
                chrome_navigation_initiator::kContextMenuOpenLink));
      } else {
        source_web_contents_->OpenURL(
            params,
            page_load_metrics::NavigationInitiatorHolder::AttacherCallback(
                chrome_navigation_initiator::kContextMenuOpenLink));
      }
      break;
    }

    case IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW:
      CHECK(!IsInProgressiveWebApp(), base::NotFatalUntil::M163);
      OpenURLWithExtraHeaders(
          params_.link_url, params_.frame_url, GetInitiatorOrigin(),
          ui::mojom::WindowOpenDisposition::kNewWindow,
          ui::PAGE_TRANSITION_LINK,
          /*extra_headers=*/std::string(),
          /*started_from_context_menu=*/true,
          page_load_metrics::NavigationInitiatorHolder::AttacherCallback(
              chrome_navigation_initiator::kContextMenuOpenLink));
      break;

    case IDC_CONTENT_CONTEXT_OPENLINK_ISOLATED:
    case IDC_CONTENT_CONTEXT_OPENLINKOFFTHERECORD:
      // Pass along the |referring_url| so we can show it in browser UI. Note
      // that this won't and shouldn't be sent via the referrer header.
      // Note that PWA app windows are never incognito, we always open an
      // incognito browser tab.
      OpenURLWithExtraHeaders(
          params_.link_url, params_.frame_url, GetInitiatorOrigin(),
          ui::mojom::WindowOpenDisposition::kOffTheRecord,
          ui::PAGE_TRANSITION_LINK,
          /*extra_headers=*/std::string(),
          /*started_from_context_menu=*/true,
          page_load_metrics::NavigationInitiatorHolder::AttacherCallback(
              chrome_navigation_initiator::kContextMenuOpenLink));
      break;

    case IDC_CONTENT_CONTEXT_OPENLINKBOOKMARKAPP:
      ExecOpenWebApp();
      break;

    case IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW:
#if !BUILDFLAG(IS_ANDROID)
      OpenLinkInSplitView();
#endif  // !BUILDFLAG(IS_ANDROID)
      break;
    case IDC_CONTENT_CONTEXT_SAVELINKAS:
      CheckSupervisedUserURLFilterAndSaveLinkAs();
      break;

    case IDC_CONTENT_CONTEXT_SAVEAVAS:
    case IDC_CONTENT_CONTEXT_SAVEPLUGINAS:
    case IDC_CONTENT_CONTEXT_SAVEIMAGEAS:
      ExecSaveAs();
      break;

    case IDC_CONTENT_CONTEXT_COPYLINKLOCATION:
      WriteURLToClipboard(params_.unfiltered_link_url, id);
      break;

    case IDC_CONTENT_CONTEXT_ADD_LINK_TO_READING_LIST: {
      ReadingListModel* model =
          GetLoadedReadingListModelForUrl(browser_context_, params_.link_url);
      if (!model) {
        break;
      }
      std::u16string title = params_.link_text;
      if (title.empty()) {
        title = base::UTF8ToUTF16(params_.link_url.spec());
      }
      model->AddOrReplaceEntry(params_.link_url, base::UTF16ToUTF8(title),
                               reading_list::EntrySource::ADDED_VIA_CURRENT_APP,
                               /*estimated_read_time=*/std::nullopt,
                               /*creation_time=*/std::nullopt);
      break;
    }

    case IDC_CONTENT_CONTEXT_COPYLINKTEXT:
      ExecCopyLinkText();
      break;

    case IDC_CONTENT_CONTEXT_COPYIMAGELOCATION: {
      GURL url = params_.src_url;
      if (base::FeatureList::IsEnabled(features::kIndigoContextMenuCopy)) {
        if (GURL replacement_url = GetIndigoReplacementImageURL();
            !replacement_url.is_empty()) {
          url = replacement_url;
        }
      }
      WriteURLToClipboard(url, id);
      break;
    }
    case IDC_CONTENT_CONTEXT_COPYAVLOCATION:
      WriteURLToClipboard(params_.src_url, id);
      break;

    case IDC_CONTENT_CONTEXT_COPYIMAGE:
      ExecCopyImageAt();
      break;

    case IDC_CONTENT_CONTEXT_SAVEVIDEOFRAMEAS:
      ExecSaveVideoFrameAs();
      break;

    case IDC_CONTENT_CONTEXT_COPYVIDEOFRAME:
      ExecCopyVideoFrame();
      break;

    case IDC_CONTENT_CONTEXT_SEARCHLENSFORVIDEOFRAME:
    case IDC_CONTENT_CONTEXT_SEARCHWEBFORVIDEOFRAME:
      enterprise_data_protection::ShouldAllowSearchWith(
          GetWebContentsForDataControls(), /*selection_size=*/0,
          base::BindOnce(&RenderViewContextMenu::ExecSearchForVideoFrame,
                         weak_pointer_factory_.GetWeakPtr(), event_flags,
                         /*is_lens_query=*/id ==
                             IDC_CONTENT_CONTEXT_SEARCHLENSFORVIDEOFRAME));
      break;

    case IDC_CONTENT_CONTEXT_GLIC:
      ExecGlic();
      break;

    case IDC_CONTENT_CONTEXT_GLIC_SMART_SUGGESTION:
      ExecGlicSmartSuggestion();
      break;

    case IDC_CONTENT_CONTEXT_SEARCHWEBFORIMAGE:
      ExecSearchWebForImage();
      break;

    case IDC_CONTENT_CONTEXT_GLICSHAREIMAGE:
      ExecGlicShareImage();
      break;

    case IDC_CONTENT_CONTEXT_INDIGO:
      ExecIndigo();
      break;

    case IDC_CONTENT_CONTEXT_SEARCHLENSFORIMAGE:
      ExecSearchLensForImage(event_flags);
      break;

    case IDC_CONTENT_CONTEXT_OPEN_IN_READING_MODE:
      ExecOpenInReadAnything();
      break;

    case IDC_CONTENT_CONTEXT_LISTEN_TO_THIS_PAGE:
      ExecListenToThisPage();
      break;

    case IDC_CONTENT_CONTEXT_SAVE_TO_MEMORY_BANKS:
      ExecSaveToMemoryBanks();
      break;

    case IDC_CONTENT_CONTEXT_BROWSE_MEMORY_BANKS:
      ExecBrowseMemoryBanks();
      break;

    case IDC_CONTENT_CONTEXT_RELOAD_GLIC:
      if (glic::GlicEnabling::IsEnabledByGlobalCriteria()) {
        auto* glic_service = glic::GlicKeyedService::Get(browser_context_);
        if (glic_service) {
          glic_service->Reload(GetRenderFrameHost());
        }
      }
      break;

    case IDC_CONTENT_CONTEXT_ARCHIVE_GLIC:  // Added for archive conversation
      if (base::FeatureList::IsEnabled(features::kGlicArchiveConversation)) {
        auto* glic_service = glic::GlicKeyedService::Get(browser_context_);
        if (glic_service) {
          // Call the Archive method on the Glic service.
          glic_service->Archive(GetRenderFrameHost()->GetOutermostMainFrame());
        }
      }
      break;

    case IDC_CONTENT_CONTEXT_LENS_REGION_SEARCH:
      ExecRegionSearch(event_flags, true);
      break;
    case IDC_CONTENT_CONTEXT_ASK_GOOGLE_ABOUT_THIS_PAGE:
      chrome::ExecAskGoogleAboutThisPage(
          GetBrowser(),
          lens::LensOverlayInvocationSource::
              kContentAreaContextMenuPageAskGoogle,
          omnibox::ChromeAimEntryPoint::
              DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE,
          /*upload_active_tab_context=*/true);
      break;
    case IDC_CONTENT_CONTEXT_WEB_REGION_SEARCH:
      ExecRegionSearch(event_flags, false);
      break;

    case IDC_CONTENT_CONTEXT_OPEN_ORIGINAL_IMAGE_NEW_TAB:
      OpenURLWithExtraHeaders(
          params_.src_url, params_.frame_url, GetInitiatorOrigin(),
          ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
          ui::PAGE_TRANSITION_LINK,
          /*extra_headers=*/std::string(), /*started_from_context_menu=*/false,
          /*navigation_handle_callback=*/{});
      break;

    case IDC_CONTENT_CONTEXT_LOAD_IMAGE:
      ExecLoadImage();
      break;

    case IDC_CONTENT_CONTEXT_OPENIMAGENEWTAB:
    case IDC_CONTENT_CONTEXT_OPENAVNEWTAB:
      OpenURL(params_.src_url, params_.frame_url, GetInitiatorOrigin(),
              ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
              ui::PAGE_TRANSITION_LINK);
      break;

    case IDC_CONTENT_CONTEXT_LOOP:
      ExecLoop();
      break;

    case IDC_CONTENT_CONTEXT_CONTROLS:
      ExecControls();
      break;

    case IDC_CONTENT_CONTEXT_ROTATECW:
      ExecRotateCW();
      break;

    case IDC_CONTENT_CONTEXT_ROTATECCW:
      ExecRotateCCW();
      break;

    // When the context menu was initialized, we checked whether there were
    // back/forward entries. Session history may have changed while the context
    // menu was open. So we need to check `CanGoBack`/`CanGoForward` again.
    case IDC_BACK:
      chrome::GoBack(embedder_web_contents_);
      break;

    case IDC_FORWARD:
      chrome::GoForward(embedder_web_contents_);
      break;

    case IDC_SAVE_PAGE:
#if BUILDFLAG(ENABLE_PDF)
      // Give the PDF viewer a chance to handle the save, otherwise have the
      // embedder `WebContents` handle it.
      if (MaybePdfViewerHandlesSave(GetRenderFrameHost())) {
        break;
      }
#endif  // BUILDFLAG(ENABLE_PDF)
      embedder_web_contents_->OnSavePage();
      break;

    case IDC_SEND_TAB_TO_SELF:
      send_tab_to_self::ShowBubble(
          embedder_web_contents_,
          params_.link_url.is_valid()
              ? send_tab_to_self::ShareEntryPoint::kLinkMenu
              : send_tab_to_self::ShareEntryPoint::kContentMenu);
      break;

    case IDC_CONTENT_CONTEXT_GENERATE_QR_CODE: {
      auto* bubble_controller =
          qrcode_generator::QRCodeGeneratorBubbleController::Get(
              embedder_web_contents_);
      if (params_.media_type == ContextMenuDataMediaType::kImage) {
        base::RecordAction(
            UserMetricsAction("SharingQRCode.DialogLaunched.ContextMenuImage"));
        bubble_controller->ShowBubble(params_.src_url);
      } else {
        base::RecordAction(
            UserMetricsAction("SharingQRCode.DialogLaunched.ContextMenuPage"));
        NavigationEntry* entry =
            embedder_web_contents_->GetController().GetLastCommittedEntry();
        bubble_controller->ShowBubble(entry->GetURL());
      }
      break;
    }

    case IDC_RELOAD:
      chrome::Reload(GetBrowser(),
                     ui::mojom::WindowOpenDisposition::kCurrentTab);
      break;

    case IDC_LIVE_CAPTION:
      ExecLiveCaption();
      break;

    case IDC_CONTENT_CONTEXT_RELOAD_PACKAGED_APP:
      ExecReloadPackagedApp();
      break;

    case IDC_CONTENT_CONTEXT_RESTART_PACKAGED_APP:
      ExecRestartPackagedApp();
      break;

    case IDC_PRINT:
      ExecPrint();
      break;

    case IDC_ROUTE_MEDIA:
      ExecRouteMedia();
      break;

    case IDC_CONTENT_CONTEXT_EXIT_FULLSCREEN:
      base::RecordAction(base::UserMetricsAction("ExitFullscreen_ContextMenu"));
      ExecExitFullscreen();
      break;

    case IDC_VIEW_SOURCE:
    case IDC_CONTENT_CONTEXT_VIEWFRAMESOURCE: {
      // The policy on the source_web_contents_ applies; when performing the
      // action, do it on the appropriate target (the embedder_web_contents_ or
      // the RenderFrameHost, respectively).
      const DevToolsBlockReason block_reason =
          DevToolsWindow::GetBlockReasonFor(GetProfile(), source_web_contents_);
      if (block_reason != DevToolsBlockReason::kNotBlocked) {
#if !BUILDFLAG(IS_ANDROID)
        DevToolsPolicyDialog::Show(source_web_contents_, block_reason);
#endif
      } else {
        if (id == IDC_VIEW_SOURCE) {
          embedder_web_contents_->GetPrimaryMainFrame()->ViewSource();
        } else if (GetRenderFrameHost()) {
          GetRenderFrameHost()->ViewSource();
        }
      }
      break;
    }

    case IDC_CONTENT_CONTEXT_INSPECTELEMENT:
      ExecInspectElement();
      break;

    case IDC_CONTENT_CONTEXT_INSPECTBACKGROUNDPAGE:
      ExecInspectBackgroundPage();
      break;

    case IDC_CONTENT_CONTEXT_INSPECTELEMENT_WITH_DEVTOOLS:
      ExecInspectElement();
      break;

    case IDC_CONTENT_CONTEXT_TRANSLATE:
      ExecTranslate();
      break;

    case IDC_CONTENT_CONTEXT_PARTIAL_TRANSLATE:
      ExecPartialTranslate();
      break;

    case IDC_CONTENT_CONTEXT_RELOADFRAME:
      ExecReloadFrame();
      break;

    case IDC_CONTENT_CONTEXT_UNDO:
      if (CanSendEditCommandToSourceFrame()) {
        source_web_contents_->Undo();
      }
      break;

    case IDC_CONTENT_CONTEXT_REDO:
      if (CanSendEditCommandToSourceFrame()) {
        source_web_contents_->Redo();
      }
      break;

    case IDC_CONTENT_CONTEXT_CUT:
      if (CanSendEditCommandToSourceFrame()) {
        source_web_contents_->Cut();
      }
      break;

    case IDC_CONTENT_CONTEXT_COPY:
      if (CanSendEditCommandToSourceFrame()) {
        source_web_contents_->Copy();
      }
      break;

    case IDC_CONTENT_CONTEXT_PASTE:
      if (CanSendEditCommandToSourceFrame()) {
        source_web_contents_->Paste();
      }
      break;

    case IDC_CONTENT_CONTEXT_PASTE_AND_MATCH_STYLE:
      if (CanSendEditCommandToSourceFrame()) {
        source_web_contents_->PasteAndMatchStyle();
      }
      break;

    case IDC_CONTENT_CONTEXT_DELETE:
      if (CanSendEditCommandToSourceFrame()) {
        source_web_contents_->Delete();
      }
      break;

    case IDC_CONTENT_CONTEXT_SELECTALL:
      if (CanSendEditCommandToSourceFrame()) {
        source_web_contents_->SelectAll();
      }
      break;

    case IDC_CONTENT_CONTEXT_SEARCHWEBFOR: {
      RecordAmbientSearchQuery(
          lens::AmbientSearchEntryPoint::CONTEXT_MENU_SEARCH_WEB_FOR);
      if (ShouldOpenTextQueryInLens()) {
        OpenTextQueryInLens();
        break;
      }
      [[fallthrough]];
    }
    case IDC_CONTENT_CONTEXT_SEARCHWEBFORNEWTAB: {
      auto disposition = ui::DispositionFromEventFlags(
          event_flags, ui::mojom::WindowOpenDisposition::kNewForegroundTab);

      GURL navigation_url = selection_navigation_url_;
      if (google_util::IsGoogleSearchUrl(navigation_url)) {
        navigation_url = net::AppendOrReplaceQueryParameter(
            navigation_url, "source", "chrome.ctxt");
      }

      content::OpenURLParams open_url_params = GetOpenURLParamsWithExtraHeaders(
          navigation_url, /*referring_url=*/GURL(),
          /*initiator=*/{}, disposition, ui::PAGE_TRANSITION_LINK,
          /*extra_headers=*/std::string(), /*started_from_context_menu=*/true);

      enterprise_data_protection::ShouldAllowSearchWith(
          GetWebContentsForDataControls(), params_.selection_text.size(),
          base::BindOnce(
              [](base::WeakPtr<content::WebContents> web_contents,
                 std::u16string selection_text, content::OpenURLParams params) {
                if (!web_contents) {
                  return;
                }
                if (contextual_tasks::IsABASearchJourneysEnabled()) {
                  if (auto* tracker =
                          contextual_tasks::SearchJourneyTrackerFactory::
                              GetForProfile(Profile::FromBrowserContext(
                                  web_contents->GetBrowserContext()))) {
                    const SessionID tab_id =
                        sessions::SessionTabHelper::IdForTab(
                            web_contents.get());
                    if (content::NavigationEntry* entry =
                            web_contents->GetController()
                                .GetLastCommittedEntry()) {
                      tracker->OnContextMenuSearchRecorded(
                          tab_id, entry->GetUniqueID(), selection_text);
                    }
                  }
                }
                web_contents->OpenURL(
                    params,
                    page_load_metrics::NavigationInitiatorHolder::
                        AttacherCallback(
                            chrome_navigation_initiator::kContextMenuSearch));
              },
              source_web_contents_->GetWeakPtr(), params_.selection_text,
              std::move(open_url_params)));
      break;
    }
    case IDC_CONTENT_CONTEXT_GOTOURL: {
      auto disposition = ui::DispositionFromEventFlags(
          event_flags, ui::mojom::WindowOpenDisposition::kNewForegroundTab);
      OpenURL(selection_navigation_url_, GURL(), {}, disposition,
              ui::PAGE_TRANSITION_LINK);
      break;
    }

    case IDC_CONTENT_CONTEXT_LANGUAGE_SETTINGS:
      ExecLanguageSettings(event_flags);
      break;

    case IDC_CONTENT_CONTEXT_PROTOCOL_HANDLER_SETTINGS:
      ExecProtocolHandlerSettings(event_flags);
      break;

    case IDC_CONTENT_CONTEXT_GENERATEPASSWORD:
      if (CanSendEditCommandToSourceFrame()) {
        password_manager_util::UserTriggeredManualGenerationFromContextMenu(
            ChromePasswordManagerClient::FromWebContents(source_web_contents_),
            autofill::ContentAutofillClient::FromWebContents(
                source_web_contents_));
      }
      break;

    case IDC_CONTENT_CONTEXT_SHOWALLSAVEDPASSWORDS:
      NavigateToManagePasswordsPage(
          GetBrowser(),
          password_manager::ManagePasswordsReferrer::kPasswordContextMenu);
      break;
    case IDC_CONTENT_CONTEXT_USE_PASSKEY_FROM_ANOTHER_DEVICE:
      webauthn::OnPasskeyFromAnotherDeviceContextMenuItemSelected(
          GetRenderFrameHost());
      break;

    case IDC_CONTENT_CONTEXT_PICTUREINPICTURE:
      ExecPictureInPicture();
      break;

    case IDC_CONTENT_CONTEXT_EMOJI: {
      // The emoji dialog is UI that can interfere with the fullscreen bubble,
      // so drop fullscreen when it is shown. https://crbug.com/40054574
      // Note: BrowserView::ShowEmojiPanel() also drops fullscreen when a
      // browser is present; this drop ensures fullscreen is exited on the
      // fallback ui::ShowEmojiPanel() path when !browser as well.
      // TODO(avi): Do we need to attach the fullscreen block to the emoji
      // panel?
      base::WeakPtr<RenderViewContextMenu> weak_this =
          weak_pointer_factory_.GetWeakPtr();
      if (!source_web_contents_->ForSecurityDropFullscreen(
              /*display_id=*/display::kInvalidDisplayId)) {
        return;
      }
      if (!weak_this) {
        return;
      }

      BrowserWindowInterface* browser = GetBrowser();
      if (browser) {
        // TODO(crbug.com/514547038): Move this to BrowserWindowFeatures.
        BrowserWindow::FromBrowser(browser)->ShowEmojiPanel();
      } else {
        // TODO(crbug.com/40608277): Ensure this is called in the correct
        // process. This fails in print preview for PWA windows on Mac.
        ui::ShowEmojiPanel();
      }
      break;
    }

#if BUILDFLAG(ENABLE_COMPOSE)
    case IDC_CONTEXT_COMPOSE: {
      ExecOpenCompose();
      break;
    }
#endif  // BUILDFLAG(ENABLE_COMPOSE)

    default:
      if (ExecPlatformCommand(id, event_flags)) {
        break;
      }
      DUMP_WILL_BE_NOTREACHED() << "Unhandled id: " << id;
      break;
  }
}

bool RenderViewContextMenu::ExecPlatformCommand(int command_id,
                                                int event_flags) {
  return false;
}

void RenderViewContextMenu::AddSpellCheckServiceItem(bool is_checked) {
  AddSpellCheckServiceItem(&menu_model_, is_checked);
}

void RenderViewContextMenu::AddAccessibilityLabelsServiceItem(bool is_checked) {
  if (is_checked) {
    menu_model_.AddCheckItemWithStringId(
        IDC_CONTENT_CONTEXT_ACCESSIBILITY_LABELS_TOGGLE,
        IDS_CONTENT_CONTEXT_ACCESSIBILITY_LABELS_MENU_OPTION);
  } else {
    // Add the submenu if the whole feature is not enabled.
    accessibility_labels_submenu_model_.AddItemWithStringId(
        IDC_CONTENT_CONTEXT_ACCESSIBILITY_LABELS_TOGGLE,
        IDS_CONTENT_CONTEXT_ACCESSIBILITY_LABELS_SEND);
    accessibility_labels_submenu_model_.AddItemWithStringId(
        IDC_CONTENT_CONTEXT_ACCESSIBILITY_LABELS_TOGGLE_ONCE,
        IDS_CONTENT_CONTEXT_ACCESSIBILITY_LABELS_SEND_ONCE);
    menu_model_.AddSubMenu(
        IDC_CONTENT_CONTEXT_ACCESSIBILITY_LABELS,
        l10n_util::GetStringUTF16(
            IDS_CONTENT_CONTEXT_ACCESSIBILITY_LABELS_MENU_OPTION),
        &accessibility_labels_submenu_model_);
  }
}

// static
void RenderViewContextMenu::RegisterMenuShownCallbackForTesting(
    base::OnceCallback<void(RenderViewContextMenu*)> cb) {
  *GetMenuShownCallback() = std::move(cb);
}

void RenderViewContextMenu::RegisterExecutePluginActionCallbackForTesting(
    ExecutePluginActionCallback cb) {
  execute_plugin_action_callback_ = std::move(cb);
}

void RenderViewContextMenu::AddObserverForTesting(
    RenderViewContextMenuObserver* observer) {
  observers_.AddObserver(observer);
}

void RenderViewContextMenu::RemoveObserverForTesting(
    RenderViewContextMenuObserver* observer) {
  observers_.RemoveObserver(observer);
}

custom_handlers::ProtocolHandlerRegistry::ProtocolHandlerList
RenderViewContextMenu::GetHandlersForLinkUrl() {
  custom_handlers::ProtocolHandlerRegistry::ProtocolHandlerList handlers =
      protocol_handler_registry_->GetHandlersFor(params_.link_url.GetScheme());
  std::sort(handlers.begin(), handlers.end());
  return handlers;
}

void RenderViewContextMenu::OnProtocolHandlerRegistryChanged() {
  is_protocol_submenu_valid_ = false;
}

void RenderViewContextMenu::NotifyMenuShown() {
  auto* cb = GetMenuShownCallback();
  if (!cb->is_null()) {
    std::move(*cb).Run(this);
  }
}

std::u16string RenderViewContextMenu::PrintableSelectionText() {
  if (features::IsMenuSimplificationEnabled()) {
    return GetElidedSelectionText(25, gfx::CHARACTER_BREAK);
  }

  return GetElidedSelectionText(kMaxSelectionTextLength, gfx::WORD_BREAK);
}

std::u16string RenderViewContextMenu::GetElidedSelectionText(
    size_t max_length,
    gfx::BreakType break_type) {
  return gfx::TruncateString(params_.selection_text, max_length, break_type);
}

void RenderViewContextMenu::EscapeAmpersands(std::u16string* text) {
  base::ReplaceChars(*text, u"&", u"&&", text);
}

#if BUILDFLAG(IS_CHROMEOS)
const policy::DlpRulesManager* RenderViewContextMenu::GetDlpRulesManager()
    const {
  return policy::DlpRulesManagerFactory::GetForPrimaryProfile();
}
#endif

bool RenderViewContextMenu::IsSaveAsItemAllowedByPolicy(
    const GURL& item_url) const {
  PrefService* local_state = g_browser_process->local_state();
  CHECK(local_state, base::NotFatalUntil::M163);
  // Check if file-selection dialogs are forbidden by policy.
  if (!local_state->GetBoolean(prefs::kAllowFileSelectionDialogs)) {
    return false;
  }

  // Check if all downloads are forbidden by policy.
  if (DownloadPrefs::FromBrowserContext(GetProfile())->download_restriction() ==
      policy::DownloadRestriction::ALL_FILES) {
    return false;
  }

  PolicyBlocklistService* service =
      ChromePolicyBlocklistServiceFactory::GetForProfile(
          Profile::FromBrowserContext(browser_context_));
  if (service->GetURLBlocklistState(item_url) ==
      policy::URLBlocklist::URLBlocklistState::URL_IN_BLOCKLIST) {
    return false;
  }

  return true;
}

bool RenderViewContextMenu::IsSearchAllowedByPolicy() const {
  return enterprise_data_protection::IsSearchWithAllowed(
      GetWebContentsForDataControls());
}

bool RenderViewContextMenu::ShouldOpenTextQueryInLens() const {
  BrowserWindowInterface* browser = GetBrowser();
  return lens::features::
             IsLensOverlayTextSelectionContextMenuEntrypointEnabled() &&
         browser &&
         LensSearchController::FromTabWebContents(source_web_contents_) &&
         lens::LensOverlayEntryPointController::From(browser)->IsEnabled();
}

// Controller functions --------------------------------------------------------

bool RenderViewContextMenu::IsReloadEnabled() const {
  CoreTabHelper* core_tab_helper =
      CoreTabHelper::FromWebContents(embedder_web_contents_);
  return core_tab_helper && chrome::CanReload(GetBrowser());
}

bool RenderViewContextMenu::IsViewSourceEnabled() const {
  if (extensions::MimeHandlerViewGuest::FromRenderFrameHost(
          GetRenderFrameHost())) {
    return false;
  }

  // Disallow ViewSource if DevTools are disabled.
  if (!IsDevCommandEnabled(IDC_CONTENT_CONTEXT_INSPECTELEMENT)) {
    return false;
  }
  return (params_.media_type != ContextMenuDataMediaType::kPlugin) &&
         embedder_web_contents_->GetController().CanViewSource();
}

bool RenderViewContextMenu::IsDevCommandEnabled(int id) const {
  if (id == IDC_CONTENT_CONTEXT_INSPECTELEMENT ||
      id == IDC_CONTENT_CONTEXT_INSPECTBACKGROUNDPAGE) {
    PrefService* prefs = GetPrefs(browser_context_);
    if (!prefs->GetBoolean(prefs::kWebKitJavascriptEnabled)) {
      return false;
    }
  }

  return true;
}

bool RenderViewContextMenu::IsTranslateEnabled() const {
  ChromeTranslateClient* chrome_translate_client =
      ChromeTranslateClient::FromWebContents(embedder_web_contents_);
  // If no |chrome_translate_client| attached with this WebContents, or
  // the translate manager has been shut down, or we're viewing in a
  // MimeHandlerViewGuest translate will be disabled.
  if (!chrome_translate_client ||
      !chrome_translate_client->GetTranslateManager() ||
      !!extensions::MimeHandlerViewGuest::FromRenderFrameHost(
          GetRenderFrameHost())) {
    return false;
  }
  std::string source_lang =
      chrome_translate_client->GetLanguageState().source_language();
  // Note that we intentionally enable the menu even if the source and
  // target languages are identical.  This is to give a way to user to
  // translate a page that might contains text fragments in a different
  // language.
  return ((params_.edit_flags & ContextMenuDataEditFlags::kCanTranslate) !=
          0) &&
         !source_lang.empty() &&  // Did we receive the page language yet?
         // Disable on the Instant Extended NTP.
         !search::IsInstantNTP(embedder_web_contents_);
}

bool RenderViewContextMenu::IsSaveLinkAsEnabled() const {
  if (!IsSaveAsItemAllowedByPolicy(params_.link_url)) {
    return false;
  }

  Profile* const profile = Profile::FromBrowserContext(browser_context_);
  CHECK(profile);
  if (profile->IsChild()) {
    supervised_user::SupervisedUserUrlFilteringService* url_filtering_service =
        supervised_user::SupervisedUserUrlFilteringServiceFactory::
            GetForProfile(profile);
    // Use the URL filter's synchronous call to check if a site has been
    // manually blocked for the user. This does not filter websites that are
    // blocked by SafeSites API for having mature content. The mature content
    // filter requires an async call. This call is made if the user selects
    // "Save link as" and blocks the download.
    if (!url_filtering_service->GetFilteringBehavior(params_.link_url)
             .IsAllowed()) {
      return false;
    }
  }

  return params_.link_url.is_valid() &&
         ProfileIOData::IsHandledProtocol(params_.link_url.GetScheme());
}

bool RenderViewContextMenu::IsSaveImageAsEnabled() const {
  if (!IsSaveAsItemAllowedByPolicy(params_.src_url)) {
    return false;
  }

  return params_.has_image_contents;
}

bool RenderViewContextMenu::IsSaveAsEnabled() const {
  const GURL& url = params_.src_url;
  if (!IsSaveAsItemAllowedByPolicy(url)) {
    return false;
  }

  bool can_save = (params_.media_flags & ContextMenuData::kMediaCanSave) &&
                  url.is_valid() &&
                  ProfileIOData::IsHandledProtocol(url.GetScheme());
#if BUILDFLAG(ENABLE_PRINT_PREVIEW)
  // Do not save the preview PDF on the print preview page.
  can_save =
      can_save &&
      !printing::PrintPreviewDialogController::IsPrintPreviewContentURL(url);
#endif
  return can_save;
}

bool RenderViewContextMenu::IsSavePageEnabled() const {
  CoreTabHelper* core_tab_helper =
      CoreTabHelper::FromWebContents(embedder_web_contents_);
  if (!core_tab_helper) {
    return false;
  }

  if (GetBrowser() && !chrome::CanSavePage(GetBrowser())) {
    return false;
  }

  // We save the last committed entry (which the user is looking at), as
  // opposed to any pending URL that hasn't committed yet.
  NavigationEntry* entry =
      embedder_web_contents_->GetController().GetLastCommittedEntry();
  if (!entry) {
    return false;
  }

  GURL url = entry->GetURL();
  if (!IsSaveAsItemAllowedByPolicy(url)) {
    return false;
  }

  return content::IsSavableURL(url);
}

bool RenderViewContextMenu::IsPasteEnabled() const {
  if (!(params_.edit_flags & ContextMenuDataEditFlags::kCanPaste)) {
    return false;
  }

  return is_paste_enabled_;
}

bool RenderViewContextMenu::IsOpenLinkAllowedByDlp(const GURL& link_url) const {
#if BUILDFLAG(IS_CHROMEOS)
  const policy::DlpRulesManager* dlp_rules_manager = GetDlpRulesManager();
  if (!dlp_rules_manager) {
    return true;
  }
  policy::DlpRulesManager::Level level =
      dlp_rules_manager->IsRestrictedDestination(
          params_.page_url, link_url,
          policy::DlpRulesManager::Restriction::kClipboard,
          /*out_source_pattern=*/nullptr, /*out_destination_pattern=*/nullptr,
          /*out_rule_metadata=*/nullptr);
  // TODO(crbug.com/1222057): show a warning if the level is kWarn
  return level != policy::DlpRulesManager::Level::kBlock;
#else
  return true;
#endif
}

bool RenderViewContextMenu::IsPasteAndMatchStyleEnabled() const {
  if (!(params_.edit_flags & ContextMenuDataEditFlags::kCanPaste)) {
    return false;
  }

  return is_paste_and_match_style_enabled_;
}

bool RenderViewContextMenu::CanSendEditCommandToSourceFrame() const {
  if (!base::FeatureList::IsEnabled(kContextMenuCommandsTargetSourceFrame)) {
    return true;
  }

  content::RenderFrameHost* source_frame =
      source_document_at_menu_open_.AsRenderFrameHostIfValid();
  // Ensure the target frame is the same frame the menu was opened on.
  if (!source_frame || !source_frame->IsActive() ||
      source_web_contents_->GetFocusedFrame() != source_frame) {
    return false;
  }
#if BUILDFLAG(IS_MAC)
  // A right-click doesn't make the view the first responder on macOS, so its
  // focus can't be required. The page context menu there is a native menu.
  return true;
#else
  // The focused frame doesn't change when keyboard focus moves to browser UI
  // such as the omnibox, so also require the source frame's view to have focus.
  content::RenderWidgetHostView* view = source_frame->GetView();
  return view && view->HasFocus();
#endif
}

bool RenderViewContextMenu::IsPrintPreviewEnabled() const {
  if (IsAnyGlicWebContents(this)) {
    return GetPrefs(browser_context_)->GetBoolean(prefs::kPrintingEnabled) &&
           (source_web_contents_ && !source_web_contents_->IsCrashed());
  }

  if (params_.media_type != ContextMenuDataMediaType::kNone &&
      !(params_.media_flags & ContextMenuData::kMediaCanPrint)) {
    return false;
  }

  BrowserWindowInterface* browser = GetBrowser();
  return browser && chrome::CanPrint(browser);
}

bool RenderViewContextMenu::IsQRCodeGeneratorEnabled() const {
  if (!GetBrowser() || !GetProfile()) {
    return false;
  }

  if (sharing_hub::SharingIsDisabledByPolicy(GetProfile())) {
    // Hide the QR code item when sharing is disabled by enterprise policy.
    return false;
  }

  if (params_.media_type == ContextMenuDataMediaType::kImage) {
    return qrcode_generator::QRCodeGeneratorBubbleController::
        IsGeneratorAvailable(params_.src_url);
  }

  NavigationEntry* entry =
      embedder_web_contents_->GetController().GetLastCommittedEntry();
  if (!entry) {
    return false;
  }
  return qrcode_generator::QRCodeGeneratorBubbleController::
      IsGeneratorAvailable(entry->GetURL());
}

bool RenderViewContextMenu::IsRegionSearchEnabled() const {
  if (!GetBrowser()) {
    return false;
  }

  if (lens::LensOverlayEntryPointController::From(GetBrowser())->IsEnabled()) {
    return true;
  }

#if BUILDFLAG(ENABLE_LENS_DESKTOP_GOOGLE_BRANDED_FEATURES)
#if BUILDFLAG(IS_MAC)
  // Region selection is broken in PWAs on Mac b/250074889
  if (IsInProgressiveWebApp()) {
    return false;
  }
#endif  // BUILDFLAG(IS_MAC)

  return GetImageSearchProvider() &&
         !params_.frame_url.SchemeIs(content::kChromeUIScheme) &&
         GetPrefs(browser_context_)
             ->GetBoolean(prefs::kLensRegionSearchEnabled);
#else
  return false;
#endif  // BUILDFLAG(ENABLE_LENS_DESKTOP_GOOGLE_BRANDED_FEATURES)
}

bool RenderViewContextMenu::IsVideoFrameItemEnabled(int id) const {
  if ((params_.media_flags & ContextMenuData::kMediaEncrypted) != 0 ||
      (params_.media_flags & ContextMenuData::kMediaHasReadableVideoFrame) ==
          0) {
    return false;
  }

  switch (id) {
    case IDC_CONTENT_CONTEXT_SEARCHLENSFORVIDEOFRAME:
    case IDC_CONTENT_CONTEXT_SEARCHWEBFORVIDEOFRAME:
      return IsSearchAllowedByPolicy();
    default:
      return true;
  }
}

// Returns true if the item was appended.
bool RenderViewContextMenu::AppendQRCodeGeneratorItem(
    bool for_image,
    bool draw_icon,
    bool add_separator,
    bool ignore_simplification) {
  if (features::IsMenuSimplificationEnabled() && !ignore_simplification) {
    return false;
  }

  if (!IsQRCodeGeneratorEnabled()) {
    return false;
  }

  if (add_separator) {
    menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
  }

  auto string_id = for_image ? IDS_CONTEXT_MENU_GENERATE_QR_CODE_IMAGE
                             : IDS_CONTEXT_MENU_GENERATE_QR_CODE_PAGE;
#if BUILDFLAG(IS_MAC)
  draw_icon &= features::IsMenuSimplificationEnabled();
#endif
  if (draw_icon) {
    const gfx::VectorIcon* qr_code_icon = &kQrcodeGeneratorCustomIcon;
    if (features::IsMenuSimplificationEnabled()) {
      if (features::IsRoundedIconsEnabled()) {
        qr_code_icon = &kQrCodeIcon;
      } else {
        qr_code_icon = &kQrCodeChromeRefreshOldIcon;
      }
    }
    menu_model_.AddItemWithStringIdAndIcon(
        IDC_CONTENT_CONTEXT_GENERATE_QR_CODE, string_id,
        ui::ImageModel::FromVectorIcon(*qr_code_icon));
  } else {
    menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_GENERATE_QR_CODE,
                                    string_id);
  }

  return true;
}

void RenderViewContextMenu::AppendSendTabToSelfItem(bool add_separator) {
  if (!embedder_web_contents_) {
    return;
  }

  // Determine the target URL to share based on what element was right-clicked:
  // if the context menu was triggered on a valid link, offer to share the
  // link destination URL; otherwise, offer to share the active page URL.
  const bool is_link = params_.link_url.is_valid();
  if (is_link && !base::FeatureList::IsEnabled(
                     send_tab_to_self::kSendTabToSelfEnhancedDesktopUIv2)) {
    return;
  }
  const GURL target_url = is_link
                              ? params_.link_url
                              : embedder_web_contents_->GetLastCommittedURL();

  // Only returns false when unshareable (e.g., incognito, invalid scheme,
  // policy disabled). Signed-out or zero-device states still return true
  // (`kOfferSignIn` or `kInformNoTargetDevice`) to show promos.
  if (!send_tab_to_self::ShouldDisplayEntryPoint(embedder_web_contents_,
                                                 target_url)) {
    return;
  }

  if (add_separator) {
    menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
  }

  // TODO(crbug.com/530097533): Investigate improved title handling when the
  // user interacts with the right-click flow on a hyperlink (e.g., fetching
  // the destination page title or using a domain fallback if anchor text is
  // empty).
  send_tab_to_self_submenu_ =
      send_tab_to_self::SendTabToSelfSubMenuModel::MaybeCreateForTab(
          embedder_web_contents_,
          is_link ? send_tab_to_self::ShareEntryPoint::kLinkMenu
                  : send_tab_to_self::ShareEntryPoint::kContentMenu,
          target_url,
          is_link ? base::UTF16ToUTF8(params_.link_text) : std::string());

  if (send_tab_to_self_submenu_) {
    menu_model_.AddSubMenuWithStringId(IDC_SEND_TAB_TO_SELF,
                                       IDS_CONTEXT_MENU_SEND_TAB_TO_SELF,
                                       send_tab_to_self_submenu_.get());
    // TODO(crbug.com/516708776): Remove new feature tag when no longer new.
    menu_model_.SetIsNewFeatureAt(
        menu_model_.GetItemCount() - 1,
        UserEducationService::MaybeShowNewBadge(
            GetBrowserContext(),
            send_tab_to_self::kSendTabToSelfEnhancedDesktopUIv2));
  } else {
    menu_model_.AddItemWithStringId(IDC_SEND_TAB_TO_SELF,
                                    IDS_CONTEXT_MENU_SEND_TAB_TO_SELF);
  }

#if BUILDFLAG(IS_MAC)
  if (!features::IsMenuSimplificationEnabled()) {
    return;
  }
#endif
  menu_model_.SetIconForCommandId(
      IDC_SEND_TAB_TO_SELF,
      ui::ImageModel::FromVectorIcon(
          features::IsRoundedIconsEnabled() ? kDevicesIcon : kDevicesOldIcon));
}

std::unique_ptr<ui::DataTransferEndpoint>
RenderViewContextMenu::CreateDataEndpoint(bool notify_if_restricted) const {
  RenderFrameHost* render_frame_host = GetRenderFrameHost();
  if (render_frame_host) {
    return std::make_unique<ui::DataTransferEndpoint>(
        render_frame_host->GetMainFrame()->GetLastCommittedURL(),
        ui::DataTransferEndpointOptions{
            .notify_if_restricted = notify_if_restricted,
            .off_the_record = browser_context_->IsOffTheRecord()});
  }
  return nullptr;
}

bool RenderViewContextMenu::IsRouteMediaEnabled() const {
  if (!media_router::MediaRouterEnabled(browser_context_)) {
    return false;
  }

  BrowserWindowInterface* browser = GetBrowser();
  if (!browser) {
    return false;
  }

  // Disable the command if there is an active modal dialog.
  // We don't use |source_web_contents_| here because it could be the
  // WebContents for something that's not the current tab (e.g., WebUI
  // modal dialog).
  WebContents* web_contents =
      browser->GetTabStripModel()->GetActiveWebContents();
  if (!web_contents) {
    return false;
  }

  const web_modal::WebContentsModalDialogManager* manager =
      web_modal::WebContentsModalDialogManager::FromWebContents(web_contents);
  return !manager || !manager->IsDialogActive();
}

void RenderViewContextMenu::ExecReloadFrame() {
  if (!base::FeatureList::IsEnabled(kContextMenuCommandsTargetSourceFrame)) {
    source_web_contents_->ReloadFocusedFrame();
    return;
  }

  // Reload the frame the menu was opened on, as focus can move while the menu
  // is open.
  content::RenderFrameHost* source_frame =
      source_document_at_menu_open_.AsRenderFrameHostIfValid();
  if (source_frame && source_frame->IsActive()) {
    source_frame->Reload();
  }
}

void RenderViewContextMenu::ExecOpenWebApp() {
  std::optional<webapps::AppId> app_id =
      web_app::FindInstalledAppWithUrlInScope(
          Profile::FromBrowserContext(browser_context_), params_.link_url);
  // |app_id| could be nullopt if it has been uninstalled since the user
  // opened the context menu.
  if (!app_id) {
    return;
  }

  ui::mojom::WindowOpenDisposition disposition =
      ui::mojom::WindowOpenDisposition::kCurrentTab;
  if (web_app::AppBrowserController::IsForWebApp(GetBrowser(), *app_id)) {
    // This is safe because this is read-only and IsTabbedWindowModeEnabled
    // handles edge-case states by returning false.
    const auto& registrar =
        web_app::WebAppProvider::GetForLocalAppsUnchecked(GetProfile())
            ->registrar_unsafe();
    if (!registrar.IsTabbedWindowModeEnabled(*app_id)) {
      // The same-app menu item explicitly promises a new window. Do not let
      // focus-existing or navigate-existing reuse the source window.
      // WebAppLaunchProcess enforces prevent-close for all launch callers.
      disposition = ui::mojom::WindowOpenDisposition::kNewWindow;
    }
  }
  apps::AppLaunchParams launch_params(
      *app_id, apps::LaunchContainer::kLaunchContainerWindow, disposition,
      apps::LaunchSource::kFromMenu);
  launch_params.override_url = params_.link_url;
  // Forwarding `GetInitiatorOrigin()`, `params_.frame_url.GetAsReferrer()`, and
  // `params_.referrer_policy` directly mirrors
  // `GetOpenURLParamsWithExtraHeaders()` for other link context menu items
  // (e.g. `IDC_CONTENT_CONTEXT_OPENLINKNEWTAB`).
  launch_params.initiator_origin = GetInitiatorOrigin();
  launch_params.referrer_url = params_.frame_url.GetAsReferrer();
  launch_params.referrer_policy = params_.referrer_policy;
  apps::AppServiceProxyFactory::GetForProfile(GetProfile())
      ->LaunchAppWithParams(std::move(launch_params));
}

void RenderViewContextMenu::ExecProtocolHandler(int event_flags,
                                                int handler_index) {
  if (!is_protocol_submenu_valid_) {
    // A protocol was changed since the time that the menu was built, so the
    // index passed in isn't valid. The only thing that can be done now safely
    // is to bail.
    return;
  }

  custom_handlers::ProtocolHandlerRegistry::ProtocolHandlerList handlers =
      GetHandlersForLinkUrl();
  if (handlers.empty()) {
    return;
  }

  base::RecordAction(
      UserMetricsAction("RegisterProtocolHandler.ContextMenu_Open"));
  ui::mojom::WindowOpenDisposition disposition = ui::DispositionFromEventFlags(
      event_flags, ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  OpenURL(handlers[handler_index].TranslateUrl(params_.link_url),
          params_.frame_url, GetInitiatorOrigin(), disposition,
          ui::PAGE_TRANSITION_LINK);
}

void RenderViewContextMenu::ExecOpenLinkInProfile(int profile_index) {
  CHECK_GE(profile_index, 0, base::NotFatalUntil::M163);
  CHECK_LE(profile_index, static_cast<int>(profile_link_paths_.size()),
           base::NotFatalUntil::M163);

  base::FilePath profile_path = profile_link_paths_[profile_index];
  profiles::SwitchToProfile(
      profile_path, false,
      base::BindOnce(OnBrowserCreated, params_.link_url, GetInitiatorOrigin()));
}

#if BUILDFLAG(ENABLE_COMPOSE)
void RenderViewContextMenu::ExecOpenCompose() {
  ChromeComposeClient* client = GetChromeComposeClient();
  if (!client) {
    compose::LogOpenComposeDialogResult(
        compose::OpenComposeDialogResult::kNoChromeComposeClient);
    return;
  }
  RenderFrameHost* render_frame_host = GetRenderFrameHost();
  if (!render_frame_host) {
    compose::LogOpenComposeDialogResult(
        compose::OpenComposeDialogResult::kNoRenderFrameHost);
    return;
  }
  if (auto* driver = autofill::ContentAutofillDriver::GetForRenderFrameHost(
          render_frame_host)) {
    autofill::LocalFrameToken frame_token = driver->GetFrameToken();
    client->GetManager().OpenCompose(
        *driver,
        autofill::FieldGlobalId(
            frame_token,
            autofill::FieldRendererId(params_.field_renderer_id.value())),
        compose::ComposeManagerImpl::UiEntryPoint::kContextMenu);
  } else {
    compose::LogOpenComposeDialogResult(
        compose::OpenComposeDialogResult::kNoContentAutofillDriver);
  }
}
#endif

void RenderViewContextMenu::ExecOpenInReadAnything() {
  read_anything::ReadAnythingEntryPointController::ShowUI(
      GetBrowser(),
      read_anything::mojom::ReadAnythingOpenTrigger::kReadAnythingContextMenu);
}

void RenderViewContextMenu::ExecListenToThisPage() {
  read_anything::ReadAnythingEntryPointController::ShowUI(
      GetBrowser(), read_anything::mojom::ReadAnythingOpenTrigger::
                        kListenToThisPageContextMenu);
}

void RenderViewContextMenu::ExecSaveToMemoryBanks() {
#if !BUILDFLAG(IS_ANDROID)
  BrowserWindowInterface* browser = GetBrowser();
  if (!browser || !source_web_contents_) {
    return;
  }

  context_hub::ContextHubService* context_hub_service =
      ContextHubServiceFactory::GetForProfile(browser->GetProfile());
  if (!context_hub_service) {
    return;
  }

  std::string tab_title = base::UTF16ToUTF8(source_web_contents_->GetTitle());
  if (CanSaveImageToMemoryBanks()) {
    context_hub_service->SetPendingMemoryBankEntry(context_hub::MemoryBankEntry(
        context_hub::MemoryBankType::kImage, params_.page_url, tab_title,
        /*selected_text=*/std::nullopt, params_.src_url));
    SaveToMemoryBankBubbleController::GetOrCreateForWebContents(
        source_web_contents_)
        ->ShowBubble();
    return;
  }

  std::string selected_text = base::UTF16ToUTF8(params_.selection_text);

  if (!selected_text.empty()) {
    context_hub_service->SetPendingMemoryBankEntry(context_hub::MemoryBankEntry(
        context_hub::MemoryBankType::kTextSelection, params_.page_url,
        tab_title, selected_text));
  } else {
    context_hub_service->SetPendingMemoryBankEntry(
        context_hub::MemoryBankEntry(context_hub::MemoryBankType::kTab,
                                     params_.page_url, tab_title),
        source_web_contents_->GetWeakPtr());
  }
  SaveToMemoryBankBubbleController::GetOrCreateForWebContents(
      source_web_contents_)
      ->ShowBubble();
#endif  // !BUILDFLAG(IS_ANDROID)
}

void RenderViewContextMenu::ExecBrowseMemoryBanks() {
#if !BUILDFLAG(IS_ANDROID)
  if (!GetBrowser() || !source_web_contents_) {
    return;
  }
  MemoryBanksPaletteBubbleController::GetOrCreateForWebContents(
      source_web_contents_)
      ->ShowBubble();
#endif  // !BUILDFLAG(IS_ANDROID)
}

void RenderViewContextMenu::ExecInspectElement() {
  base::RecordAction(UserMetricsAction("DevTools_InspectElement"));
  RenderFrameHost* render_frame_host = GetRenderFrameHost();
  if (!render_frame_host) {
    return;
  }
  DevToolsWindow::InspectElement(render_frame_host, params_.x, params_.y);
}

void RenderViewContextMenu::ExecInspectBackgroundPage() {
  const Extension* platform_app = GetExtension();
  CHECK(platform_app, base::NotFatalUntil::M163);
  CHECK(platform_app->is_platform_app(), base::NotFatalUntil::M163);

  extensions::devtools_util::InspectBackgroundPage(
      platform_app, GetProfile(), DevToolsOpenedByAction::kContextMenuInspect);
}

void RenderViewContextMenu::CheckSupervisedUserURLFilterAndSaveLinkAs() {
  Profile* const profile = Profile::FromBrowserContext(browser_context_);
  CHECK(profile);
  if (profile->IsChild()) {
    supervised_user::SupervisedUserUrlFilteringServiceFactory::GetForProfile(
        profile)
        ->GetFilteringBehavior(
            params_.link_url,
            /*skip_manual_parent_filter=*/false,
            base::BindOnce(
                &RenderViewContextMenu::OnSupervisedUserURLFilterChecked,
                weak_pointer_factory_.GetWeakPtr()));
    return;
  }
  ExecSaveLinkAs();
}

void RenderViewContextMenu::OnSupervisedUserURLFilterChecked(
    supervised_user::WebFilteringResult result) {
  if (result.IsAllowed()) {
    ExecSaveLinkAs();
  }
}

void RenderViewContextMenu::ExecSaveLinkAs() {
  RenderFrameHost* render_frame_host = GetRenderFrameHost();
  if (!render_frame_host) {
    return;
  }

  RecordDownloadSource(DOWNLOAD_INITIATED_BY_CONTEXT_MENU);

  const GURL& url = params_.link_url;

  net::NetworkTrafficAnnotationTag traffic_annotation =
      net::DefineNetworkTrafficAnnotation("render_view_context_menu", R"(
        semantics {
          sender: "Save Link As"
          description: "Saving url to local file."
          trigger:
            "The user selects the 'Save link as...' command in the context "
            "menu."
          data: "None."
          destination: WEBSITE
        }
        policy {
          cookies_allowed: YES
          cookies_store: "user"
          setting:
            "This feature cannot be disabled by settings. The request is made "
            "only if user chooses 'Save link as...' in the context menu."
          policy_exception_justification: "Not implemented."
        })");

  auto dl_params =
      render_frame_host->CreateDownloadUrlParameters(url, traffic_annotation);
  content::Referrer referrer = CreateReferrer(url, params_);
  dl_params->set_referrer(referrer.url);
  dl_params->set_referrer_policy(
      content::Referrer::ReferrerPolicyForUrlRequest(referrer.policy));
  dl_params->set_referrer_encoding(params_.frame_charset);
  dl_params->set_suggested_name(params_.suggested_filename);
  dl_params->set_prompt(true);
  dl_params->set_download_source(download::DownloadSource::CONTEXT_MENU);

  browser_context_->GetDownloadManager()->DownloadUrl(std::move(dl_params));
}

void RenderViewContextMenu::ExecSaveAs() {
  RenderFrameHost* frame_host = GetRenderFrameHost();
  if (!frame_host) {
    return;
  }
  bool is_large_data_url =
      params_.has_image_contents && params_.src_url.is_empty();
  if (params_.media_type == ContextMenuDataMediaType::kCanvas ||
      (params_.media_type == ContextMenuDataMediaType::kImage &&
       is_large_data_url)) {
    frame_host->SaveImageAt(params_.x, params_.y);
    return;
  }

  RecordDownloadSource(DOWNLOAD_INITIATED_BY_CONTEXT_MENU);
  GURL url = params_.src_url;
  if (base::FeatureList::IsEnabled(features::kIndigoContextMenuCopy)) {
    if (GURL replacement_url = GetIndigoReplacementImageURL();
        !replacement_url.is_empty()) {
      url = replacement_url;
    }
  }

#if BUILDFLAG(ENABLE_PDF)
  if (params_.media_type == ContextMenuDataMediaType::kPlugin &&
      IsFrameInPdfViewer(frame_host)) {
    // Give the PDF viewer a chance to handle the save.
    if (MaybePdfViewerHandlesSave(frame_host)) {
      return;
    }

    // Handle the save here.
    frame_host = pdf_frame_util::GetEmbedderHost(frame_host);
    CHECK(frame_host);
    url = frame_host->GetLastCommittedURL();
  }
#endif  // BUILDFLAG(ENABLE_PDF)

  net::HttpRequestHeaders headers;

  if (params_.media_type == ContextMenuDataMediaType::kImage) {
    headers.SetHeaderIfMissing(net::HttpRequestHeaders::kAccept,
                               blink::network_utils::ImageAcceptHeader());
  }
  content::Referrer referrer = CreateReferrer(url, params_);
  bool is_subresource = params_.media_type != ContextMenuDataMediaType::kNone &&
                        !params_.is_image_media_plugin_document;
  source_web_contents_->SaveFrameWithHeaders(url, referrer, headers.ToString(),
                                             params_.suggested_filename,
                                             frame_host, is_subresource);
}

void RenderViewContextMenu::ExecGlic() {
  // Context menus remain open across navigations on Views platforms. Bail out
  // if the originating document is no longer the active primary page to avoid
  // cross-navigation selection leaks, eligibility bypasses, or null-derefs.
  content::RenderFrameHost* source_frame =
      source_document_at_menu_open_.AsRenderFrameHostIfValid();
  if (!source_frame ||
      &source_frame->GetPage() != &source_web_contents_->GetPrimaryPage()) {
    return;
  }

  if (glic::GlicEnabling::IsContextualMenuItemEnabled(GetProfile(),
                                                      params_.selection_text)) {
    glic_item_executed_ = true;
    glic::GlicContextMenuInvocationHelper::HandleContextualMenuClick(
        tabs::TabInterface::MaybeGetFromContents(source_web_contents_),
        params_.selection_text, source_frame->GetGlobalId());
  }
}

void RenderViewContextMenu::ExecGlicSmartSuggestion() {
  // See `ExecGlic()` for why the source document must still be active.
  content::RenderFrameHost* source_frame =
      source_document_at_menu_open_.AsRenderFrameHostIfValid();
  if (!source_frame ||
      &source_frame->GetPage() != &source_web_contents_->GetPrimaryPage()) {
    return;
  }

  UserEducationService::MaybeNotifyNewBadgeFeatureUsed(
      GetBrowserContext(), features::kGlicSuggestionContextMenu);
  glic::GlicContextMenuInvocationHelper::HandleSmartSuggestionClick(
      *source_frame, params_);
}

void RenderViewContextMenu::ExecGlicShareImage() {
  if (!glic::GlicEnabling::IsShareImageEnabledForProfile(GetProfile())) {
    // If this has changed since the context menu was summoned, bail early.
    return;
  }
  glic_share_image_item_executed_ = true;
  if (auto* glic_service = glic::GlicKeyedService::Get(browser_context_)) {
    glic_service->ShareContextImage(
        tabs::TabInterface::MaybeGetFromContents(source_web_contents_),
        GetRenderFrameHost(), params().src_url);
  }
}

void RenderViewContextMenu::ExecIndigo() {
  // See `ExecGlic()` for why the source document must still be active.
  content::RenderFrameHost* source_frame =
      source_document_at_menu_open_.AsRenderFrameHostIfValid();
  if (!source_frame ||
      &source_frame->GetPage() != &source_web_contents_->GetPrimaryPage()) {
    return;
  }

  // Invokes the page-level Try on You image replacement flow on the detected
  // product image.
  if (auto* controller = indigo::IndigoPageActionController::From(
          tabs::TabInterface::MaybeGetFromContents(source_web_contents_))) {
    UserEducationService::MaybeNotifyNewBadgeFeatureUsed(
        GetBrowserContext(), features::kIndigoContextMenu);
    if (auto* user_ed = BrowserUserEducationInterface::From(GetBrowser())) {
      user_ed->NotifyFeaturePromoFeatureUsed(
          feature_engagement::kIPHIndigoContextMenuToastFeature,
          FeaturePromoFeatureUsedAction::kClosePromoIfPresent);
    }
    indigo::RecordContextMenuTargetType(
        content_type_->SupportsGroup(
            ContextMenuContentType::ITEM_GROUP_MEDIA_IMAGE)
            ? indigo::IndigoContextMenuTargetType::kImage
            : indigo::IndigoContextMenuTargetType::kPage);
    controller->InvokeAction(indigo::EntryPoint::kContextMenu);
  }
}

void RenderViewContextMenu::ExecExitFullscreen() {
  BrowserWindowInterface* browser = GetBrowser();
  if (!browser) {
    NOTREACHED();
  }

  ExclusiveAccessManager* manager = ExclusiveAccessManager::From(browser);
  if (manager) {
    manager->ExitExclusiveAccess();
  }
}

void RenderViewContextMenu::ExecCopyLinkText() {
  ui::ScopedClipboardWriter scw(
      ui::ClipboardBuffer::kCopyPaste,
      CreateDataEndpoint(/*notify_if_restricted=*/true));
  scw.SetDataSourceURL(main_frame_url_, current_url_);
  scw.WriteText(params_.link_text);
}

void RenderViewContextMenu::ExecCopyImageAt() {
  RenderFrameHost* frame_host = GetRenderFrameHost();
  if (!frame_host) {
    return;
  }

  // When an image has been replaced with an Indigo transformation, the rendered
  // pixels are derived from the generated replacement image rather than the
  // original merchant image in the main frame DOM. Note that in this case only
  // the bitmap representation is copied to the clipboard; other formats (such
  // as HTML or URL) written by the standard CopyImageAt path are omitted.
  std::optional<IndigoReplacementInfo> indigo_info;
  if (base::FeatureList::IsEnabled(features::kIndigoContextMenuCopy)) {
    indigo_info = GetIndigoReplacementInfo();
  }

  if (indigo_info) {
    // `indigo_info->subframe_rfh` is the child extension subframe that keys the
    // replacement in `IndigoImageReplacementManager`, whereas `frame_host` is
    // the parent embedder frame to which clipboard source attribution and
    // Enterprise Data Protection policies apply.
    content::GlobalRenderFrameHostId rfh_id = frame_host->GetGlobalId();
    indigo_info->manager->GetReplacementImageForExport(
        *indigo_info->subframe_rfh,
        base::BindOnce(
            [](content::GlobalRenderFrameHostId rfh_id,
               const SkBitmap& bitmap) {
              if (content::RenderFrameHost* rfh =
                      content::RenderFrameHost::FromID(rfh_id)) {
                enterprise_data_protection::CopyImageToClipboard(*rfh, bitmap);
              }
            },
            rfh_id));
  } else {
    frame_host->CopyImageAt(params_.x, params_.y);
  }

#if !BUILDFLAG(IS_ANDROID)
  if (enterprise_data_protection::IsClipboardCopyAllowedByPolicyForUI(
          GetWebContentsForDataControls())) {
    auto* const toast_controller = GetToastController();
    if (toast_controller) {
      toast_controller->MaybeShowToast(ToastParams(ToastId::kImageCopied));
    }
  }
#endif
}

void RenderViewContextMenu::ExecSearchLensForImage(int event_flags) {
  CoreTabHelper* core_tab_helper =
      CoreTabHelper::FromWebContents(source_web_contents_);
  if (!core_tab_helper) {
    return;
  }
  RenderFrameHost* render_frame_host = GetRenderFrameHost();
  if (!render_frame_host) {
    return;
  }

  // TODO(crbug.com/428031945): Clean up once LensOverlayKeyboardSelection
  // lands.
  bool use_keyboard_accessibility_fallback =
      IsLensOptionEnteredThroughKeyboard(event_flags) &&
      !lens::features::IsLensOverlayKeyboardSelectionEnabled();
  bool lens_overlay_for_image_search_enabled =
      lens::LensOverlayEntryPointController::From(GetBrowser())->IsEnabled() &&
      lens::features::UseLensOverlayForImageSearch();
  if (lens_overlay_for_image_search_enabled &&
      !use_keyboard_accessibility_fallback) {
    lens::RecordAmbientSearchQuery(
        lens::AmbientSearchEntryPoint::
            CONTEXT_MENU_SEARCH_IMAGE_WITH_LENS_OVERLAY);

    auto view_bounds = render_frame_host->GetView()->GetViewBounds();
    auto tab_bounds = source_web_contents_->GetViewBounds();
    float device_scale_factor =
        render_frame_host->GetView()->GetDeviceScaleFactor();
    mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame>
        chrome_render_frame;
    render_frame_host->GetRemoteAssociatedInterfaces()->GetInterface(
        &chrome_render_frame);
    // Bind the InterfacePtr into the callback so that it's kept alive until
    // there's either a connection error or a response.
    auto* frame = chrome_render_frame.get();

    frame->RequestBitmapForContextNodeWithBoundsHint(base::BindOnce(
        &RenderViewContextMenu::OpenLensOverlayWithPreselectedRegion,
        weak_pointer_factory_.GetWeakPtr(), std::move(chrome_render_frame),
        lens::LensOverlayInvocationSource::kContentAreaContextMenuImage,
        tab_bounds, view_bounds, device_scale_factor));
  } else {
    // If keyboard selection in Lens Overlay is disabled, when the Lens image
    // search feature is entered via the context menu with a Keyboard action,
    // use the Lens region search flow through core_tab_helper instead of the
    // Lens Overlay flow.
    lens::RecordAmbientSearchQuery(
        lens_overlay_for_image_search_enabled
            ? lens::AmbientSearchEntryPoint::
                  CONTEXT_MENU_SEARCH_IMAGE_WITH_LENS_OVERLAY_ACCESSIBILITY_FALLBACK
            : lens::AmbientSearchEntryPoint::
                  CONTEXT_MENU_SEARCH_IMAGE_WITH_GOOGLE_LENS);
    core_tab_helper->SearchWithLens(
        render_frame_host, params().src_url,
        lens::EntryPoint::CHROME_SEARCH_WITH_GOOGLE_LENS_CONTEXT_MENU_ITEM);
  }
}

void RenderViewContextMenu::OpenLensOverlayWithPreselectedRegion(
    mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame>
        chrome_render_frame,
    lens::LensOverlayInvocationSource invocation_source,
    const gfx::Rect& tab_bounds,
    const gfx::Rect& view_bounds,
    float device_scale_factor,
    const SkBitmap& region_bitmap,
    const gfx::Rect& region_bounds) {
  // Scale the region bounds, which are in physical pixels, to device pixels.
  auto scaled_region_bounds =
      gfx::ScaleToEnclosedRect(region_bounds, 1.f / device_scale_factor);
  LensSearchController* const controller =
      LensSearchController::FromTabWebContents(source_web_contents_);
  CHECK(controller);
  controller->OpenLensOverlayWithPendingRegionFromBounds(
      invocation_source, tab_bounds, view_bounds, scaled_region_bounds,
      region_bitmap);
}

void RenderViewContextMenu::ExecRegionSearch(
    int event_flags,
    bool is_google_default_search_provider) {
  BrowserWindowInterface* browser = GetBrowser();
  CHECK(browser);

  bool lens_overlay_for_region_search_enabled =
      lens::LensOverlayEntryPointController::From(GetBrowser())->IsEnabled();
  // If Lens overlay is enabled but keyboard selection is disabled and the user
  // triggered the context menu option via keyboard, use the Lens region search
  // flow (with results forced into a new tab) instead of the Lens Overlay flow.
  // TODO(crbug.com/428031945): Clean up once LensOverlayKeyboardSelection
  // lands.
  bool use_keyboard_accessibility_fallback =
      IsLensOptionEnteredThroughKeyboard(event_flags) &&
      !lens::features::IsLensOverlayKeyboardSelectionEnabled();
  if (lens_overlay_for_region_search_enabled) {
    UserEducationService::MaybeNotifyNewBadgeFeatureUsed(
        GetBrowserContext(), lens::features::kLensOverlay);
    if (!use_keyboard_accessibility_fallback) {
      lens::RecordAmbientSearchQuery(
          lens::AmbientSearchEntryPoint::
              CONTEXT_MENU_SEARCH_REGION_WITH_LENS_OVERLAY);
      LensSearchController* const controller =
          LensSearchController::FromTabWebContents(embedder_web_contents_);
      CHECK(controller);
      controller->OpenLensOverlay(
          lens::LensOverlayInvocationSource::kContentAreaContextMenuPage,
          /*should_show_csb=*/!contextual_tasks::
              AreContextualTasksUpdatedEntryPointsEnabled(GetProfile()));
      return;
    }
  }

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  // If Lens fullscreen search is enabled, we want to send every region search
  // as a fullscreen capture.
  // TODO(crbug.com/428031945): Clean up once LensOverlayKeyboardSelection
  // lands.
  const bool use_fullscreen_capture = use_keyboard_accessibility_fallback;
  const lens::AmbientSearchEntryPoint entry_point =
      lens_overlay_for_region_search_enabled
          ? lens::AmbientSearchEntryPoint::
                CONTEXT_MENU_SEARCH_REGION_WITH_LENS_OVERLAY_ACCESSIBILITY_FALLBACK
      : is_google_default_search_provider
          ? lens::AmbientSearchEntryPoint::
                CONTEXT_MENU_SEARCH_REGION_WITH_GOOGLE_LENS
          : lens::AmbientSearchEntryPoint::CONTEXT_MENU_SEARCH_REGION_WITH_WEB;
  base::WeakPtr<RenderViewContextMenu> weak_this =
      weak_pointer_factory_.GetWeakPtr();
  lens::LensRegionSearchController::From(browser)->Start(
      embedder_web_contents_, use_fullscreen_capture,
      is_google_default_search_provider, entry_point);
  // `Start()` may show an activatable bubble whose activation change
  // synchronously closes the owning tab and destroys `this`.
  if (!weak_this) {
    return;
  }
  lens_region_search_controller_started_for_testing_ = true;
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)
}

void RenderViewContextMenu::ExecSearchWebForImage() {
  CoreTabHelper* core_tab_helper =
      CoreTabHelper::FromWebContents(source_web_contents_);
  if (!core_tab_helper) {
    return;
  }
  RenderFrameHost* render_frame_host = GetRenderFrameHost();
  if (!render_frame_host) {
    return;
  }
  lens::RecordAmbientSearchQuery(
      lens::AmbientSearchEntryPoint::CONTEXT_MENU_SEARCH_IMAGE_WITH_WEB);
  core_tab_helper->SearchByImage(render_frame_host, params().src_url);
}

void RenderViewContextMenu::ExecLoadImage() {
  RenderFrameHost* render_frame_host = GetRenderFrameHost();
  if (!render_frame_host) {
    return;
  }
  mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame> chrome_render_frame;
  render_frame_host->GetRemoteAssociatedInterfaces()->GetInterface(
      &chrome_render_frame);
  chrome_render_frame->RequestReloadImageForContextNode();
}

void RenderViewContextMenu::ExecLoop() {
  base::RecordAction(UserMetricsAction("MediaContextMenu_Loop"));
  MediaPlayerAction(blink::mojom::MediaPlayerAction(
      blink::mojom::MediaPlayerActionType::kLoop,
      !IsCommandIdChecked(IDC_CONTENT_CONTEXT_LOOP)));
}

void RenderViewContextMenu::ExecControls() {
  base::RecordAction(UserMetricsAction("MediaContextMenu_Controls"));
  MediaPlayerAction(blink::mojom::MediaPlayerAction(
      blink::mojom::MediaPlayerActionType::kControls,
      !IsCommandIdChecked(IDC_CONTENT_CONTEXT_CONTROLS)));
}

void RenderViewContextMenu::ExecSaveVideoFrameAs() {
  base::RecordAction(UserMetricsAction("MediaContextMenu_SaveVideoFrameAs"));
  RecordDownloadSource(DOWNLOAD_INITIATED_BY_CONTEXT_MENU);
  MediaPlayerAction(blink::mojom::MediaPlayerAction(
      blink::mojom::MediaPlayerActionType::kSaveVideoFrameAs,
      /*enable=*/true));
}

void RenderViewContextMenu::ExecCopyVideoFrame() {
  base::RecordAction(UserMetricsAction("MediaContextMenu_CopyVideoFrame"));
  MediaPlayerAction(blink::mojom::MediaPlayerAction(
      blink::mojom::MediaPlayerActionType::kCopyVideoFrame,
      /*enable=*/true));
#if !BUILDFLAG(IS_ANDROID)
  bool copy_allowed_by_policy =
      enterprise_data_protection::IsClipboardCopyAllowedByPolicyForUI(
          GetWebContentsForDataControls());
  if (copy_allowed_by_policy) {
    auto* const toast_controller = GetToastController();
    if (toast_controller) {
      toast_controller->MaybeShowToast(ToastParams(ToastId::kVideoFrameCopied));
    }
  }
  if (RenderFrameHost* frame_host = GetRenderFrameHost();
      !copy_allowed_by_policy && frame_host) {
    enterprise_data_protection::ClipboardToastTracker::GetForProfile(
        GetProfile())
        ->MarkVideoFrameCopy(frame_host->GetGlobalId());
  }
#endif
}

void RenderViewContextMenu::ExecSearchForVideoFrame(int event_flags,
                                                    bool is_lens_query) {
  base::RecordAction(UserMetricsAction("MediaContextMenu_SearchForVideoFrame"));

  RenderFrameHost* frame_host = GetRenderFrameHost();
  if (!frame_host) {
    return;
  }

  frame_host->RequestVideoFrameAtWithBoundsHint(
      gfx::Point(params_.x, params_.y),
      gfx::Size(lens::kMaxPixelsForImageSearch, lens::kMaxPixelsForImageSearch),
      lens::kMaxAreaForImageSearch,
      base::BindOnce(&RenderViewContextMenu::SearchForVideoFrame,
                     weak_pointer_factory_.GetWeakPtr(), event_flags,
                     is_lens_query));
}

void RenderViewContextMenu::ExecLiveCaption() {
  PrefService* prefs = GetPrefs(browser_context_);
  bool is_enabled = !prefs->GetBoolean(prefs::kLiveCaptionEnabled);
  prefs->SetBoolean(prefs::kLiveCaptionEnabled, is_enabled);
  base::UmaHistogramBoolean("Accessibility.LiveCaption.EnableFromContextMenu",
                            is_enabled);
}

void RenderViewContextMenu::ExecRotateCW() {
  base::RecordAction(UserMetricsAction("PluginContextMenu_RotateClockwise"));
  PluginActionAt(gfx::Point(params_.x, params_.y),
                 blink::mojom::PluginActionType::kRotate90Clockwise);
}

void RenderViewContextMenu::ExecRotateCCW() {
  base::RecordAction(
      UserMetricsAction("PluginContextMenu_RotateCounterclockwise"));
  PluginActionAt(gfx::Point(params_.x, params_.y),
                 blink::mojom::PluginActionType::kRotate90Counterclockwise);
}

void RenderViewContextMenu::ExecReloadPackagedApp() {
  const Extension* platform_app = GetExtension();
  CHECK(platform_app, base::NotFatalUntil::M163);
  CHECK(platform_app->is_platform_app(), base::NotFatalUntil::M163);

  extensions::ExtensionRegistrar::Get(browser_context_)
      ->ReloadExtension(platform_app->id());
}

void RenderViewContextMenu::ExecRestartPackagedApp() {
  const Extension* platform_app = GetExtension();
  CHECK(platform_app, base::NotFatalUntil::M163);
  CHECK(platform_app->is_platform_app(), base::NotFatalUntil::M163);

  apps::AppLoadService::Get(GetProfile())
      ->RestartApplication(platform_app->id());
}

void RenderViewContextMenu::ExecPrint() {
#if BUILDFLAG(ENABLE_PRINTING)
  const bool print_preview_disabled =
      GetPrefs(browser_context_)->GetBoolean(prefs::kPrintPreviewDisabled);
  if (params_.media_type != ContextMenuDataMediaType::kNone) {
    RenderFrameHost* rfh = GetRenderFrameHost();
    if (rfh) {
      printing::StartPrintNodeUnderContextMenu(rfh, print_preview_disabled);
    }
    return;
  }

  printing::StartPrint(source_web_contents_,
#if BUILDFLAG(IS_CHROMEOS)
                       mojo::NullAssociatedRemote(),
#endif
                       print_preview_disabled, !params_.selection_text.empty());
#endif  // BUILDFLAG(ENABLE_PRINTING)
}

void RenderViewContextMenu::ExecRouteMedia() {
  base::RecordAction(UserMetricsAction("MediaContextMenu_RouteMedia"));

  media_router::MediaRouterDialogController* dialog_controller =
      media_router::MediaRouterDialogController::GetOrCreateForWebContents(
          embedder_web_contents_);
  if (!dialog_controller) {
    return;
  }

  dialog_controller->ShowMediaRouterDialog(
      media_router::MediaRouterDialogActivationLocation::CONTEXTUAL_MENU);
}

void RenderViewContextMenu::ExecTranslate() {
  ChromeTranslateClient* chrome_translate_client =
      ChromeTranslateClient::FromWebContents(embedder_web_contents_);
  if (!chrome_translate_client) {
    return;
  }

  translate::TranslateManager* manager =
      chrome_translate_client->GetTranslateManager();
  CHECK(manager, base::NotFatalUntil::M163);
  manager->ShowTranslateUI(/*auto_translate=*/true,
                           /*triggered_from_menu=*/true);
}

void RenderViewContextMenu::ExecPartialTranslate() {
  std::string source_language;
  std::string target_language;

  ChromeTranslateClient* chrome_translate_client =
      ChromeTranslateClient::FromWebContents(embedder_web_contents_);
  if (chrome_translate_client) {
    chrome_translate_client->GetTranslateLanguages(
        embedder_web_contents_, &source_language, &target_language,
        /*for_display=*/false);
    BrowserWindowInterface* browser = GetBrowser();
    if (browser) {
      TranslateController* controller = TranslateController::From(browser);
      if (controller) {
        controller->StartPartialTranslate(source_language, target_language,
                                          params_.selection_text);
      }
    }
  }
}

void RenderViewContextMenu::ExecLanguageSettings(int event_flags) {
// Open the browser language settings.
// Exception: On Ash, the browser language settings consists solely of a link to
// the OS language settings, so just open the OS settings directly.
#if BUILDFLAG(IS_CHROMEOS)
  chrome::SettingsWindowManager::GetInstance()->ShowOSSettings(
      GetProfile(), chromeos::settings::mojom::kLanguagesSubpagePath);
#else
  ui::mojom::WindowOpenDisposition disposition = ui::DispositionFromEventFlags(
      event_flags, ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  GURL url = chrome::GetSettingsUrl(chrome::kLanguageOptionsSubPage);
  OpenURL(url, GURL(), {}, disposition, ui::PAGE_TRANSITION_LINK);
#endif
}

void RenderViewContextMenu::ExecProtocolHandlerSettings(int event_flags) {
  base::RecordAction(
      UserMetricsAction("RegisterProtocolHandler.ContextMenu_Settings"));
  ui::mojom::WindowOpenDisposition disposition = ui::DispositionFromEventFlags(
      event_flags, ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  GURL url = chrome::GetSettingsUrl(chrome::kHandlerSettingsSubPage);
  OpenURL(url, GURL(), {}, disposition, ui::PAGE_TRANSITION_LINK);
}

void RenderViewContextMenu::MaybeAppendOpenGlicItem(bool add_separator) {
  if (glic_item_shown_) {
    return;
  }
  if (!content_type_->SupportsGroup(ContextMenuContentType::ITEM_GROUP_GLIC)) {
    return;
  }

  // Append an item for opening Glic
  if (!IsNormalBrowser()) {
    return;
  }

  if (IsPasswordField()) {
    return;
  }

  if (glic::GlicEnabling::IsContextualMenuItemEnabled(GetProfile(),
                                                      params_.selection_text) &&
      !IsAnyGlicWebContents(this)) {
    base::ReplaceChars(params_.selection_text, AutocompleteInput::kInvalidChars,
                       u" ", &params_.selection_text);
    base::TrimWhitespace(params_.selection_text, base::TRIM_ALL,
                         &params_.selection_text);
    const bool is_page_eligible = IsPageContextEligible(source_web_contents_);
    const bool show_text_selection_menu_item =
        glic::GlicEnabling::IsTextSelectionContextMenuEnabled(GetProfile()) &&
        !params_.selection_text.empty() && is_page_eligible;

    const std::string arm = glic::GetGlicProviderSpec(GetProfile())
                                .GetContextMenuFeatureParams()
                                .variant;
    const bool show_summarize_page = (arm == "arm2");

    std::u16string label;
    if (show_text_selection_menu_item) {
      std::u16string printable_selection_text = PrintableSelectionText();
      EscapeAmpersands(&printable_selection_text);
      // The auto-submit arm sends the page along with the selection, so the
      // label mentions both.
      const int label_id =
          glic::GetGlicProviderSpec(GetProfile())
                  .GetTextSelectionContextMenuFeatureParams()
                  .auto_submit
              ? IDS_GLIC_CONTEXT_MENU_ASK_GEMINI_ABOUT_PAGE_AND_SELECTION
              : IDS_GLIC_CONTEXT_MENU_ASK_GEMINI_ABOUT;
      label = l10n_util::GetStringFUTF16(label_id, printable_selection_text);
    } else if (show_summarize_page) {
      label = l10n_util::GetStringUTF16(
          IDS_GLIC_CONTEXT_MENU_SUMMARIZE_PAGE_WITH_GEMINI);
    } else {
      label = l10n_util::GetStringUTF16(
          IDS_GLIC_BUTTON_ENTRYPOINT_ASK_GEMINI_LABEL);
    }

    menu_model_.AddItemWithIcon(IDC_CONTENT_CONTEXT_GLIC, label,
                                ui::ImageModel::FromVectorIcon(
                                    glic::GlicVectorIconManager::GetVectorIcon(
                                        IDR_GLIC_BUTTON_VECTOR_ICON),
                                    ui::kColorMenuIcon, kTabMenuIconSize));
    menu_model_.SetIsNewFeatureAt(
        menu_model_.GetItemCount() - 1,
        glic::MaybeShowContextMenuNewBadge(GetBrowserContext()));
    if (add_separator) {
      menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
    }
    glic_item_shown_ = true;
  }
}

bool RenderViewContextMenu::CanAppendGlicSmartSuggestionItem() const {
  auto* identity_manager = IdentityManagerFactory::GetForProfile(GetProfile());
  return IsNormalBrowser() && !IsAnyGlicWebContents(this) &&
         glic::GlicEnabling::IsEnabledForProfile(GetProfile()) &&
         identity_manager &&
         identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin) &&
         glic::GetGlicProviderSpec(GetProfile())
             .SupportsFeature(glic::GlicFeature::kSmartSuggestionContextMenu) &&
         IsPageContextEligible(embedder_web_contents_);
}

void RenderViewContextMenu::AppendGlicSmartSuggestionItem(
    const std::u16string& label) {
  menu_model_.AddItemWithIcon(
      IDC_CONTENT_CONTEXT_GLIC_SMART_SUGGESTION, label,
      ui::ImageModel::FromVectorIcon(features::IsRoundedIconsEnabled()
                                         ? kTextAnalysisIcon
                                         : kTextAnalysisOldIcon,
                                     ui::kColorMenuIcon, kTabMenuIconSize));
  menu_model_.SetIsNewFeatureAt(
      menu_model_.GetItemCount() - 1,
      UserEducationService::MaybeShowNewBadge(
          GetBrowserContext(), features::kGlicSuggestionContextMenu));
  menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
}

void RenderViewContextMenu::MaybeAppendGlicSmartSuggestionItem() {
  if (!CanAppendGlicSmartSuggestionItem() || IsPasswordField()) {
    return;
  }
  const bool has_selection =
      !base::TrimWhitespace(params_.selection_text, base::TRIM_ALL).empty();
  const bool is_image = content_type_->SupportsGroup(
                            ContextMenuContentType::ITEM_GROUP_MEDIA_IMAGE) &&
                        params_.has_image_contents &&
                        !params_.node_bounds.IsEmpty();
  if (!has_selection && !is_image &&
      content_type_->SupportsGroup(ContextMenuContentType::ITEM_GROUP_LINK)) {
    return;
  }
  const bool is_editable = content_type_->SupportsGroup(
                               ContextMenuContentType::ITEM_GROUP_EDITABLE) &&
                           !params_.node_bounds.IsEmpty();
  const bool is_page =
      content_type_->SupportsGroup(ContextMenuContentType::ITEM_GROUP_PAGE) ||
      (content_type_->SupportsGroup(
           ContextMenuContentType::ITEM_GROUP_MEDIA_PLUGIN) &&
       IsFullPagePlugin());
  if (!has_selection && !is_image && !is_editable && !is_page) {
    return;
  }

  // A text selection takes precedence over an image.
  std::u16string label;
  if (has_selection) {
    std::u16string printable_selection_text = PrintableSelectionText();
    base::ReplaceChars(printable_selection_text,
                       AutocompleteInput::kInvalidChars, u" ",
                       &printable_selection_text);
    base::TrimWhitespace(printable_selection_text, base::TRIM_ALL,
                         &printable_selection_text);
    EscapeAmpersands(&printable_selection_text);
    label = l10n_util::GetStringFUTF16(
        IDS_GLIC_CONTEXT_MENU_ASK_ABOUT_SELECTION, printable_selection_text);
  } else if (is_page) {
    label =
        l10n_util::GetStringUTF16(IDS_GLIC_CONTEXT_MENU_ASK_ABOUT_THIS_PAGE);
  } else {
    label = l10n_util::GetStringUTF16(IDS_GLIC_CONTEXT_MENU_ASK_ABOUT_THIS);
  }

  AppendGlicSmartSuggestionItem(label);
}

void RenderViewContextMenu::ExecPictureInPicture() {
  bool picture_in_picture_active =
      IsCommandIdChecked(IDC_CONTENT_CONTEXT_PICTUREINPICTURE);

  if (picture_in_picture_active) {
    base::RecordAction(
        UserMetricsAction("MediaContextMenu_ExitPictureInPicture"));
  } else {
    base::RecordAction(
        UserMetricsAction("MediaContextMenu_EnterPictureInPicture"));
  }

  MediaPlayerAction(blink::mojom::MediaPlayerAction(
      blink::mojom::MediaPlayerActionType::kPictureInPicture,
      !picture_in_picture_active));
}

void RenderViewContextMenu::MediaPlayerAction(
    const blink::mojom::MediaPlayerAction& action) {
  if (auto* frame_host = GetRenderFrameHost(); frame_host) {
    frame_host->ExecuteMediaPlayerActionAtLocation(
        gfx::Point(params_.x, params_.y), action);
  }
}

void RenderViewContextMenu::SearchForVideoFrame(
    int event_flags,
    bool is_lens_query,
    const SkBitmap& bitmap,
    const gfx::Rect& region_bounds) {
  if (bitmap.isNull()) {
    return;
  }

  bool lens_overlay_for_video_search_enabled =
      lens::LensOverlayEntryPointController::From(GetBrowser())->IsEnabled() &&
      lens::features::UseLensOverlayForVideoFrameSearch() && is_lens_query;
  // TODO(crbug/353984457): Clean this branching when the new server
  // results flow is ready.
  if (lens_overlay_for_video_search_enabled) {
    RenderFrameHost* render_frame_host = GetRenderFrameHost();
    if (!render_frame_host) {
      return;
    }

    auto tab_bounds = source_web_contents_->GetViewBounds();
    auto view_bounds = render_frame_host->GetView()->GetViewBounds();
    float device_scale_factor =
        render_frame_host->GetView()->GetDeviceScaleFactor();

    RecordAmbientSearchQuery(
        lens::AmbientSearchEntryPoint::
            CONTEXT_MENU_SEARCH_VIDEO_FRAME_WITH_LENS_OVERLAY);

    // OpenLensOverlayWithPreselectedRegion() only takes a `ChromeRenderFrame`
    // to keep it alive while the mojo calls run, which is not needed here.
    OpenLensOverlayWithPreselectedRegion(
        /*chrome_render_frame=*/mojo::AssociatedRemote<
            chrome::mojom::ChromeRenderFrame>(),
        lens::LensOverlayInvocationSource::kContentAreaContextMenuVideo,
        tab_bounds, view_bounds, device_scale_factor, bitmap, region_bounds);
    return;
  }

  // If not using Lens overlay for video frame search, fallback to use
  // CoreTabHelper.
  CoreTabHelper* core_tab_helper =
      CoreTabHelper::FromWebContents(source_web_contents_);
  if (!core_tab_helper) {
    return;
  }

  auto image =
      gfx::Image(gfx::ImageSkia::CreateFromBitmap(bitmap, /*scale=*/1));

  if (is_lens_query) {
    RecordAmbientSearchQuery(
        lens_overlay_for_video_search_enabled
            ? lens::AmbientSearchEntryPoint::
                  CONTEXT_MENU_SEARCH_VIDEO_WITH_LENS_OVERLAY_ACCESSIBILITY_FALLBACK
            : lens::AmbientSearchEntryPoint::
                  CONTEXT_MENU_SEARCH_VIDEO_FRAME_WITH_GOOGLE_LENS);
    core_tab_helper->SearchWithLens(
        image, lens::EntryPoint::CHROME_VIDEO_FRAME_SEARCH_CONTEXT_MENU_ITEM);
  } else {
    RecordAmbientSearchQuery(lens::AmbientSearchEntryPoint::
                                 CONTEXT_MENU_SEARCH_VIDEO_FRAME_WITH_WEB);
    core_tab_helper->SearchByImage(image);
  }
}

void RenderViewContextMenu::PluginActionAt(
    const gfx::Point& location,
    blink::mojom::PluginActionType plugin_action) {
  content::RenderFrameHost* plugin_rfh =
      source_web_contents_->GetPrimaryMainFrame();
#if BUILDFLAG(ENABLE_PDF)
  content::RenderFrameHost* rfh = GetRenderFrameHost();
  if (IsFrameInPdfViewer(rfh)) {
    // The current frame should be the PDF plugin frame. The PDF extension
    // frame shouldn't be performing any plugin actions.
    CHECK(rfh->GetProcess()->IsPdf());
    plugin_rfh = rfh;
  }
#endif

  plugin_rfh->ExecutePluginActionAtLocalLocation(location, plugin_action);

  if (execute_plugin_action_callback_) {
    std::move(execute_plugin_action_callback_).Run(plugin_rfh, plugin_action);
  }
}

void RenderViewContextMenu::OpenTextQueryInLens() {
  auto* const controller =
      LensSearchController::FromTabWebContents(source_web_contents_);
  CHECK(controller);
  controller->IssueTextSearchRequest(
      lens::LensOverlayInvocationSource::kContentAreaContextMenuText,
      base::UTF16ToUTF8(params_.selection_text),
      /*additional_query_parameters=*/{},
      // TODO(crbug.com/432490312): Match type here is likely not ideal.
      // Investigate removing match type from this function.
      omnibox::AutocompleteMatchType::kSearchWhatYouTyped,
      /*is_zero_prefix_suggestion=*/false,
      /*suppress_contextualization=*/
      !lens::features::
          IsLensOverlayTextSelectionContextMenuEntrypointContextualized());
}

content::WebContents* RenderViewContextMenu::GetWebContentsForDataControls()
    const {
  if (auto* glue =
          ReadAnythingControllerGlue::FromWebContents(source_web_contents_)) {
    if (glue->controller() && glue->controller()->tab()) {
      if (auto* contents = glue->controller()->tab()->GetContents()) {
        return contents;
      }
    }
  }
  return source_web_contents_;
}

url::Origin RenderViewContextMenu::GetInitiatorOrigin() const {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (is_source_pdf_process_) {
    return extensions::util::SanitizeInitiatorOriginForPdfProcess(
               params_.frame_origin)
        .value_or(url::Origin());
  }
#endif
  return params_.frame_origin;
}

BrowserWindowInterface* RenderViewContextMenu::GetBrowser() const {
  return GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(
      embedder_web_contents_);
}

bool RenderViewContextMenu::IsNormalBrowser() const {
  const BrowserWindowInterface* browser = GetBrowser();
  return browser && browser->GetType() == BrowserWindowInterface::TYPE_NORMAL;
}

ToastController* RenderViewContextMenu::GetToastController() const {
  // If the context menu is opened in a normal tab, get the browser directly.
  BrowserWindowInterface* browser = GetBrowser();

#if !BUILDFLAG(IS_ANDROID)
  // Otherwise, if the menu is opened in embedded WebUI, attempt to find the
  // related browser from its embedding context.
  if (!browser) {
    browser = webui::GetBrowserWindowInterface(embedder_web_contents_);
  }
#endif

  return browser ? ToastController::From(browser) : nullptr;
}

bool RenderViewContextMenu::CanTranslate(bool menu_logging) {
  ChromeTranslateClient* chrome_translate_client =
      ChromeTranslateClient::FromWebContents(embedder_web_contents_);
  return chrome_translate_client &&
         chrome_translate_client->GetTranslateManager()->CanManuallyTranslate(
             menu_logging);
}

bool RenderViewContextMenu::CanPartiallyTranslate() {
  ChromeTranslateClient* chrome_translate_client =
      ChromeTranslateClient::FromWebContents(embedder_web_contents_);
  return chrome_translate_client &&
         chrome_translate_client->GetTranslateManager()
             ->CanPartiallyTranslate();
}

void RenderViewContextMenu::MaybePrepareForLensQuery() {
  if (!lens::IsDefaultSearchProviderGoogleForLens(GetProfile())) {
    return;
  }

  // Lens preparation
  IssuePreconnectionToUrl(/*anonymization_key_url=*/"https://google.com",
                          lens::kHomepageURLForLens);
  if (!base::SysInfo::IsLowEndDevice()) {
    content::SpareRenderProcessHostManager::Get().WarmupSpare(browser_context_);
  }
}

#if BUILDFLAG(IS_CHROMEOS)
void RenderViewContextMenu::ShowClipboardHistoryMenu(int event_flags) {
  auto* const host_native_view =
      GetRenderFrameHost() ? GetRenderFrameHost()->GetNativeView() : nullptr;
  if (!host_native_view) {
    return;
  }

  // Calculate the anchor point in screen coordinates.
  gfx::Point anchor_point_in_screen =
      host_native_view->GetBoundsInScreen().origin();
  anchor_point_in_screen.Offset(params_.x, params_.y);

  // Calculate the menu source type from `event_flags`.
  const ui::mojom::MenuSourceType source_type =
      ui::GetMenuSourceType(event_flags);

  ash::ClipboardHistoryController::Get()->ShowMenu(
      gfx::Rect(anchor_point_in_screen, gfx::Size()), source_type,
      chromeos::clipboard_history::ShowSource::kRenderViewContextMenu,
      ash::ClipboardHistoryController::OnMenuClosingCallback(),
      CreateCanPasteCallback());
}

void RenderViewContextMenu::PasteClipboardHistoryItem(
    const base::UnguessableToken& item_id,
    int event_flags) {
  ash::ClipboardHistoryController::Get()->PasteClipboardItemById(
      item_id.ToString(), event_flags,
      chromeos::clipboard_history::ShowSource::kRenderViewContextSubmenu,
      CreateCanPasteCallback());
}

base::RepeatingCallback<bool()>
RenderViewContextMenu::CreateCanPasteCallback() {
  // Without a check, Ash pastes into whichever frame is focused.
  if (!base::FeatureList::IsEnabled(kContextMenuCommandsTargetSourceFrame)) {
    return base::RepeatingCallback<bool()>();
  }

  // Ash delivers the paste from a task that it posts after an item is chosen,
  // possibly after this menu has been destroyed. Ash pastes into whichever view
  // has focus, which CanSendEditCommandToSourceFrame() requires to be the
  // source frame's view.
  return base::BindRepeating(
      [](base::WeakPtr<RenderViewContextMenu> menu) {
        return menu && menu->CanSendEditCommandToSourceFrame();
      },
      weak_pointer_factory_.GetWeakPtr());
}
#endif  // BUILDFLAG(IS_CHROMEOS)

#if !BUILDFLAG(IS_ANDROID)
void RenderViewContextMenu::OpenLinkInSplitView() {
  BrowserWindowInterface* const browser = GetBrowser();
  CHECK(browser);
  CHECK(browser->GetType() == BrowserWindowInterface::TYPE_NORMAL);

  TabStripModel* const tab_strip_model = browser->GetTabStripModel();
  tabs::TabInterface* const source_tab =
      tabs::TabInterface::MaybeGetFromContents(source_web_contents_);
  if (source_tab && source_tab->IsSplit()) {
    // Navigate the inactive tab to the URL
    const split_tabs::SplitTabId split_id = source_tab->GetSplit().value();
    for (tabs::TabInterface* tab :
         tab_strip_model->GetSplitData(split_id)->ListTabs()) {
      if (tab != source_tab) {
        // Navigate the tab that wasn't the source of the context menu to the
        // URL. Preserve source attribution and mark as renderer-initiated so
        // pending cross-origin navigations cannot spoof the partner tab's
        // omnibox while still allowing link-click context-menu attribution.
        OpenURLParams open_params = GetOpenURLParamsWithExtraHeaders(
            params_.link_url, params_.frame_url, GetInitiatorOrigin(),
            ui::mojom::WindowOpenDisposition::kCurrentTab,
            ui::PAGE_TRANSITION_LINK,
            /*extra_headers=*/std::string(),
            /*started_from_context_menu=*/true);
        open_params.is_renderer_initiated = true;
        open_params.user_gesture = true;
        if (content::RenderFrameHost* source_rfh =
                source_document_at_menu_open_.AsRenderFrameHostIfValid()) {
          open_params.initiator_navigation_state =
              source_rfh->GetCurrentInitiatorNavigationState();
        }
        content::NavigationController::LoadURLParams params(open_params);
        auto navigation_handle =
            tab->GetContents()->GetController().LoadURLWithParams(params);
        if (navigation_handle) {
          page_load_metrics::NavigationInitiatorHolder::
              CreateForNavigationHandle(
                  *navigation_handle,
                  chrome_navigation_initiator::kContextMenuOpenLink);
        }
        break;
      }
    }
  } else {
    // Create new background tab.
    OpenURLParams params = GetOpenURLParamsWithExtraHeaders(
        params_.link_url, params_.frame_url, GetInitiatorOrigin(),
        ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
        ui::PAGE_TRANSITION_LINK,
        /*extra_headers=*/std::string(), /*started_from_context_menu=*/true);
    const WebContents* new_web_contents = source_web_contents_->OpenURL(
        params, page_load_metrics::NavigationInitiatorHolder::AttacherCallback(
                    chrome_navigation_initiator::kContextMenuOpenLink));
    if (!new_web_contents) {
      return;
    }
    const int new_tab_index =
        tab_strip_model->GetIndexOfWebContents(new_web_contents);
    if (new_tab_index == TabStripModel::kNoTab) {
      return;
    }

    // Create split and activate new tab.
    tab_strip_model->AddToNewSplit(
        {new_tab_index}, split_tabs::SplitTabVisualData(),
        split_tabs::SplitTabCreatedSource::kLinkContextMenu);
    tab_strip_model->ActivateTabAt(
        tab_strip_model->GetIndexOfWebContents(new_web_contents));
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

void RenderViewContextMenu::AddItemWithOptionalIcon(
    int command,
    int string,
    const gfx::VectorIcon& icon) {
  if (features::IsMenuSimplificationEnabled() && !icon.is_empty()) {
    menu_model_.AddItemWithStringIdAndIcon(
        command, string,
        ui::ImageModel::FromVectorIcon(icon, ui::kColorMenuIcon,
                                       ui::SimpleMenuModel::kDefaultIconSize));
  } else {
    menu_model_.AddItemWithStringId(command, string);
  }
}

bool RenderViewContextMenu::IsPasswordField() const {
  return params_.form_control_type ==
         blink::mojom::FormControlType::kInputPassword;
}

bool RenderViewContextMenu::ShouldUseSimplifiedTextSelection() const {
  return features::IsMenuSimplificationEnabled() &&
         !params_.selection_text.empty() && !params_.is_editable;
}

bool RenderViewContextMenu::CanAppendRegionSearchItem() const {
  if (!IsRegionSearchEnabled()) {
    return false;
  }

  auto* entry_point_controller =
      GetBrowser() ? lens::LensOverlayEntryPointController::From(GetBrowser())
                   : nullptr;

  if (entry_point_controller && entry_point_controller->IsEnabled()) {
    return entry_point_controller->AreVisible();
  }

  return GetImageSearchProvider() != nullptr;
}

bool RenderViewContextMenu::CanAppendSearchWebForImageItem() const {
  if (!params_.has_image_contents || !IsSearchAllowedByPolicy()) {
    return false;
  }

  auto* entry_point_controller =
      GetBrowser() ? lens::LensOverlayEntryPointController::From(GetBrowser())
                   : nullptr;
  if (entry_point_controller && entry_point_controller->IsEnabled() &&
      lens::features::UseLensOverlayForImageSearch()) {
    return entry_point_controller->AreVisible();
  }

  return GetImageSearchProvider() != nullptr;
}

bool RenderViewContextMenu::CanAppendGlicShareImageItem() const {
  if (!IsNormalBrowser() || glic_item_shown_ ||
      !params_.selection_text.empty()) {
    return false;
  }

  if (!glic::GlicEnabling::IsShareImageEnabledForProfile(GetProfile()) ||
      IsAnyGlicWebContents(this)) {
    return false;
  }

  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(source_web_contents_);
  if (!tab) {
    return false;
  }

  auto* helper = tabs::PageContextEligibilityHelper::From(tab);
  return helper &&
         helper->IsPageContextEligible() ==
             optimization_guide::PageContextEligibilityStatus::kEligible;
}

bool RenderViewContextMenu::CanAppendIndigoItem() const {
  if (!base::FeatureList::IsEnabled(features::kIndigo) ||
      !base::FeatureList::IsEnabled(features::kIndigoContextMenu)) {
    return false;
  }

  if (!IsNormalBrowser() || IsAnyGlicWebContents(this)) {
    return false;
  }

  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(source_web_contents_);
  auto* controller = indigo::IndigoPageActionController::From(tab);
  return controller && controller->IsPageEligible();
}

void RenderViewContextMenu::AppendLensGeminiSection() {
  if (!features::IsMenuSimplificationEnabled()) {
    return;
  }

  bool can_region =
      content_type_->SupportsGroup(ContextMenuContentType::ITEM_GROUP_PAGE) &&
      CanAppendRegionSearchItem();
  bool can_glic = content_type_->SupportsGroup(
                      ContextMenuContentType::ITEM_GROUP_GLICSHAREIMAGE) &&
                  CanAppendGlicShareImageItem();
  bool can_indigo = content_type_->SupportsGroup(
                        ContextMenuContentType::ITEM_GROUP_MEDIA_IMAGE) &&
                    CanAppendIndigoItem();
  bool can_image_search =
      content_type_->SupportsGroup(
          ContextMenuContentType::ITEM_GROUP_SEARCHWEBFORIMAGE) &&
      CanAppendSearchWebForImageItem();

  if (!can_region && !can_glic && !can_indigo && !can_image_search) {
    return;
  }

  menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);

  const bool glic_below_search =
      base::FeatureList::IsEnabled(features::kGlicContextMenuBelowSearch);
  if (!glic_below_search && can_glic) {
    AppendGlicShareImageItem();
  }
  if (can_region) {
    AppendRegionSearchItem();
  }
  if (can_image_search) {
    AppendSearchWebForImageItems();
  }
  if (glic_below_search && can_glic) {
    AppendGlicShareImageItem();
  }
  if (can_indigo) {
    AppendIndigoItem();
  }

  menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
}

void RenderViewContextMenu::AppendRevisedTextSelectionSection() {
  const bool glic_below_search =
      base::FeatureList::IsEnabled(features::kGlicContextMenuBelowSearch);
  if (!params_.link_url.is_empty()) {
    // Link + Selection case
    AppendCopyItem();
    AppendLinkToTextItems();
    AppendSaveToMemoryBanksItem();
    AppendPrintItem();
    AppendTranslateOrPartialTranslateItem();

    menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);

    if (!glic_below_search) {
      MaybeAppendOpenGlicItem(/*add_separator=*/false);
    }
    AppendSearchProvider();
    if (glic_below_search) {
      MaybeAppendOpenGlicItem(/*add_separator=*/false);
    }

    if (glic_item_shown_ || HasSearchProviderItem(menu_model_)) {
      menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
    }
  } else {
    // Pure Selection case
    AppendCopyItem();
    AppendLinkToTextItems();
    AppendPrintItem();

    menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);

    if (!glic_below_search) {
      MaybeAppendOpenGlicItem(/*add_separator=*/false);
    }
    AppendSearchProvider();
    if (glic_below_search) {
      MaybeAppendOpenGlicItem(/*add_separator=*/false);
    }

    if (glic_item_shown_ || HasSearchProviderItem(menu_model_)) {
      menu_model_.AddSeparator(ui::NORMAL_SEPARATOR);
    }

    AppendReadAnythingItem();
    AppendSaveToMemoryBanksItem();

    AppendTranslateOrPartialTranslateItem();
  }
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
bool RenderViewContextMenu::IsLinkToIsolatedWebApp() const {
  // Using `unfiltered_link_url`, because `link_url` is being replaced with
  // about:blank#blocked if the source is a normal site.
  return params_.unfiltered_link_url.has_scheme() &&
         params_.unfiltered_link_url.scheme() == webapps::kIsolatedAppScheme;
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

std::optional<RenderViewContextMenu::IndigoReplacementInfo>
RenderViewContextMenu::GetIndigoReplacementInfo() const {
  if (!params_.image_replacement_frame_token.has_value()) {
    return std::nullopt;
  }
  RenderFrameHost* frame_host = GetRenderFrameHost();
  if (!frame_host) {
    return std::nullopt;
  }

  content::RenderFrameHost* subframe_host =
      GetRenderFrameHostForFrameToken(frame_host->GetProcess()->GetID(),
                                      *params_.image_replacement_frame_token);
  if (!subframe_host || &subframe_host->GetPage() != &frame_host->GetPage() ||
      subframe_host->GetParent() != frame_host) {
    return std::nullopt;
  }
  auto* manager =
      indigo::IndigoImageReplacementManager::GetForPage(frame_host->GetPage());
  if (!manager) {
    return std::nullopt;
  }
  auto* replacement = manager->GetImageReplacementForFrame(*subframe_host);
  if (!replacement || replacement->GetReplacementImageURL().is_empty()) {
    return std::nullopt;
  }
  return IndigoReplacementInfo{manager, subframe_host,
                               replacement->GetReplacementImageURL()};
}

GURL RenderViewContextMenu::GetIndigoReplacementImageURL() const {
  std::optional<IndigoReplacementInfo> info = GetIndigoReplacementInfo();
  return info ? info->image_url : GURL();
}

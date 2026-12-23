// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/location_bar/location_bar_view.h"

#include <algorithm>
#include <memory>
#include <ranges>
#include <string_view>
#include <utility>

#include "base/auto_reset.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/field_trial_params.h"
#include "base/task/sequenced_task_runner.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/actor/ui/actor_ui_window_controller.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/autocomplete/autocomplete_classifier_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/command_updater.h"
#include "chrome/browser/page_info/merchant_trust_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/translate/chrome_translate_client.h"
#include "chrome/browser/translate/translate_service.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/content_settings/content_setting_bubble_model.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/lens/lens_overlay_entry_point_controller.h"
#include "chrome/browser/ui/omnibox/ai_mode_page_action_controller.h"
#include "chrome/browser/ui/omnibox/chrome_omnibox_client.h"
#include "chrome/browser/ui/omnibox/clipboard_utils.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_view.h"
#include "chrome/browser/ui/omnibox/omnibox_tab_helper.h"
#include "chrome/browser/ui/page_action/page_action_controller.h"
#include "chrome/browser/ui/page_action/page_action_icon_type.h"
#include "chrome/browser/ui/page_action/page_action_properties_provider.h"
#include "chrome/browser/ui/passwords/manage_passwords_ui_controller.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_utils.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/bubble_anchor_util_views.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/browser/ui/views/chrome_typography.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/location_bar/content_setting_image_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_layout.h"
#include "chrome/browser/ui/views/location_bar/location_icon_state_helper.h"
#include "chrome/browser/ui/views/location_bar/location_icon_view.h"
#include "chrome/browser/ui/views/location_bar/omnibox_popup_file_selector.h"
#include "chrome/browser/ui/views/location_bar/selected_keyword_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_context_menu.h"
#include "chrome/browser/ui/views/omnibox/omnibox_latency_tracker.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_aim_presenter.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_closer.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_full_presenter.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_host.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_location_bar_host.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_base.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_view_full_webui.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_view_views.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_view_webui.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_base_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_view_views.h"
#include "chrome/browser/ui/views/page_action/page_action_container_view.h"
#include "chrome/browser/ui/views/page_action/page_action_view_params.h"
#include "chrome/browser/ui/views/page_info/page_info_bubble_specification.h"
#include "chrome/browser/ui/views/page_info/page_info_bubble_view.h"
#include "chrome/browser/ui/views/permissions/chip/permission_chip_view.h"
#include "chrome/browser/ui/views/permissions/chip/permission_dashboard_view.h"
#include "chrome/browser/ui/views/tab_contents/chrome_web_contents_view_focus_helper.h"
#include "chrome/browser/ui/views/toolbar/pinned_toolbar_actions_container.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/user_education/browser_help_bubble.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/webui/cr_components/composebox/composebox_handler.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/web_applications/link_capturing_features.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "components/commerce/core/commerce_feature_list.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/contextual_search/input_state_model.h"
#include "components/favicon/content/content_favicon_driver.h"
#include "components/lens/lens_features.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/browser/location_bar_model.h"
#include "components/omnibox/browser/omnibox_client.h"
#include "components/omnibox/browser/omnibox_field_trial.h"
#include "components/omnibox/browser/omnibox_prefs.h"
#include "components/omnibox/browser/omnibox_text_util.h"
#include "components/omnibox/browser/page_classification_functions.h"
#include "components/omnibox/browser/vector_icons.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/input_state.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/permissions/permission_request_manager.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url_service.h"
#include "components/security_state/core/security_state.h"
#include "components/startup_metric_utils/common/startup_metric_utils.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "services/device/public/cpp/device_features.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/actions/actions.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/ime/input_method.h"
#include "ui/base/ime/virtual_keyboard_controller.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/menu_source_type.mojom-forward.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/paint_recorder.h"
#include "ui/events/event.h"
#include "ui/gfx/animation/slide_animation.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/gfx/text_utils.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/button_drag_utils.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/image_button_factory.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/label.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/property_effects.h"
#include "ui/views/style/typography.h"
#include "ui/views/style/typography_provider.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

namespace {

int IncrementalMinimumWidth(const views::View* view) {
  return (view && view->GetVisible()) ? view->GetMinimumSize().width() : 0;
}

// The padding between the content setting icons and other trailing decorations.
constexpr int kContentSettingIntraItemPadding = 8;

// Capsule dimensions and padding for the elevated page action toolbar.
constexpr int kPageActionCapsuleEdgePadding = 2;
constexpr int kPageActionCapsuleVerticalPadding = 2;

// Default margins for standard page actions when capsule is inactive.
constexpr int kPageActionDefaultChipEdgePadding = 5;
constexpr int kPageActionDefaultIconEdgePadding = 4;

// Returns whether a location bar hosted by `browser` can show WebUI Omnibox
// popups.
bool CanHostWebUIOmnibox(BrowserWindowInterface* browser, bool is_popup_mode) {
  if (is_popup_mode) {
    return false;
  }
  if (!browser) {
    return true;
  }
  return !web_app::AppBrowserController::IsWebApp(browser) &&
         browser->GetType() != BrowserWindowInterface::Type::TYPE_DEVTOOLS;
}
}  // namespace

using content::WebContents;
using metrics::OmniboxEventProto;
using views::View;

// LocationBarView -----------------------------------------------------------

LocationBarView::LocationBarView(BrowserWindowInterface* browser,
                                 Profile* profile,
                                 CommandUpdater* command_updater,
                                 Delegate* delegate,
                                 bool is_popup_mode)
    : LocationBar(command_updater),
      AnimationDelegateViews(this),
      browser_(browser),
      profile_(profile),
      delegate_(delegate),
      is_popup_mode_(is_popup_mode),
      is_full_webui_omnibox_(
          CanHostWebUIOmnibox(browser, is_popup_mode) &&
          omnibox::internal::IsWebUIOmniboxFullPopupEnabled()) {
  if (browser_) {
    pref_registrar_ = std::make_unique<PrefChangeRegistrar>();
    pref_registrar_->Init(browser_->GetProfile()->GetPrefs());
    pref_registrar_->Add(omnibox::kShowAiModeOmniboxButton,
                         base::BindRepeating(&LocationBarView::OnChanged,
                                             base::Unretained(this)));
  }

  run_omnibox_context_menu_callback_ =
      base::BindRepeating([](OmniboxContextMenu* menu, gfx::Point point) {
        menu->RunMenuAt(point, ui::mojom::MenuSourceType::kMouse);
      });
  set_suppress_default_focus_handling();
  if (!is_popup_mode_) {
    views::FocusRing::Install(this);
    views::FocusRing::Get(this)->SetHasFocusPredicate(
        base::BindRepeating([](const View* view) {
          const auto* v = views::AsViewClass<LocationBarView>(view);
          CHECK(v);

          // The predicate might be called before LocationBarView is fully
          // initialized (e.g. during view hierarchy construction or focus ring
          // installation). GetOmniboxController() or its edit_model() might be
          // null at this stage.
          if (!v->is_initialized_) {
            return false;
          }

          // Show focus ring when the Omnibox is visibly focused and either the
          // popup is closed or it's the full WebUI popup, which keeps the
          // focused look (see `ShouldUsePopupOpenAppearance()`). Under the full
          // popup, the native ring only fills in until the popup's web content
          // completes its first paint, since the popup is see-through until
          // then. From then on the popup shows focus itself.
          const bool full_popup_completed_first_paint =
              v->is_full_webui_omnibox_ &&
              v->GetOmniboxController()->popup_state_manager()->popup_state() ==
                  OmniboxPopupState::kFull &&
              v->omnibox_popup_view_ && v->omnibox_popup_view_->popup_host() &&
              v->omnibox_popup_view_->popup_host()
                  ->CompletedFirstVisuallyNonEmptyPaint();
          return v->GetOmniboxController()->edit_model()->is_caret_visible() &&
                 !v->ShouldUsePopupOpenAppearance() &&
                 !full_popup_completed_first_paint;
        }));
    views::FocusRing::Get(this)->SetOutsetFocusRingDisabled(true);
    views::InstallPillHighlightPathGenerator(this);

#if BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)
    if (features::IsOsLevelGeolocationPermissionSupportEnabled()) {
      geolocation_permission_observation_.Observe(
          device::GeolocationSystemPermissionManager::GetInstance());
    }
#endif  // BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)
  }
  GetViewAccessibility().SetRole(ax::mojom::Role::kGroup);
  SetProperty(views::kElementIdentifierKey, kLocationBarElementId);
}

LocationBarView::~LocationBarView() {
  // Remove selected keyword view since it has a raw_ptr to the omnibox
  // controller.
  auto selected_keyword_view = RemoveChildViewT(selected_keyword_view_.get());
  selected_keyword_view_ = nullptr;
  selected_keyword_view.reset();

  // Destroy the popup view first, since it holds a raw_ptr to the omnibox
  // view. Then explicitly delete the omnibox view to ensure it (a child view)
  // is destroyed before the omnibox controller (a member variable), since it
  // holds a raw_ptr to the omnibox controller.
  popup_state_changed_subscription_ = base::CallbackListSubscription();
  omnibox_popup_presenter_ = nullptr;
  omnibox_popup_view_.reset();
  RemoveChildViewT(omnibox_view_.ExtractAsDangling());
}

void LocationBarView::Init() {
  TRACE_EVENT0("omnibox", "LocationBarView::Init");
  static bool has_logged_startup_to_init = false;
  if (!has_logged_startup_to_init) {
    has_logged_startup_to_init = true;
    const base::TimeTicks process_start =
        startup_metric_utils::GetCommon().MainEntryPointTicks();
    if (!process_start.is_null()) {
      TRACE_EVENT_INSTANT1(
          "omnibox", "LocationBarView::StartupToInit", TRACE_EVENT_SCOPE_GLOBAL,
          "startup_to_init_ms",
          (base::TimeTicks::Now() - process_start).InMillisecondsF());
    }
  }
  // We need to be in a Widget, otherwise GetNativeTheme() may change and we're
  // not prepared for that.
  DCHECK(GetWidget());

  // Note that children with layers are *not* clipped, because focus rings have
  // to draw outside the parent's bounds.
  SetPaintToLayer();
  layer()->SetFillsBoundsOpaquely(false);

  permission_dashboard_view_ =
      AddChildViewAt(std::make_unique<PermissionDashboardView>(), 0);

  permission_dashboard_controller_ =
      std::make_unique<PermissionDashboardController>(
          this, this, permission_dashboard_view_);

  const auto& typography_provider = views::TypographyProvider::Get();
  const gfx::FontList& font_list = typography_provider.GetFont(
      CONTEXT_OMNIBOX_PRIMARY, views::style::STYLE_PRIMARY);

  const gfx::FontList& omnibox_chip_font_list = typography_provider.GetFont(
      CONTEXT_OMNIBOX_PRIMARY, views::style::STYLE_BODY_4_EMPHASIS);
  const gfx::FontList& page_action_font_list = typography_provider.GetFont(
      CONTEXT_OMNIBOX_PRIMARY, views::style::STYLE_BODY_3_EMPHASIS);

  auto location_icon_view =
      std::make_unique<LocationIconView>(omnibox_chip_font_list, this, this);
  location_icon_view->set_drag_controller(this);
  location_icon_view_ = AddChildView(std::move(location_icon_view));

  // Initialize the Omnibox view. browser_ can be nullptr on ChromeOS in the
  // case of simple_web_view_dialog. Or it can be nulltpr on ChromeOS and on
  // other desktop platforms in the case of presentation_receiver_window_view.
  // See crbug.com/379534750. In other cases, browser_ can be nullptr but is
  // limited to test environment.

  // Create the controller and the view and wire them together.
  omnibox_controller_ =
      std::make_unique<OmniboxController>(std::make_unique<ChromeOmniboxClient>(
          /*location_bar=*/this, browser_, profile_));
  auto omnibox_view = std::make_unique<OmniboxViewViews>(
      is_popup_mode_, omnibox_controller_.get(),
      /*location_bar_view=*/this, font_list);

  omnibox_view_ = AddChildView(std::move(omnibox_view));
  omnibox_view_->Init();

  if (CanHostWebUIOmnibox(browser_, is_popup_mode_)) {
    if (omnibox::IsAimPopupFeatureEnabled() &&
        !CreateOmniboxPopupAimPresenterIfEligible() && profile_) {
      // Eligibility often arrives after window creation (e.g. first run, or
      // sign-in), so keep listening rather than deciding once.
      if (auto* service =
              AimEligibilityServiceFactory::GetForProfile(profile_)) {
        aim_eligibility_subscription_ =
            service->RegisterEligibilityChangedCallback(
                base::BindRepeating(&LocationBarView::OnAimEligibilityChanged,
                                    base::Unretained(this)));
      }
    }

    const bool web_ui_popup_dropdown_only =
        omnibox::IsWebUIOmniboxPopupEnabled() && !is_full_webui_omnibox_;

    if (web_ui_popup_dropdown_only &&
        !base::FeatureList::IsEnabled(omnibox::kWebUIOmniboxPopupDebug)) {
      auto presenter = std::make_unique<OmniboxPopupPresenter>(
          /*location_bar=*/this, /*presenter_delegate=*/*this,
          omnibox_controller_.get());
      omnibox_popup_presenter_ = presenter.get();
      auto popup_view = std::make_unique<OmniboxPopupViewWebUI>(
          /*omnibox_view=*/omnibox_view_,
          /*controller=*/omnibox_controller_.get(), /*location_bar=*/this,
          std::move(presenter));
      omnibox_popup_view_ = std::move(popup_view);
    } else if (is_full_webui_omnibox_) {
      std::unique_ptr<OmniboxPopupHost> popup_host;
      if (omnibox::ShouldHostUnboundedOmniboxInLocationBar()) {
        popup_host = OmniboxPopupLocationBarHost::Create(
            /*host_view=*/this, /*location_bar=*/this,
            omnibox_controller_.get());
      } else {
        auto presenter = std::make_unique<OmniboxPopupFullPresenter>(
            /*location_bar=*/this, /*presenter_delegate=*/*this,
            omnibox_controller_.get());
        omnibox_popup_presenter_ = presenter.get();
        popup_host = std::move(presenter);
      }
      auto popup_view = std::make_unique<OmniboxPopupViewFullWebUI>(
          /*omnibox_view=*/omnibox_view_,
          /*controller=*/omnibox_controller_.get(), /*location_bar=*/this,
          std::move(popup_host),
          base::BindRepeating(&LocationBarView::OnFullWebUiOmniboxReady,
                              weak_factory_.GetWeakPtr()));
      omnibox_popup_view_ = std::move(popup_view);
    }

    if (is_full_webui_omnibox_) {
      // NOTE: In classic mode, `OmniboxViewViews` provides the accessible name.
      GetViewAccessibility().SetName(
          l10n_util::GetStringUTF16(IDS_ACCNAME_LOCATION));

      // `browser_` may not have a window yet, so find its `BrowserView` through
      // this view's widget.
      if (auto* browser_view = BrowserView::GetBrowserViewForNativeWindow(
              GetWidget()->GetNativeWindow())) {
        tab_dragging_status_subscription_ =
            browser_view->browser_widget()->RegisterTabDraggingStatusChanged(
                base::BindRepeating(
                    &LocationBarView::OnTabDraggingStatusChanged,
                    base::Unretained(this)));
      }
    }
  }

  // Default to the legacy popup view for web apps, devtools, and popup windows.
  // When the legacy `OmniboxPopupViewViews` is deprecated we will need to
  // ensure that a null `omnibox_popup_view_` doesn't cause any issues (or aim
  // for a cleaner solution).
  if (!omnibox_popup_view_) {
    omnibox_popup_view_ = std::make_unique<OmniboxPopupViewViews>(
        /*omnibox_view=*/omnibox_view_, omnibox_controller_.get(),
        /*location_bar_view=*/this);
  }

  if (omnibox::IsAimPopupFeatureEnabled()) {
    omnibox_popup_file_selector_ = std::make_unique<OmniboxPopupFileSelector>(
        GetWidget()->GetNativeWindow());
  }

  // Subscribe to popup state changes to coordinate popup visibility across
  // classic and AIM popups.
  popup_state_changed_subscription_ =
      omnibox_controller_->popup_state_manager()->AddPopupStateChangedCallback(
          base::BindRepeating(&LocationBarView::OnPopupStateChanged,
                              base::Unretained(this)));
#if DCHECK_IS_ON()
  omnibox_controller_->SetPopupStateValidationCallback(base::BindRepeating(
      &LocationBarView::ValidatePopupState, base::Unretained(this)));
#endif  // DCHECK_IS_ON()

  // LocationBarView directs mouse button events from
  // |omnibox_additional_text_view_| to |omnibox_view_| so that e.g., clicking
  // the former will focus the latter. In order to receive |ShowContextMenu()|
  // requests, LocationBarView must have a context menu controller.
  set_context_menu_controller(omnibox_view_->context_menu_controller());

  RefreshBackground();

  // Initialize the IME autocomplete labels which are visible only when IME is
  // turned on.  Use the same font with the omnibox and highlighted background.
  const auto* const color_provider = GetColorProvider();
  auto CreateImeAutocompletionLabel =
      [&](gfx::HorizontalAlignment horizontal_alignment) {
        auto label = std::make_unique<views::Label>(
            std::u16string(), views::Label::CustomFont{font_list});
        label->SetHorizontalAlignment(horizontal_alignment);
        label->SetElideBehavior(gfx::NO_ELIDE);
        label->SetAutoColorReadabilityEnabled(false);
        label->SetBackground(views::CreateSolidBackground(
            color_provider->GetColor(kColorLocationBarBackground)));
        label->SetEnabledColor(color_provider->GetColor(kColorOmniboxText));
        label->SetVisible(false);
        return label;
      };

  ime_inline_autocomplete_view_ =
      AddChildView(CreateImeAutocompletionLabel(gfx::ALIGN_LEFT));

  // Initiate the Omnibox additional-text label.
  auto omnibox_additional_text_view = std::make_unique<views::Label>(
      std::u16string(), CONTEXT_OMNIBOX_PRIMARY, views::style::STYLE_PRIMARY);
  omnibox_additional_text_view->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  omnibox_additional_text_view->SetVisible(false);
  omnibox_additional_text_view_ =
      AddChildView(std::move(omnibox_additional_text_view));
  omnibox_additional_text_view_->SetEnabledColor(kColorOmniboxResultsUrl);

  selected_keyword_view_ = AddChildView(std::make_unique<SelectedKeywordView>(
      this, profile_, omnibox_controller_.get(), font_list));

  std::vector<std::unique_ptr<ContentSettingImageModel>> models =
      ContentSettingImageModel::GenerateContentSettingImageModels();
  for (auto& model : models) {
    auto image_view = std::make_unique<ContentSettingImageView>(
        std::move(model), this, this, browser_, page_action_font_list);
    image_view->SetIconColor(kColorOmniboxActionIcon);
    image_view->SetVisible(false);
    content_setting_views_.push_back(AddChildView(std::move(image_view)));
  }

  std::vector<actions::ActionItem*> page_action_items = {};
  if (browser_) {
    page_action_items = page_actions::GetActivePageActionItems(*browser_);
  }

  static constexpr int kBetweenIconSpacing = 8;
  const page_actions::PageActionViewParams page_action_params{
      .icon_size =
          GetLayoutConstant(LayoutConstant::kLocationBarTrailingIconSize),
      .icon_insets = GetLayoutInsets(LOCATION_BAR_PAGE_ACTION_ICON_PADDING),
      .between_icon_spacing = kBetweenIconSpacing,
      .icon_label_bubble_delegate = this,
      .font_list = page_action_font_list,
      .hide_icon_on_space_constraint = false};
  page_action_container_ =
      AddChildView(std::make_unique<page_actions::PageActionContainerView>(
          page_action_items, page_actions::PageActionPropertiesProvider(),
          page_action_params));
  if (base::FeatureList::IsEnabled(
          omnibox::kComposeboxPersistentAimButtonOmnibox)) {
    if (auto* ai_mode_page_action_view =
            page_action_container_->EnsurePageActionView(kActionAiMode)) {
      ai_mode_page_action_view->SetFontList(omnibox_chip_font_list);
    }
  }

  auto clear_all_button = views::CreateVectorImageButton(base::BindRepeating(
      static_cast<void (OmniboxView::*)(const std::u16string&)>(
          &OmniboxView::SetUserText),
      base::Unretained(omnibox_view_), std::u16string()));
  clear_all_button->SetTooltipText(
      l10n_util::GetStringUTF16(IDS_OMNIBOX_CLEAR_ALL));
  clear_all_button_ = AddChildView(std::move(clear_all_button));
  RefreshClearAllButtonIcon();

  auto ai_mode_hint_label = std::make_unique<views::Label>(
      std::u16string(), CONTEXT_OMNIBOX_PRIMARY, views::style::STYLE_PRIMARY);
  ai_mode_hint_label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  ai_mode_hint_label->SetVisible(false);
  ai_mode_hint_label_ = AddChildView(std::move(ai_mode_hint_label));

  // Initialize the location entry. We do this to avoid a black flash which is
  // visible when the location entry has just been initialized.
  Update(nullptr);

  hover_animation_.SetSlideDuration(base::Milliseconds(200));

  is_initialized_ = true;
}

bool LocationBarView::IsInitialized() const {
  return is_initialized_;
}

int LocationBarView::GetBorderRadius() const {
  return ComputeBorderRadius(size());
}

// static
int LocationBarView::ComputeBorderRadius(gfx::Size size) {
  return ChromeLayoutProvider::Get()->GetCornerRadiusMetric(
      views::Emphasis::kMaximum, size);
}

// static
std::unique_ptr<views::Background> LocationBarView::CreateRoundRectBackground(
    SkColor background_color,
    SkColor stroke_color,
    gfx::Size size,
    SkBlendMode blend_mode,
    bool antialias,
    bool should_border_scale) {
  const int radius = ComputeBorderRadius(size);
  auto painter =
      stroke_color == SK_ColorTRANSPARENT
          ? views::Painter::CreateSolidRoundRectPainter(
                background_color, radius, gfx::Insets(), blend_mode, antialias)
          : views::Painter::CreateRoundRectWith1PxBorderPainter(
                background_color, stroke_color, radius, blend_mode, antialias,
                should_border_scale);
  std::unique_ptr<views::Background> background =
      CreateBackgroundFromPainter(std::move(painter));
  return background;
}

gfx::Point LocationBarView::GetOmniboxViewOrigin() const {
  gfx::Point origin(omnibox_view_->origin());
  origin.set_x(GetMirroredXInView(origin.x()));
  views::View::ConvertPointToScreen(this, &origin);
  return origin;
}

void LocationBarView::SetImeInlineAutocompletion(std::u16string_view text) {
  SetOmniboxAdjacentText(ime_inline_autocomplete_view_, text);
}

std::u16string_view LocationBarView::GetImeInlineAutocompletion() const {
  return ime_inline_autocomplete_view_->GetText();
}

void LocationBarView::SetOmniboxAdditionalText(std::u16string_view text) {
  DCHECK(OmniboxFieldTrial::IsRichAutocompletionEnabled() || text.empty());
  std::u16string adjusted_text = omnibox::FormatAdditionalText(text);
  SetOmniboxAdjacentText(omnibox_additional_text_view_,
                         std::move(adjusted_text));
}

std::u16string_view LocationBarView::GetOmniboxAdditionalText() const {
  return omnibox_additional_text_view_->GetText();
}

void LocationBarView::SetOmniboxAdjacentText(views::Label* label,
                                             std::u16string_view text) {
  if (text == label->GetText()) {
    return;
  }
  label->SetText(text);
  label->SetVisible(!text.empty());
  OnPropertyChanged(&label, views::PropertyEffects::kLayout);
}

void LocationBarView::SelectAll() {
  omnibox_view_->SelectAll(true);
}

void LocationBarView::FocusLocation(bool is_user_initiated,
                                    bool clear_focus_if_failed) {
  if (is_full_webui_omnibox_) {
    if (IsFullWebUiOmniboxReady()) {
      // In Full WebUI mode, `LocationBarView` is the focusable Views proxy for
      // the WebUI omnibox and `omnibox_view_` has `FocusBehavior::NEVER`.
      // Route Views focus to `LocationBarView` so that subsequent layout
      // passes don't trigger `FocusManager::AdvanceFocusIfNecessary()`, and
      // forward to WebUI with the caller's intent.
      if (auto* focus_manager = GetFocusManager()) {
        // `SetFocusedView(this)` may synchronously invoke
        // `LocationBarView::OnFocus()`. Suppress its default WebUI focus
        // forwarding so `ForwardFocusToWebUI()` below only runs once with the
        // caller's intent.
        base::AutoReset<bool> moving_focus(&moving_focus_to_webui_, true);
        focus_manager->SetFocusedView(this);
      }
      ForwardFocusToWebUI(/*query_zps=*/is_user_initiated,
                          /*select_all=*/is_user_initiated,
                          /*show_full_url=*/is_user_initiated);
      return;
    }
  }
  omnibox_view_->SetFocus(is_user_initiated);
  if (clear_focus_if_failed && !omnibox_view_->HasFocus() &&
      !is_full_webui_omnibox_) {
    // If none of location bar got focus, then clear focus.
    views::FocusManager* focus_manager = GetFocusManager();
    DCHECK(focus_manager);
    focus_manager->ClearFocus();
  }
}

void LocationBarView::Revert() {
  omnibox_view_->RevertAll();
  // `Revert()` is only reached from explicit browser commands that end the
  // omnibox edit session (e.g. reload), so always dismiss the Full WebUI
  // popup. Deliberately not gated on `in_popup_state_transition_`: that flag
  // debounces popup show/hide races for 100ms, and honoring it here would
  // strand the popup on screen whenever the command lands right after the
  // popup opened.
  if (is_full_webui_omnibox_) {
    GetOmniboxController()->popup_state_manager()->SetPopupState(
        OmniboxPopupState::kNone);
  }
}

OmniboxView* LocationBarView::GetOmniboxView() {
  return omnibox_view_;
}

OmniboxPopupView* LocationBarView::GetOmniboxPopupView() {
  return omnibox_popup_view_.get();
}

OmniboxPopupPresenterDelegate* LocationBarView::GetPresenterDelegate() {
  return this;
}

OmniboxPopupPresenterBase*
LocationBarView::GetOmniboxPopupPresenterForTesting() {
  return omnibox_popup_presenter_;
}

OmniboxController* LocationBarView::GetOmniboxController() {
  return omnibox_controller_.get();
}

const OmniboxController* LocationBarView::GetOmniboxController() const {
  return omnibox_controller_.get();
}

void LocationBarView::AddedToWidget() {
  if (browser_ && GetFocusManager()) {
    CHECK(!focus_manager_);
    focus_manager_ = GetFocusManager();
    focus_manager_->AddFocusChangeListener(this);
  }
}

void LocationBarView::RemovedFromWidget() {
  // No-op unless registered (see above).
  if (focus_manager_) {
    focus_manager_->RemoveFocusChangeListener(this);
    focus_manager_ = nullptr;
  }
}

void LocationBarView::OnDidChangeFocus(views::View* before, views::View* now) {
  if (Contains(before) != Contains(now)) {
    NotifyFocusChanged();
  }

  // TODO(crbug.com/376283383): Remove things below once Lens Overlay is
  // migrated to the new page actions design.
  if (!lens::features::IsOmniboxEntryPointEnabled()) {
    return;
  }

  // This is very blunt. There's a page action (LensOverlayPageActionView) whose
  // visibility state depends on whether focus is within the location bar or
  // not. Maybe that dependency should be better understood rather than "refresh
  // all page actions if focus changes". For now for expediency we update the
  // page actions when focus changes under the assumption that this in practice
  // isn't likely to be janky (or we already have a problem here).
  //
  // TODO(pbos): We should move focus listening to the LensOverlayPageActionView
  // instead and have that invoke LocationBarView::RefreshPageActionIconViews
  // instead. That would make sure that its dependency on FocusManager is
  // explicit and also make sure that the corresponding focus-listening code
  // would get cleaned up if no page action needs it. It would also be great if
  // views supported declaring interest in whether focus is inside / outside a
  // View hierarchy rather than monitoring any focus changes.
  //
  // We post a task instead of synchronously updating the page actions due to a
  // bug where navigation triggers dialog closure which triggers a focus change
  // which calls here. If we directly call UpdateAll() here then
  // CookieControlsIconView will try to prompt a RenderFrameHost::IsSandboxed()
  // but the RenderFrameHost hasn't yet been updated to be queryable for
  // IsSandboxed() during this stack so we crash. By posting a task we make sure
  // the RenderFrameHost is not in the middle of updating its own state.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&LocationBarView::RefreshPageActionIconViews,
                                weak_factory_.GetWeakPtr()));
}

bool LocationBarView::HasFocus() const {
  return omnibox_view_ && GetOmniboxController()->edit_model()->has_focus();
}

gfx::Size LocationBarView::GetMinimumSize() const {
  const int height = GetLayoutConstant(LayoutConstant::kLocationBarHeight);
  if (!IsInitialized()) {
    return gfx::Size(0, height);
  }

  const int inset_width = GetInsets().width();
  const int padding =
      GetLayoutConstant(LayoutConstant::kLocationBarElementPadding);
  const int leading_width = GetMinimumLeadingWidth();
  const int omnibox_width = omnibox_view_->GetMinimumSize().width();
  const int trailing_width = GetMinimumTrailingWidth();

  // The minimum width of the location bar is defined to be the greater of the
  // minimum width of the location text field and the space required for the
  // other child views. This ensures that the location bar can shrink
  // significantly when the browser window is small and the toolbar is crowded
  // but also keeps the minimum size relatively stable when the number and size
  // of location bar child views changes (i.e. when there are multiple status
  // indicators and a large security chip vs. just the location text).
  int alt_width = leading_width + padding + trailing_width;
  int width = inset_width + std::max(omnibox_width, alt_width);

  return gfx::Size(width, height);
}

gfx::Size LocationBarView::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  const int height = GetLayoutConstant(LayoutConstant::kLocationBarHeight);
  if (!IsInitialized()) {
    return gfx::Size(0, height);
  }

  const int min_width = GetMinimumSize().width();
  const int inset_width = GetInsets().width();
  const int padding =
      GetLayoutConstant(LayoutConstant::kLocationBarElementPadding);
  const int leading_width = GetMinimumLeadingWidth();
  const int omnibox_min_width = omnibox_view_->GetMinimumSize().width();
  const int trailing_width = GetMinimumTrailingWidth();

  // The preferred width is the greater of the sum of the min widths of all
  // child components or the min width with double the space for the omnibox.
  int preferred_width = inset_width + omnibox_min_width;
  if (leading_width > 0) {
    preferred_width += leading_width + padding;
  }
  if (trailing_width > 0) {
    preferred_width += trailing_width + padding;
  }
  preferred_width = std::max(preferred_width, min_width + omnibox_min_width);

  return gfx::Size(preferred_width, height);
}

void LocationBarView::Layout(PassKey) {
  if (!IsInitialized()) {
    return;
  }

  selected_keyword_view_->SetVisible(false);

  // The padding between the left edges of the location bar and the LHS icon,
  // e.g. the page info icon, the google G icon, the selected suggestion icon.
  int icon_left = GetLayoutConstant(
      LayoutConstant::kLocationBarLeadingDecorationEdgePadding);
  // The padding between the LHS icon and the text.
  int text_left = GetLayoutConstant(
      LayoutConstant::kLocationBarLeadingDecorationInnerPadding);

  // Apply indentation to align the omnibox input icon and the text with those
  // of the suggestions in the popup. However, there are two exceptions where
  // aligning the omnibox icon and text with the suggestions is not possible:
  //  - If the location icon view displays text, e.g., SSL certificate error on
  //    https://expired.badssl.com.
  //  - If a selected keyword label is visible, e.g., "Search History".
  // Indent the icon and the text when all of the following conditions are met:
  //  - The popup is open, and it isn't the full WebUI popup.
  //  - The location icon view does *not* display a label.
  //  - The selected keyword view is *not* visible.
  const bool should_indent = ShouldUsePopupOpenAppearance() &&
                             !location_icon_view_->ShouldShowLabel() &&
                             !ShouldShowKeywordBubble();
  if (should_indent) {
    icon_left += GetLayoutConstant(LayoutConstant::kLocationBarInputIconIndent);
    text_left += GetLayoutConstant(LayoutConstant::kLocationBarInputTextIndent);
  } else if (ShouldShowKeywordBubble()) {
    // Otherwise, if in keyword mode, adjust indentation to align the icon and
    // the text with the suggestion icons & texts.
    icon_left +=
        GetLayoutConstant(LayoutConstant::kLocationBarKeywordInputIconIndent);
    text_left +=
        GetLayoutConstant(LayoutConstant::kLocationBarKeywordInputTextIndent);
  }

  LocationBarLayout leading_decorations(LocationBarLayout::Position::kLeftEdge,
                                        text_left);
  LocationBarLayout trailing_decorations(
      LocationBarLayout::Position::kRightEdge,
      GetLayoutConstant(
          LayoutConstant::kLocationBarTrailingDecorationInnerPadding));

  const std::u16string keyword(GetOmniboxController()->edit_model()->keyword());
  // In some cases (e.g. fullscreen mode) we may have 0 height.  We still want
  // to position our child views in this case, because other things may be
  // positioned relative to them (e.g. the "bookmark added" bubble if the user
  // hits ctrl-d).
  const int vertical_padding = GetLayoutConstant(
      LayoutConstant::kLocationBarPageInfoIconVerticalPadding);
  const int trailing_decorations_edge_padding = GetLayoutConstant(
      LayoutConstant::kLocationBarTrailingDecorationEdgePadding);

  const int location_height = std::max(height() - (vertical_padding * 2), 0);
  // The largest fraction of the omnibox that can be taken by the EV or search
  // label/chip.
  const double kLeadingDecorationMaxFraction = 0.5;

  const bool show_overriding_permission_chip =
      permission_dashboard_view_->GetVisible() && !ShouldShowKeywordBubble();
  if (show_overriding_permission_chip) {
    leading_decorations.AddDecoration(vertical_padding, location_height, false,
                                      0, /*intra_item_padding=*/0, icon_left,
                                      permission_dashboard_view_);
  }

  if (ShouldShowKeywordBubble()) {
    location_icon_view_->SetVisible(false);
    leading_decorations.AddDecoration(
        vertical_padding, location_height, false, kLeadingDecorationMaxFraction,
        /*intra_item_padding=*/0, icon_left, selected_keyword_view_);
    selected_keyword_view_->SetKeyword(keyword);
  } else if (location_icon_view_->GetShowText() &&
             !ShouldChipOverrideLocationIcon()) {
    location_icon_view_->SetVisible(true);
    leading_decorations.AddDecoration(
        vertical_padding, location_height, false, kLeadingDecorationMaxFraction,
        /*intra_item_padding=*/0, icon_left, location_icon_view_);
  } else if (!ShouldChipOverrideLocationIcon()) {
    location_icon_view_->SetVisible(true);
    leading_decorations.AddDecoration(vertical_padding, location_height, false,
                                      0, /*intra_item_padding=*/0, icon_left,
                                      location_icon_view_);
  } else {
    location_icon_view_->SetVisible(false);
  }

  auto add_trailing_decoration = [&](View* view, int intra_item_padding,
                                     int edge_padding) {
    if (view->GetVisible()) {
      trailing_decorations.AddDecoration(
          vertical_padding, location_height, /*auto_collapse=*/false,
          /*max_fraction=*/0, intra_item_padding, edge_padding, view);
    }
  };

  if (features::IsPageActionsElevatedToolbarEnabled()) {
    if (page_action_container_ && page_action_container_->GetVisible()) {
      const bool is_capsule_active = page_action_container_->IsCapsuleActive();
      const int capsule_height =
          page_actions::PageActionContainerView::GetCapsuleHeight();
      const int edge_padding =
          is_capsule_active ? kPageActionCapsuleEdgePadding
                            : (page_action_container_->IsFirstVisibleViewChip()
                                   ? kPageActionDefaultChipEdgePadding
                                   : kPageActionDefaultIconEdgePadding);
      trailing_decorations.AddDecoration(
          is_capsule_active ? kPageActionCapsuleVerticalPadding
                            : vertical_padding,
          is_capsule_active ? capsule_height : location_height,
          /*auto_collapse=*/false, /*max_fraction=*/0,
          /*intra_item_padding=*/0, edge_padding, page_action_container_);
    }
  } else {
    // When the AIM page action is shown as the right-most page action in the
    // location bar, it should be positioned flush against the right edge of the
    // location bar.
    add_trailing_decoration(
        page_action_container_,
        /*intra_item_padding=*/0,
        /*edge_padding=*/
        GetPageActionInfo().is_aim_last_visible_page_action
            ? GetLayoutConstant(
                  LayoutConstant::kLocationBarTrailingDecorationAimEdgePadding)
            : trailing_decorations_edge_padding);
  }
  add_trailing_decoration(ai_mode_hint_label_, /*intra_item_padding=*/0,
                          /*edge_padding=*/trailing_decorations_edge_padding);
  for (ContentSettingImageView* view :
       std::views::reverse(content_setting_views_)) {
    int intra_item_padding = kContentSettingIntraItemPadding;
    add_trailing_decoration(view, intra_item_padding,
                            /*edge_padding=*/trailing_decorations_edge_padding);
  }

  add_trailing_decoration(clear_all_button_, /*intra_item_padding=*/0,
                          /*edge_padding=*/trailing_decorations_edge_padding);

  // Perform layout.
  int entry_width = width();

  // Use the unelided omnibox width as the `reserved_width` so preferred size
  // calculations of decorations are calculated to maximize this constraint.
  // TODO(crbug.com/350541615): This can be removed once current non-resizable
  // decorations are updated to support LocationBayLayout::auto_collapse.
  const int inset_width = GetInsets().width();
  const int padding =
      GetLayoutConstant(LayoutConstant::kLocationBarElementPadding);
  const int unelided_omnibox_width = omnibox_view_->GetUnelidedTextWidth();
  const int reserved_width = unelided_omnibox_width + inset_width + padding * 2;

  leading_decorations.LayoutPass1(&entry_width, reserved_width);
  trailing_decorations.LayoutPass1(&entry_width, reserved_width);
  leading_decorations.LayoutPass2(&entry_width);
  trailing_decorations.LayoutPass2(&entry_width);

  // Compute widths needed for location bar.
  int location_needed_width = omnibox_view_->GetUnelidedTextWidth();

  int available_width = entry_width - location_needed_width;
  // The bounds must be wide enough for all the decorations to fit, so if
  // |entry_width| is negative, enlarge by the necessary extra space.
  gfx::Rect location_bounds(0, vertical_padding,
                            std::max(width(), width() - entry_width),
                            location_height);
  leading_decorations.LayoutPass3(&location_bounds, &available_width);
  trailing_decorations.LayoutPass3(&location_bounds, &available_width);

  // |omnibox_view_| has an opaque background, so ensure it doesn't paint atop
  // the rounded ends.
  location_bounds.Intersect(GetLocalBoundsWithoutEndcaps());

  if (!ime_inline_autocomplete_view_->GetVisible() &&
      !omnibox_additional_text_view_->GetVisible()) {
    // Short circuit the below logic when the additional views aren't visible.
    // This is necessary as resizing the omnibox can throw off it's scroll,
    // i.e., which chars are visible when its text overflows its width.
    // TODO(manukh): The omnibox 1) sets its text, then 2) sets its scroll, and
    //  lastly 3) asks the location bar to update its layout. Step (3) may
    //  resize the omnibox; doing so after (2) can dirty the scroll. This
    //  workaround handles most cases by avoiding omnibox resizing when possible
    //  but it's not foolproof. E.g., accepting IME autocompletion will result
    //  in an incorrect scroll until the next update. Look into doing (3) before
    //  (2) to more robustly handle these edge cases.
    omnibox_view_->SetBoundsRect(location_bounds);

  } else {
    // A helper to allocate the remaining location bar width preferring calls in
    // the order they're made; e.g. if there's 100px remaining, and
    // `reserve_width()` is invoked with '70' and '70', the first caller will
    // receive 70px and the 2nd caller will receive 30px; subsequent callers
    // will receive 0px.
    int remaining_width = location_bounds.width();
    const auto reserve_width = [&](int desired_width) {
      int width = std::min(desired_width, remaining_width);
      remaining_width -= width;
      return width;
    };
    // A helper to request from `reserve_width()` the width needed for `label`.
    const auto reserve_label_width = [&](views::Label* label) {
      if (!label || !label->GetVisible()) {
        return 0;
      }
      int text_width =
          gfx::GetStringWidth(label->GetText(), label->font_list());
      return reserve_width(text_width + label->GetInsets().width());
    };

    // Distribute `remaining_width` among the 4 views.
    int omnibox_width = reserve_width(location_needed_width);
    int ime_inline_autocomplete_width =
        reserve_label_width(ime_inline_autocomplete_view_);
    int omnibox_additional_text_width =
        reserve_label_width(omnibox_additional_text_view_);

    // A helper to position `view` to the right of the previous positioned
    // `view`.
    int current_x = location_bounds.x();
    const auto position_view = [&](views::View* view, int width) {
      if (!view || !view->GetVisible()) {
        return;
      }
      view->SetBounds(current_x, location_bounds.y(), width,
                      location_bounds.height());
      current_x = view->bounds().right();
    };

    // Position the 3 views.
    position_view(omnibox_view_, omnibox_width);
    position_view(ime_inline_autocomplete_view_, ime_inline_autocomplete_width);
    position_view(omnibox_additional_text_view_, omnibox_additional_text_width);
  }

  LayoutSuperclass<View>(this);
}

void LocationBarView::OnThemeChanged() {
  views::View::OnThemeChanged();
  // ToolbarView::Init() adds |this| to the view hierarchy before initializing,
  // which will trigger an early theme change.
  if (!IsInitialized()) {
    return;
  }

  RefreshBackground();
  RefreshClearAllButtonIcon();
}

void LocationBarView::ChildPreferredSizeChanged(views::View* child) {
  InvalidateLayout();
  SchedulePaint();
}

bool LocationBarView::HasSecurityStateChanged() {
  return location_icon_view_->HasSecurityStateChanged();
}

bool LocationBarView::IsUserInputInProgress() const {
  return omnibox_controller_ &&
         omnibox_controller_->edit_model()->user_input_in_progress();
}

void LocationBarView::Update(WebContents* contents) {
  TRACE_EVENT("omnibox", "LocationBarView::Update");

  const bool skip_redundant_updates = base::FeatureList::IsEnabled(
      omnibox::kOmniboxSkipRedundantLocationBarUpdates);
  if (skip_redundant_updates && !is_initialized_ && browser_ && !contents &&
      !GetWebContents()) {
    OnChangedImpl(/*suppress_animations=*/true);
    return;
  }

  RefreshContentSettingViews();
  RefreshPageActionIconViews();
  if (!skip_redundant_updates) {
    location_icon_view_->Update(/*suppress_animations=*/contents,
                                ShouldUsePopupOpenAppearance());
  }

  {
    base::AutoReset<bool> in_update(&in_update_, skip_redundant_updates);
    if (contents) {
      omnibox_view_->OnTabChanged(contents);
      if (is_full_webui_omnibox_) {
        omnibox_popup_view_->OnTabChanged(contents);
      }
    } else {
      omnibox_view_->Update();
    }
  }

  // Ensures that the page action updates is performed after the omnibox update.
  // So we can determine whether page actions should be hidden or not.
  RefreshPageActionContainerViewAndIconsVisibility(
      /*should_hide_page_actions=*/ShouldHidePageActionIcons());

  OnChangedImpl(/*suppress_animations=*/skip_redundant_updates &&
                contents != nullptr);  // NOTE: Triggers layout.

  // A permission prompt may be suspended due to an invalid state (empty or
  // editing location bar). Restore the suspended prompt if possible.
  if (contents && !IsEditingOrEmpty()) {
    auto* permission_request_manager =
        permissions::PermissionRequestManager::FromWebContents(contents);
    if (permission_request_manager->CanRestorePrompt()) {
      permission_request_manager->RestorePrompt();
    }
  }
}

// TODO(b/504668582): Its possible that `omnibox_view_->ResetTabState(contents)`
//   isn't needed even if the `WebUIOmniboxFullPopupV2` flag is disabled, and
//   that we can call `OmniboxTabHelper::ClearOmniboxInputState(contents)` in
//   all cases.
void LocationBarView::ResetTabState(WebContents* contents) {
  if (is_full_webui_omnibox_) {
    OmniboxTabHelper::ClearOmniboxInputState(contents);
  } else {
    omnibox_view_->ResetTabState(contents);
  }
}

bool LocationBarView::ShouldCloseOmniboxPopup(ui::MouseEvent* event) {
  if (event->type() != ui::EventType::kMousePressed) {
    return false;
  }

  auto* const view = static_cast<views::View*>(event->target());
  CHECK(view);
  return !Contains(view);
}

ChipController* LocationBarView::GetChipController() {
  return permission_dashboard_controller_->request_chip_controller();
}

bool LocationBarView::IsPermissionPromptChipVisible() const {
  return permission_dashboard_controller_ &&
         permission_dashboard_controller_->IsPermissionPromptChipVisible();
}

PermissionDashboardController*
LocationBarView::GetPermissionDashboardController() {
  return permission_dashboard_controller_.get();
}

void LocationBarView::UpdateWithoutTabRestore() {
  Update(nullptr);
}

LocationBarModel* LocationBarView::GetLocationBarModel() {
  return delegate_->GetLocationBarModel();
}

WebContents* LocationBarView::GetWebContents() {
  return delegate_->GetWebContents();
}

std::optional<bubble_anchor_util::AnchorConfiguration>
LocationBarView::GetChipAnchor() {
  auto* chip = GetChipController()->chip();
  if (chip->GetVisible()) {
    return {{chip->GetAnchor(),
             PermissionChipView::kPermissionRequestChipElementId,
             views::BubbleBorder::TOP_LEFT}};
  }
  return std::nullopt;
}

ui::TrackedElement* LocationBarView::GetAnchorOrNull() {
  return views::ElementTrackerViews::GetInstance()->GetElementForView(this);
}

BrowserWindowInterface* LocationBarView::GetBrowser() {
  return browser();
}

Profile* LocationBarView::GetProfile() {
  return profile_;
}

bool LocationBarView::IsVisible() const {
  return GetVisible();
}

bool LocationBarView::IsDrawn() const {
  return View::IsDrawn();
}

bool LocationBarView::IsFullscreen() const {
  return GetWidget()->IsFullscreen();
}

void LocationBarView::InvalidateLayout() {
  View::InvalidateLayout();
}

gfx::Rect LocationBarView::Bounds() const {
  return bounds();
}

gfx::Rect LocationBarView::BoundsInScreen() const {
  return GetBoundsInScreen();
}

gfx::Size LocationBarView::MinimumSize() const {
  return GetMinimumSize();
}

gfx::Size LocationBarView::PreferredSize() const {
  return GetPreferredSize();
}

SkColor LocationBarView::GetIconLabelBubbleSurroundingForegroundColor() const {
  // If keyword mode is active, then override the "surrounding foreground color"
  // to ensure that the keyword mode separator has a distinct color. Otherwise,
  // fall back to the usual omnibox text color to ensure UI consistency.
  // In either case, all IconLabelBubbleViews situated within the location bar
  // will inherit the selected "surrounding foreground color".
  const auto color_id = ShouldShowKeywordBubble()
                            ? kColorOmniboxKeywordSeparator
                            : kColorOmniboxActionIcon;
  return GetColorProvider()->GetColor(color_id);
}

SkAlpha LocationBarView::GetIconLabelBubbleSeparatorAlpha() const {
  return 0xFF;
}

SkColor LocationBarView::GetIconLabelBubbleBackgroundColor() const {
  return GetColorProvider()->GetColor(kColorLocationBarBackground);
}

bool LocationBarView::ShouldHideContentSettingImage() {
  return ShouldHidePageActionIcons();
}

content::WebContents* LocationBarView::GetContentSettingWebContents() {
  // Non-Browser location bars (SimpleWebViewDialog, the presentation
  // receiver window) do not support the content-setting icons: their hosts
  // cannot show the icons' bubbles (GetContentSettingBubbleModelDelegate()
  // is not implemented for them), and the models assume tab-only helpers.
  // Returning null keeps the icon row inert, which matches
  // SimpleWebViewDialog's behavior where GetWebContents() is already null.
  return browser_ ? GetWebContents() : nullptr;
}

ContentSettingBubbleModelDelegate*
LocationBarView::GetContentSettingBubbleModelDelegate() {
  return delegate_->GetContentSettingBubbleModelDelegate();
}

#if BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)
void LocationBarView::OnSystemPermissionUpdated(
    device::LocationSystemPermissionStatus new_status) {
  UpdateContentSettingsIcons();
}

void LocationBarView::OnPermissionManagerShuttingDown() {
  geolocation_permission_observation_.Reset();
}
#endif  // BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)

views::Widget* LocationBarView::GetLocationBarWidget() {
  return GetWidget();
}

OmniboxPopupFileSelector* LocationBarView::GetOmniboxPopupFileSelector() const {
  return omnibox_popup_file_selector_.get();
}

OmniboxPopupAimPresenter* LocationBarView::GetOmniboxPopupAimPresenter() const {
  return omnibox_popup_aim_presenter_.get();
}

void LocationBarView::OnPopupFirstVisuallyNonEmptyPaint() {
  // The focus ring reads its predicate only when refreshed.
  if (auto* focus_ring = views::FocusRing::Get(this)) {
    focus_ring->Refresh();
  }
}

void LocationBarView::OnPopupWebUIContentsReleased() {
  if (!is_full_webui_omnibox_) {
    return;
  }
  // The full popup's page moved to another window or was dropped. As before
  // WebUI first became ready, `omnibox_view_` takes focus until this window
  // has a ready page again, which runs `OnFullWebUiOmniboxReady()`.
  if (auto* focus_manager = GetFocusManager();
      focus_manager && focus_manager->GetStoredFocusView() == this) {
    focus_manager->SetStoredFocusView(omnibox_view_.get());
  }
  UpdateFocusBehavior(is_toolbar_visible_);
  if (auto* focus_ring = views::FocusRing::Get(this)) {
    focus_ring->Refresh();
  }
}

views::View* LocationBarView::GetLocationBarFocusRestoreView() {
  if (IsFullWebUiOmniboxReady()) {
    return this;
  }
  return omnibox_view_.get();
}

bool LocationBarView::is_full_webui_omnibox() const {
  return is_full_webui_omnibox_;
}

// If omnibox is open, notify Omnibox presenter that a permission prompt is
// starting right before constructing the prompt view widget. This is the
// notification point that is before and closest to rendering the view, which
// ensures the omnibox knows as soon as possible and ignores focus-loss events
// during the whole time that the embedded permission prompt is showing.
void LocationBarView::SetPermissionPromptShowing(bool showing) {
  OmniboxPopupHost* popup_host = nullptr;
  // Get Omnibox popup host for AIM or normal omnibox, depending on which is
  // showing.
  if (auto* aim_presenter = GetOmniboxPopupAimPresenter();
      aim_presenter && aim_presenter->IsShown()) {
    popup_host = aim_presenter;
  } else if (auto* popup_view = GetOmniboxPopupView();
             popup_view && popup_view->popup_host() &&
             popup_view->popup_host()->IsShown()) {
    popup_host = popup_view->popup_host();
  }
  if (popup_host) {
    popup_host->SetPermissionPromptShowing(showing);
  }
}

void LocationBarView::OnTabDraggingStatusChanged(bool is_dragging) {
  // The Views omnibox is blurred and refocused by `TabDragController`, which
  // clears and restores this window's Views focus. That doesn't work for the
  // Full WebUI omnibox: its popup widget holds focus outside this window, and
  // the location bar host's content is hidden by the time focus is restored.
  // So blur and refocus it here.
  if (is_dragging) {
    tab_drag_focused_web_contents_ = nullptr;
    content::WebContents* web_contents = GetWebContents();
    if (!web_contents || !GetOmniboxController()->edit_model()->has_focus()) {
      return;
    }
    tab_drag_focused_web_contents_ = web_contents->GetWeakPtr();
    // Blur the omnibox, as `TabDragController::SaveFocus()` does for the Views
    // omnibox, so the dragged tab saves an unfocused omnibox and a new window
    // it's dropped into doesn't focus it. Blurring saves the selection to
    // restore if the tab comes back.
    if (auto* popup_view = GetOmniboxPopupView()) {
      popup_view->Blur();
    }
    return;
  }

  // Like `TabDragController::RestoreFocus()`, refocus the omnibox if the tab
  // ended up back in this window. A canceled drag resets the drag status before
  // reselecting the dragged tab, so check once that's done.
  if (base::WeakPtr<content::WebContents> web_contents =
          std::exchange(tab_drag_focused_web_contents_, nullptr)) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&LocationBarView::RestoreFocusAfterTabDrag,
                       weak_factory_.GetWeakPtr(), std::move(web_contents)));
  }
}

void LocationBarView::RestoreFocusAfterTabDrag(
    base::WeakPtr<content::WebContents> web_contents) {
  if (!web_contents || GetWebContents() != web_contents.get() ||
      !GetWidget() || GetWidget()->IsMinimized() ||
      GetOmniboxController()->edit_model()->has_focus()) {
    return;
  }
  // If the window is inactive, e.g. as the window the tab was dragged out into
  // closes, focusing this view only stores it in the `FocusManager`, and
  // `BrowserView` then restores the tab's stored focus on activation, which
  // would focus the page. Store this view as the tab's focus too when the
  // omnibox is hosted in the location bar. Check the top-level widget: in
  // macOS fullscreen, this view lives in a non-activatable overlay widget.
  // TODO(crbug.com/567944511): Consider this for the popup widget too, which
  // reactivation doesn't refocus on Aura yet either.
  if (omnibox::ShouldHostUnboundedOmniboxInLocationBar() &&
      !GetWidget()->GetTopLevelWidget()->IsActive()) {
    if (auto* focus_helper = ChromeWebContentsViewFocusHelper::FromWebContents(
            web_contents.get())) {
      focus_helper->SetStoredFocusView(this);
    }
  }
  if (auto* focus_manager = GetFocusManager()) {
    focus_manager->SetFocusedViewWithReason(
        this, views::FocusManager::FocusChangeReason::kFocusRestore);
  }
}

bool LocationBarView::ShouldUsePopupOpenAppearance() const {
  // The full popup covers the location bar, so the native look underneath
  // isn't visible while it's on screen, and any frame where it isn't on screen
  // shows a normal focused omnibox instead of a hollow one. The AIM popup
  // (`kAim`) keeps today's behavior.
  if (is_full_webui_omnibox_ &&
      GetOmniboxController()->popup_state_manager()->popup_state() ==
          OmniboxPopupState::kFull) {
    return false;
  }
  return GetOmniboxController()->IsPopupOpen();
}

bool LocationBarView::ShouldHidePageActionIcons() const {
  if (!omnibox_view_) {
    return false;
  }

  // When the user is typing in the omnibox, the page action icons are no longer
  // associated with the current omnibox text, so hide them.
  if (GetOmniboxController()->edit_model()->user_input_in_progress()) {
    return true;
  }

  // Also hide them if the popup is open for any other reason, e.g. ZeroSuggest,
  // except under the full WebUI popup, which keeps the focused look. The page
  // action icons are not relevant to the displayed suggestions.
  return ShouldUsePopupOpenAppearance();
}

// Returns information about visible page actions in the location bar.
LocationBarView::PageActionInfo LocationBarView::GetPageActionInfo() const {
  PageActionInfo info;

  bool aim_page_action_is_visible = false;
  for (views::View* view : page_action_container_->children()) {
    if (view->GetVisible()) {
      info.num_page_actions_shown++;
      page_actions::PageActionView* page_action_view =
          static_cast<page_actions::PageActionView*>(view);
      if (page_action_view->GetActionId() == kActionAiMode) {
        aim_page_action_is_visible = true;
      }
    }
  }

  if (aim_page_action_is_visible && info.num_page_actions_shown == 1) {
    info.is_aim_last_visible_page_action = true;
  }

  return info;
}

// static
bool LocationBarView::IsVirtualKeyboardVisible(views::Widget* widget) {
  if (auto* input_method = widget->GetInputMethod()) {
    auto* keyboard = input_method->GetVirtualKeyboardController();
    return keyboard && keyboard->IsKeyboardVisible();
  }
  return false;
}

// static
int LocationBarView::GetAvailableTextHeight() {
  return std::max(
      0, GetLayoutConstant(LayoutConstant::kLocationBarHeight) -
             2 * GetLayoutConstant(LayoutConstant::kLocationBarElementPadding));
}

// static
int LocationBarView::GetAvailableDecorationTextHeight() {
  const int bubble_padding =
      GetLayoutConstant(LayoutConstant::kLocationBarChildInteriorPadding) +
      GetLayoutConstant(LayoutConstant::kLocationBarBubbleFontVerticalPadding);
  return std::max(
      0, LocationBarView::GetAvailableTextHeight() - (bubble_padding * 2));
}

int LocationBarView::GetMinimumLeadingWidth() const {
  // If the keyword bubble is showing, the view can collapse completely.
  if (ShouldShowKeywordBubble()) {
    return 0;
  }

  if (location_icon_view_->GetShowText()) {
    return location_icon_view_->GetMinimumLabelTextWidth();
  }

  return GetLayoutConstant(LayoutConstant::kLocationBarElementPadding) +
         location_icon_view_->GetMinimumSize().width();
}

int LocationBarView::GetMinimumTrailingWidth() const {
  int trailing_width = IncrementalMinimumWidth(page_action_container_);

  for (ContentSettingImageView* content_setting_view : content_setting_views_) {
    trailing_width += IncrementalMinimumWidth(content_setting_view);
  }

  return trailing_width;
}

gfx::Rect LocationBarView::GetLocalBoundsWithoutEndcaps() const {
  const int border_radius = height() / 2;
  gfx::Rect bounds_without_endcaps(GetLocalBounds());
  bounds_without_endcaps.Inset(gfx::Insets::VH(0, border_radius));
  return bounds_without_endcaps;
}

void LocationBarView::RefreshBackground() {
  const double opacity = hover_animation_.GetCurrentValue();
  const bool is_caret_visible =
      GetOmniboxController()->edit_model()->is_caret_visible();
  const bool input_in_progress =
      GetOmniboxController()->edit_model()->user_input_in_progress();
  const bool high_contrast = GetNativeTheme()->preferred_contrast() ==
                             ui::NativeTheme::PreferredContrast::kMore;

  const auto* const color_provider = GetColorProvider();
  SkColor normal = color_provider->GetColor(kColorLocationBarBackground);
  SkColor hovered =
      color_provider->GetColor(kColorLocationBarBackgroundHovered);

  background_color_ = gfx::Tween::ColorValueBetween(opacity, normal, hovered);
  if (is_caret_visible) {
    // Match the background color to the popup if the Omnibox is visibly
    // focused.
    background_color_ =
        color_provider->GetColor(kColorOmniboxResultsBackground);
  } else if (input_in_progress && !high_contrast) {
    // Under CR23 guidelines, if the Omnibox is unfocused, but still contains
    // in-progress user input, the background color matches the popup (unless
    // high-contrast mode is enabled).
    normal = color_provider->GetColor(kColorOmniboxResultsBackground);
    hovered = color_provider->GetColor(kColorOmniboxResultsBackgroundHovered);
    background_color_ = gfx::Tween::ColorValueBetween(opacity, normal, hovered);
  }

  SkColor border_color = SK_ColorTRANSPARENT;
  if (high_contrast) {
    // High contrast schemes get a border stroke even on a rounded omnibox.
    border_color =
        is_caret_visible
            ? color_provider->GetColor(kColorOmniboxResultsBackground)
            : color_provider->GetColor(kColorLocationBarBorder);
  } else if (!is_caret_visible && input_in_progress) {
    // Under CR23 guidelines, if the (regular contrast) Omnibox is unfocused,
    // but still contains in-progress user input, a unique border color will be
    // applied.
    border_color = color_provider->GetColor(kColorLocationBarBorderOnMismatch);
  }

  if (is_popup_mode_) {
    SetBackground(views::CreateSolidBackground(background_color_));
  } else {
    SetBackground(CreateRoundRectBackground(
        background_color_, border_color, size(),
        /*blend_mode=*/SkBlendMode::kSrcOver,
        /*antialias=*/true, /*should_border_scale=*/true));
  }

  // Keep the views::Textfield in sync. It needs an opaque background to
  // correctly enable subpixel AA.
  omnibox_view_->SetBackgroundColor(background_color_);

  // The divider between indicators and request chips should have the same color
  // as the omnibox.
  permission_dashboard_view_->SetDividerBackgroundColor(background_color_);

  SchedulePaint();
}

bool LocationBarView::RefreshContentSettingViews() {
  TRACE_EVENT("omnibox", "LocationBarView::RefreshContentSettingViews");
  if (web_app::AppBrowserController::IsWebApp(browser_)) {
    // For web apps, the location bar is normally hidden and icons appear in
    // the window frame instead.
    if (auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser_)) {
      browser_view->UpdateWebAppStatusIconsVisiblity();
    }
  }

  bool visibility_changed = false;
  bool dashboard_updated = false;

  for (ContentSettingImageView* v : content_setting_views_) {
    const bool was_visible = v->GetVisible();

    // Web app windows have no permission dashboard, so activity indicators
    // stay on the right-hand side there.
    const bool is_lhs_indicator =
        !web_app::AppBrowserController::IsWebApp(browser_) &&
        ContentSettingImageModel::IsLeftHandSideIndicatorEnabled(v->GetType());

    if (is_lhs_indicator) {
      // Prioritize Media Stream (kMediaStream) over Sensors (kSensors) by
      // selecting the first visible model. `kMediaStream` is always evaluated
      // first because of the ordering in
      // `ContentSettingImageModel::GenerateContentSettingImageModels()`.
      if (!dashboard_updated) {
        visibility_changed |= GetPermissionDashboardController()->Update(
            v->content_setting_image_model());
        if (v->content_setting_image_model()->is_visible()) {
          dashboard_updated = true;
        }
      }
    } else {
      v->Update();
      if (was_visible != v->GetVisible()) {
        visibility_changed = true;
      }
    }
  }

  return visibility_changed;
}

void LocationBarView::RefreshPageActionIconViews() {
  if (web_app::AppBrowserController::IsWebApp(browser_)) {
    // For web apps, the location bar is normally hidden and icons appear in
    // the window frame instead.
    if (auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser_)) {
      browser_view->UpdateWebAppStatusIconsVisiblity();
    }
  }
}

void LocationBarView::RefreshAiModePageAction() {
  auto* aim_page_action_controller =
      omnibox::AiModePageActionController::From(browser_);
  if (aim_page_action_controller) {
    aim_page_action_controller->UpdatePageAction();
  }
  // Keep the popup's AI Mode button in sync with the page action.
  if (omnibox_popup_view_) {
    omnibox_popup_view_->UpdateAimButtonVisibility();
  }

  if (omnibox::kShowRhsAimHint.Get()) {
    if (omnibox_controller_->popup_state_manager()->popup_state() ==
        OmniboxPopupState::kClassic) {
      ai_mode_hint_label_->SetVisible(true);
    } else {
      ai_mode_hint_label_->SetVisible(false);
    }
#if BUILDFLAG(IS_MAC)
    ai_mode_hint_label_->SetText(u"⌘ + return for AI Mode");
#else
    ai_mode_hint_label_->SetText(u"Ctrl + Enter for AI Mode");
#endif
    ai_mode_hint_label_->SetEnabledColor(kColorOmniboxTextDimmed);
  }
}

void LocationBarView::RefreshPageActionContainerViewAndIconsVisibility(
    bool should_hide_page_actions) {
  TRACE_EVENT(
      "omnibox",
      "LocationBarView::RefreshPageActionContainerViewAndIconsVisibility",
      "should_hide_page_actions", should_hide_page_actions);
  page_actions::PageActionController* page_action_controller =
      GetPageActionController();
  page_action_container_->SetController(page_action_controller);

  if (page_action_controller) {
    page_action_controller->SetShouldHidePageActions(should_hide_page_actions);
  }
}

void LocationBarView::RefreshClearAllButtonIcon() {
  const bool touch_ui = ui::TouchUiController::Get()->touch_ui();
  const gfx::VectorIcon& icon = touch_ui ? features::IsRoundedIconsEnabled()
                                               ? omnibox::kBackspaceFilledIcon
                                               : omnibox::kClearOldIcon
                                : features::IsRoundedIconsEnabled()
                                    ? kCloseIcon
                                    : kTabCloseNormalOldIcon;
  SetImageFromVectorIconWithColor(
      clear_all_button_, icon,
      {kColorLocationBarClearAllButtonIcon,
       kColorLocationBarClearAllButtonIconDisabled});
  clear_all_button_->SetBorder(views::CreateEmptyBorder(
      GetLayoutInsets(LOCATION_BAR_ICON_INTERIOR_PADDING)));
}

bool LocationBarView::ShouldShowKeywordBubble() const {
  return GetOmniboxController()->edit_model()->is_keyword_selected();
}

void LocationBarView::OnPageInfoBubbleClosed(
    views::Widget::ClosedReason closed_reason,
    bool reload_prompt) {
  location_icon_view_->MaybeAnimateIcon(false);

  // If we're closing the bubble because the user pressed ESC or because the
  // user clicked Close (rather than the user clicking directly on something
  // else), we should refocus the location bar. This lets the user tab into the
  // "You should reload this page" infobar rather than dumping them back out
  // into a stale webpage.
  if (!reload_prompt) {
    return;
  }
  if (closed_reason != views::Widget::ClosedReason::kEscKeyPressed &&
      closed_reason != views::Widget::ClosedReason::kCloseButtonClicked) {
    return;
  }

  FocusLocation(/*is_user_initiated=*/false, /*clear_focus_if_failed=*/false);
}

void LocationBarView::FocusSearch() {
  // This is called by keyboard accelerator, so it's user-initiated.
  FocusLocation(/*is_user_initiated=*/true, /*clear_focus_if_failed=*/false);
  if (IsFullWebUiOmniboxReady()) {
    if (auto* popup_view = GetOmniboxPopupView()) {
      popup_view->FocusSearchWithDefaultSearchEngineKeywordMode();
    }
    return;
  }
  omnibox_view_->EnterKeywordModeForDefaultSearchProvider();
}

void LocationBarView::UpdateFocusBehavior(bool toolbar_visible) {
  const bool is_ready = IsFullWebUiOmniboxReady();
  is_toolbar_visible_ = toolbar_visible;

  if (is_full_webui_omnibox_) {
    // Route focus to `LocationBarView` (which forwards focus to WebUI) once
    // WebUI is ready. Native Omnibox is focusable until then.
    omnibox_view()->SetFocusBehavior(toolbar_visible && !is_ready
                                         ? FocusBehavior::ALWAYS
                                         : FocusBehavior::NEVER);
    SetFocusBehavior(toolbar_visible && is_ready ? FocusBehavior::ALWAYS
                                                 : FocusBehavior::NEVER);
    return;
  }
  omnibox_view()->SetFocusBehavior(toolbar_visible ? FocusBehavior::ALWAYS
                                                   : FocusBehavior::NEVER);
}

void LocationBarView::UpdateContentSettingsIcons() {
  if (RefreshContentSettingViews()) {
    // TODO(crbug.com/40648316): Remove Layout override and transition
    // LocationBarView to use a layout manager. Then when child view visibility
    // changes LocationBarView's layout will be automatically invalidated and
    // this InvalidateLayout() call can be removed.
    InvalidateLayout();
  }
}

void LocationBarView::SaveStateToContents(WebContents* contents) {
  if (is_full_webui_omnibox_) {
    omnibox_popup_view_->SaveStateToTab(contents);
  } else {
    omnibox_view_->SaveStateToTab(contents);
  }
}

LocationBarTesting* LocationBarView::GetLocationBarForTesting() {
  return this;
}

bool LocationBarView::TestContentSettingImagePressed(size_t index) {
  if (index >= content_setting_views_.size()) {
    return false;
  }

  views::View* image_view = content_setting_views_[index];
  if (!image_view->GetVisible()) {
    return false;
  }

  image_view->OnKeyPressed(
      ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_SPACE, ui::EF_NONE));
  image_view->OnKeyReleased(
      ui::KeyEvent(ui::EventType::kKeyReleased, ui::VKEY_SPACE, ui::EF_NONE));
  return true;
}

bool LocationBarView::IsContentSettingBubbleShowing(size_t index) {
  return index < content_setting_views_.size() &&
         content_setting_views_[index]->IsBubbleShowing();
}

views::Widget* LocationBarView::GetContentSettingBubbleWidget(size_t index) {
  if (index >= content_setting_views_.size()) {
    return nullptr;
  }
  return content_setting_views_[index]->GetBubbleWidget();
}

bool LocationBarView::IsContentSettingImageVisible(size_t index) {
  return index < content_setting_views_.size() &&
         content_setting_views_[index]->GetVisible();
}

void LocationBarView::OnBoundsChanged(const gfx::Rect& previous_bounds) {
  RefreshBackground();
  bounds_in_widget_ = ConvertRectToWidget(GetLocalBounds());
  NotifyBoundsChanged();
}

bool LocationBarView::GetNeedsNotificationWhenVisibleBoundsChange() const {
  return true;
}

void LocationBarView::OnVisibleBoundsChanged() {
  if (GetOmniboxController()->IsPopupOpen()) {
    omnibox_popup_view_->UpdatePopupAppearance();
  }

  // An ancestor's layout can move this view within the widget without changing
  // its own bounds, so `OnBoundsChanged()` isn't called. E.g. in a narrow
  // window, resizing the vertical tab strip moves the toolbar, while the
  // toolbar's other children absorb the width change.
  const gfx::Rect bounds_in_widget = ConvertRectToWidget(GetLocalBounds());
  if (bounds_in_widget != bounds_in_widget_) {
    bounds_in_widget_ = bounds_in_widget;
    NotifyBoundsChanged();
  }
}

void LocationBarView::VisibilityChanged(views::View* starting_from,
                                        bool is_visible) {
  // The Full WebUI popup is a separate widget, so it isn't hidden along with
  // the location bar, e.g. when top chrome is hidden in fullscreen. Close it
  // while the location bar isn't drawn, and reopen it for a draft once it is.
  // A null `starting_from` is the browser widget itself being shown or hidden
  // (e.g. minimized), which doesn't change whether the location bar is drawn.
  // TODO(b/577150359): Do the same in `WebUILocationBar`.
  // On macOS and ChromeOS, fullscreen keeps the location bar drawn (immersive
  // mode). Ignore the momentary visibility changes while entering or exiting
  // it there, which would otherwise close a focused popup.
#if !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_CHROMEOS)
  if (!is_full_webui_omnibox_ || !starting_from) {
    return;
  }
  WebContents* contents = GetWebContents();
  if (!contents) {
    return;
  }
  if (IsDrawn()) {
    // This runs during the browser view's layout. Restore afterwards, so the
    // popup is sized to the laid out location bar.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&LocationBarView::RestoreOmniboxStateIfDrawn,
                                  weak_factory_.GetWeakPtr()));
    return;
  }
  if (GetOmniboxController()->popup_state_manager()->popup_state() ==
      OmniboxPopupState::kNone) {
    return;
  }
  // `OmniboxPopupViewFullWebUI::ReshowPopup()` only restores the edit model's
  // user text, which doesn't include an inline autocompletion yet. Accept it
  // into the user text now so the reopened popup still shows it.
  OmniboxPopupViewFullWebUI::AcceptDraftForBlur(
      *GetOmniboxController()->edit_model());
  // Close the popup, which also blurs the omnibox (see `OnPopupStateChanged()`)
  // but keeps any draft in the edit model.
  // `OmniboxPopupViewFullWebUI::ReshowPopup()` reopens it for that draft.
  const bool had_focus = GetOmniboxController()->edit_model()->has_focus();
  GetOmniboxController()->popup_state_manager()->SetPopupState(
      OmniboxPopupState::kNone);
  // The location bar can't hold keyboard focus while it isn't drawn.
  if (had_focus) {
    contents->Focus();
  }
#endif  // !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_CHROMEOS)
}

void LocationBarView::RestoreOmniboxStateIfDrawn() {
  if (IsDrawn()) {
    omnibox_popup_view_->ReshowPopup();
  }
}

void LocationBarView::OnFocus() {
  if (is_full_webui_omnibox_) {
    // In Full WebUI mode, `LocationBarView` is the focusable Views proxy for
    // the WebUI omnibox. When `FocusManager` moves focus here on its own (tab
    // traversal, focus restoration), open and focus the popup as
    // `OmniboxViewViews::OnFocus()` would focus the Views omnibox: select all
    // on focus traversal, and otherwise restore the selection saved on blur,
    // without triggering an unexpected Zero-Prefix Suggestion (ZPS) query.
    if (!moving_focus_to_webui_) {
      auto* focus_manager = GetFocusManager();
      if (omnibox::ShouldHostUnboundedOmniboxInLocationBar() && focus_manager &&
          focus_manager->focus_change_reason() ==
              views::FocusManager::FocusChangeReason::kFocusRestore) {
        // On activation by a click, `FocusManager` restores focus before the
        // click is dispatched; let the click take focus first.
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE,
            base::BindOnce(
                [](base::WeakPtr<LocationBarView> self) {
                  // `LocationBarView::HasFocus()` checks `edit_model()`, not
                  // Views focus.
                  if (!self || !self->views::View::HasFocus()) {
                    return;
                  }
                  if (auto* popup_view = self->GetOmniboxPopupView()) {
                    popup_view->OnFocus(/*query_zps=*/false,
                                        /*select_all=*/false,
                                        /*show_full_url=*/false);
                  }
                },
                weak_factory_.GetWeakPtr()));
        return;
      }
      if (auto* popup_view = GetOmniboxPopupView()) {
        const bool is_focus_traversal =
            focus_manager &&
            focus_manager->focus_change_reason() ==
                views::FocusManager::FocusChangeReason::kFocusTraversal;
        popup_view->OnFocus(/*query_zps=*/false,
                            /*select_all=*/is_focus_traversal,
                            /*show_full_url=*/false);
      }
    }
    return;
  }
  // This is only called when the user explicitly focuses the location bar.
  // Renderer-initiated focuses go through the `FocusLocation()` call instead.
  omnibox_view_->SetFocus(/*is_user_initiated=*/true);
}

void LocationBarView::ForwardFocusToWebUI(bool query_zps,
                                          bool select_all,
                                          bool show_full_url) {
  if (auto* popup_view = GetOmniboxPopupView()) {
    popup_view->OnFocus(
        query_zps,
        select_all || !GetOmniboxController()->edit_model()->has_focus(),
        show_full_url);
  }
}

void LocationBarView::OnPaintBorder(gfx::Canvas* canvas) {
  if (!is_popup_mode_) {
    return;  // The border is painted by our Background.
  }

  gfx::Rect bounds(GetContentsBounds());
  const SkColor border_color =
      GetColorProvider()->GetColor(kColorLocationBarBorderOpaque);
  canvas->DrawLine(gfx::PointF(bounds.x(), bounds.y()),
                   gfx::PointF(bounds.right(), bounds.y()), border_color);
  canvas->DrawLine(gfx::PointF(bounds.x(), bounds.bottom() - 1),
                   gfx::PointF(bounds.right(), bounds.bottom() - 1),
                   border_color);
}

bool LocationBarView::OnMousePressed(const ui::MouseEvent& event) {
  return omnibox_view_->OnMousePressed(
      AdjustMouseEventLocationForOmniboxView(event));
}

bool LocationBarView::OnMouseDragged(const ui::MouseEvent& event) {
  return omnibox_view_->OnMouseDragged(
      AdjustMouseEventLocationForOmniboxView(event));
}

void LocationBarView::OnMouseReleased(const ui::MouseEvent& event) {
  omnibox_view_->OnMouseReleased(AdjustMouseEventLocationForOmniboxView(event));
}

void LocationBarView::OnMouseMoved(const ui::MouseEvent& event) {
  OnOmniboxHovered(true);
}

void LocationBarView::OnMouseExited(const ui::MouseEvent& event) {
  OnOmniboxHovered(false);
}

void LocationBarView::ShowContextMenu(const gfx::Point& p,
                                      ui::mojom::MenuSourceType source_type) {
  omnibox_view_->ShowContextMenu(p, source_type);
}

void LocationBarView::WriteDragDataForView(views::View* sender,
                                           const gfx::Point& press_pt,
                                           OSExchangeData* data) {
  DCHECK_NE(GetDragOperationsForView(sender, press_pt),
            ui::DragDropTypes::DRAG_NONE);

  WebContents* web_contents = GetWebContents();
  favicon::FaviconDriver* favicon_driver =
      favicon::ContentFaviconDriver::FromWebContents(web_contents);
  gfx::ImageSkia favicon = favicon_driver->GetFavicon().AsImageSkia();
  button_drag_utils::SetURLAndDragImage(web_contents->GetVisibleURL(),
                                        web_contents->GetTitle(), favicon,
                                        nullptr, data);
}

int LocationBarView::GetDragOperationsForView(views::View* sender,
                                              const gfx::Point& p) {
  DCHECK_EQ(location_icon_view_, sender);
  WebContents* web_contents = delegate_->GetWebContents();
  return (web_contents && web_contents->GetVisibleURL().is_valid() &&
          (!GetOmniboxView()->IsEditingOrEmpty()))
             ? (ui::DragDropTypes::DRAG_COPY | ui::DragDropTypes::DRAG_LINK)
             : ui::DragDropTypes::DRAG_NONE;
}

bool LocationBarView::CanStartDragForView(View* sender,
                                          const gfx::Point& press_pt,
                                          const gfx::Point& p) {
  return true;
}

bool LocationBarView::CreateOmniboxPopupAimPresenterIfEligible() {
  if (!omnibox_popup_aim_presenter_ &&
      omnibox::ShouldCreateAimPopupPresenter(profile_)) {
    omnibox_popup_aim_presenter_ = std::make_unique<OmniboxPopupAimPresenter>(
        /*location_bar=*/this, omnibox_controller_.get(),
        /*presenter_delegate=*/*this);
  }
  return !!omnibox_popup_aim_presenter_;
}

void LocationBarView::OnAimEligibilityChanged() {
  if (CreateOmniboxPopupAimPresenterIfEligible()) {
    aim_eligibility_subscription_ = {};
  }
}

void LocationBarView::OnFullWebUiOmniboxReady() {
  // Update stored focus if the window was deactivated while `omnibox_view_`
  // had focus.
  auto* focus_manager = GetFocusManager();
  if (focus_manager &&
      focus_manager->GetStoredFocusView() == omnibox_view_.get()) {
    focus_manager->SetStoredFocusView(this);
  }

  // Check if `omnibox_view_` has focus in Views or FocusManager before OS
  // window activation completes on newly opened windows (e.g. New Tab Page).
  const bool is_focused_in_manager =
      focus_manager && focus_manager->GetFocusedView() == omnibox_view_.get();
  const bool had_focus =
      (omnibox_view_ && omnibox_view_->HasFocus()) || is_focused_in_manager;

  // A partial highlight (e.g. a drag or double-click selection made before
  // WebUI was ready) should only transfer focus and the selection to WebUI,
  // without querying zero-prefix suggestions or opening the dropdown.
  const gfx::Range selection = (had_focus && omnibox_view_)
                                   ? omnibox_view_->GetSelectionBounds()
                                   : gfx::Range::InvalidRange();
  const bool has_partial_highlight =
      selection.IsValid() && !selection.is_empty() &&
      selection.length() < omnibox_view_->GetText().length();

  // Capture user intent before blurring `omnibox_view_`, as
  // `OmniboxView::OnBlur()` can reset `is_user_initiated_focus_`.
  const bool query_zps =
      had_focus && omnibox_view_->is_user_initiated_focus() &&
      !GetOmniboxController()->edit_model()->user_input_in_progress() &&
      !has_partial_highlight;
  if (had_focus) {
    // Make `LocationBarView` focusable so `SetFocusedView()` satisfies
    // `IsFocusable()`.
    // NOTE: We don't call `UpdateFocusBehavior()` here because it
    // might trigger `View::AdvanceFocusIfNecessary()`.
    SetFocusBehavior(is_toolbar_visible_ ? FocusBehavior::ALWAYS
                                         : FocusBehavior::NEVER);
    // Shift Views-level focus away from `omnibox_view_` to synchronously blur
    // it. `OmniboxViewViews::OnBlur()` treats this as a handoff to WebUI, not
    // a real blur.
    if (focus_manager) {
      // `SetFocusedView(this)` may synchronously invoke
      // `LocationBarView::OnFocus()`. Suppress its default WebUI focus
      // forwarding so `ForwardFocusToWebUI()` below only runs once with the
      // caller's intent.
      base::AutoReset<bool> moving_focus(&moving_focus_to_webui_, true);
      focus_manager->SetFocusedView(this);
    }
    ForwardFocusToWebUI(query_zps, /*select_all=*/false,
                        /*show_full_url=*/false);
  }

  // Switch native focus behavior.
  // `omnibox_view_` no longer has active focus, so setting its behavior to
  // `FocusBehavior::NEVER` will not trigger ` View::AdvanceFocusIfNecessary()`.
  UpdateFocusBehavior(is_toolbar_visible_);

  // After any handoff above, which ends the omnibox latency journey if it shows
  // the Full WebUI omnibox focused. A journey still held for the handoff is
  // dropped.
  OmniboxLatencyTracker::OnFullWebUIOmniboxReady(browser_);
}

void LocationBarView::OnPopupStateChanged(OmniboxPopupState old_state,
                                          OmniboxPopupState new_state) {
  CHECK_NE(old_state, new_state);

  // Set the transition flag used to skip popup state validation during
  // asynchronous widget hide/show transitions. Clear the flag after a delay.
  in_popup_state_transition_ = true;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&LocationBarView::ClearInPopupStateTransition,
                     weak_factory_.GetWeakPtr()),
      base::Milliseconds(100));

  if (browser_ && base::FeatureList::IsEnabled(
                      features::kGlicHandoffButtonHideWhenOmniboxPopupOpened)) {
    if (auto* window_controller = ActorUiWindowController::From(browser_)) {
      window_controller->OnOmniboxPopupStateChanged(new_state !=
                                                    OmniboxPopupState::kNone);
    }
  }

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  if (new_state != OmniboxPopupState::kNone) {
    // Close any overlapping user education bubbles when any popup opens.
    // It's not great for promos to overlap the omnibox if the user opens the
    // drop-down after showing the promo. This especially causes issues on Mac
    // and Linux due to z-order/rendering issues, see crbug.com/40775593 and
    // crbug.com/332769403 for examples.
    BrowserHelpBubble::MaybeCloseOverlappingHelpBubbles(this);
  }
#endif

  // Hide the old popup.
  switch (old_state) {
    case OmniboxPopupState::kClassic:
      // Normally, the classic/full popup hides itself in
      // `UpdatePopupAppearance()` before updating the popup state. However,
      // explicitly hide the classic/full popup for scenario of transitioning
      // from the classic/full to the aim popup.
      if (omnibox_popup_view_->IsOpen()) {
        omnibox_popup_view_->UpdatePopupAppearance();
      }
      break;
    case OmniboxPopupState::kFull:
      if (omnibox_popup_view_->popup_host()) {
        omnibox_popup_view_->popup_host()->Hide();
      }
      break;
    case OmniboxPopupState::kAim:
      if (omnibox_popup_aim_presenter_) {
        omnibox_popup_aim_presenter_->Hide();
      }
      break;
    case OmniboxPopupState::kNone:
      break;
  }

  // Show the new popup.
  switch (new_state) {
    case OmniboxPopupState::kClassic:
      // The classic/full popup shows itself in `UpdatePopupAppearance()` before
      // updating the popup state.
      break;
    case OmniboxPopupState::kFull:
      if (omnibox_popup_view_->popup_host()) {
        omnibox_popup_view_->popup_host()->Show();
      }
      break;
    case OmniboxPopupState::kAim:
      if (omnibox_popup_aim_presenter_) {
        omnibox_popup_aim_presenter_->Show();
      }
      break;
    case OmniboxPopupState::kNone:
      if (is_full_webui_omnibox_) {
        // When the popup is closed, remove focus from the location bar if it
        // currently holds focus or stored focus.
        if (auto* focus_manager = GetFocusManager()) {
          views::View* stored_view = focus_manager->GetStoredFocusView();
          if (stored_view == omnibox_view_.get() || stored_view == this) {
            focus_manager->SetStoredFocusView(nullptr);
          }
          views::View* focused_view = focus_manager->GetFocusedView();
          if (focused_view == omnibox_view_.get() || focused_view == this) {
            focus_manager->ClearFocus();
          }
        }
        GetOmniboxController()->edit_model()->OnKillFocus();
      } else if (old_state == OmniboxPopupState::kAim &&
                 GetOmniboxController()->edit_model()->has_focus()) {
        // When the AIM popup closes without returning focus (or stored focus)
        // to `omnibox_view_`, run the full logical blur so the edit model and
        // view do not stay in a focused state.
        auto* focus_manager = GetFocusManager();
        const bool omnibox_will_hold_focus =
            omnibox_view_->HasFocus() ||
            (focus_manager &&
             (focus_manager->GetFocusedView() == omnibox_view_.get() ||
              focus_manager->GetStoredFocusView() == omnibox_view_.get()));
        if (!omnibox_will_hold_focus) {
          omnibox_view_->HandleLogicalBlur();
        }
      }
      break;
  }

  // Perform UI updates that apply to any popup state change.
  RefreshBackground();
  UpdateWithoutTabRestore();

  // Update the focus ring visibility.
  if (views::FocusRing::Get(this)) {
    views::FocusRing::Get(this)->Refresh();
  }

  // Notify accessibility that the popup controls changed.
  omnibox_view_->NotifyAccessibilityEventDeprecated(
      ax::mojom::Event::kControlsChanged, true);
}

void LocationBarView::ValidatePopupState(OmniboxPopupState state) {
  if (in_popup_state_transition_) {
    return;
  }

  // TODO(b/517240222): Re-enable popup state validation for the full popup
  //   (`omnibox::kWebUIOmniboxFullPopup`).
  // Skip validation if the browser window widget is closing or not visible.
  // During shutdown, the widget is hidden which can trigger omnibox view blur
  // and autocomplete stop before child popup widgets are destroyed and the
  // popup state manager is updated. This leads to a race condition where
  // popup_state=kClassic but the popup widget is already destroyed.
  // Note: GetWidget() returns the BrowserView's widget, not the popup widget.
  if (views::Widget* widget = GetWidget();
      !widget || !widget->IsVisible() || is_full_webui_omnibox_) {
    return;
  }

  const bool classic_is_open = omnibox_popup_view_->IsOpen();
  const bool aim_is_shown =
      omnibox_popup_aim_presenter_ && omnibox_popup_aim_presenter_->IsShown();

  switch (state) {
    case OmniboxPopupState::kNone:
      DCHECK(!classic_is_open && !aim_is_shown)
          << "Widget state mismatch in kNone: classic=" << classic_is_open
          << " aim=" << aim_is_shown;
      break;
    case OmniboxPopupState::kClassic:
    case OmniboxPopupState::kFull: {
      // When the omnibox loses focus (e.g. when another window is activated),
      // the popup widget is closed immediately, before the popup state manager
      // finishes updating its state to kNone. If a synchronous UI event (like
      // a theme change on window activation) triggers validation during this
      // window, `classic_is_open` may already be false while `state` is still
      // `kClassic` or `kFull`.
      const bool classic_is_expected =
          classic_is_open || (omnibox_view_ && !omnibox_view_->HasFocus());
      DCHECK(classic_is_expected && !aim_is_shown)
          << "Widget state mismatch in "
          << (state == OmniboxPopupState::kClassic ? "kClassic" : "kFull")
          << ": classic=" << classic_is_open << " aim=" << aim_is_shown;
      break;
    }
    case OmniboxPopupState::kAim:
      DCHECK(!classic_is_open && aim_is_shown)
          << "Widget state mismatch in kAim: classic=" << classic_is_open
          << " aim=" << aim_is_shown;
      break;
  }
}

void LocationBarView::ClearInPopupStateTransition() {
  in_popup_state_transition_ = false;
  // Since there is a 100ms delay, the omnibox_view never gets repainted.
  // Ensure the omnibox view repaints to reflect potential placeholder text
  // visibility changes.
  if (omnibox_view_ && omnibox::ShouldDeferAimShowUntilVisualStateReady()) {
    omnibox_view_->SchedulePaint();
  }
}

void LocationBarView::AnimationProgressed(const gfx::Animation* animation) {
  DCHECK_EQ(animation, &hover_animation_);
  RefreshBackground();
}

void LocationBarView::AnimationEnded(const gfx::Animation* animation) {
  DCHECK_EQ(animation, &hover_animation_);
  AnimationProgressed(animation);
}

void LocationBarView::AnimationCanceled(const gfx::Animation* animation) {
  DCHECK_EQ(animation, &hover_animation_);
  AnimationProgressed(animation);
}

void LocationBarView::OnChildViewRemoved(View* observed_view, View* child) {
  views::AnimationDelegateViews::OnChildViewRemoved(observed_view, child);
  PreferredSizeChanged();
}

void LocationBarView::OnChanged() {
  if (in_update_) {
    return;
  }
  OnChangedImpl(/*suppress_animations=*/false);
}

void LocationBarView::OnChangedImpl(bool suppress_animations) {
  TRACE_EVENT("omnibox", "LocationBarView::OnChanged");
  // Ensure that background colors get updated on tab-switch.
  RefreshBackground();

  location_icon_view_->Update(suppress_animations,
                              ShouldUsePopupOpenAppearance());
  clear_all_button_->SetVisible(
      omnibox_view_ &&
      GetOmniboxController()->edit_model()->user_input_in_progress() &&
      !omnibox_view_->GetText().empty() &&
      IsVirtualKeyboardVisible(GetWidget()));

  InvalidateLayout();
  SchedulePaint();
  UpdateChipVisibility();
  // The AI mode page action visibility depends on whether or not
  // user text has been entered into the omnibox, so refresh the icon on
  // changes.
  RefreshAiModePageAction();
}

void LocationBarView::AnnounceAlert(const std::u16string& announcement) {
  GetViewAccessibility().AnnounceAlert(announcement);
}

bool LocationBarView::CanAnnounceAlert() const {
  return GetWidget() != nullptr;
}

const LocationBarModel* LocationBarView::GetLocationBarModel() const {
  return delegate_->GetLocationBarModel();
}

void LocationBarView::OnOmniboxFocused() {
  if (views::FocusRing::Get(this)) {
    views::FocusRing::Get(this)->Refresh();
  }

  // Only show hover animation in unfocused steady state.  Since focusing
  // the omnibox is intentional, snapping is better than transitioning here.
  hover_animation_.Reset();
  RefreshBackground();

  // The AI mode page action should only be visible when the omnibox
  // is focused, so if there is a change in focus, refresh the icon.
  RefreshAiModePageAction();

  // Lets a popup that creates its content on demand start loading it.
  if (OmniboxPopupView* popup_view = GetOmniboxPopupView()) {
    if (OmniboxPopupHost* popup_host = popup_view->popup_host()) {
      popup_host->OnOmniboxFocused();
    }
  }
}

void LocationBarView::OpenOmniboxPopup(bool query_zps) {
  if (is_full_webui_omnibox_ && !in_popup_state_transition_) {
    if (auto* popup_view = GetOmniboxPopupView()) {
      // The native view hands off a selection the user just made (e.g. by
      // clicking or dragging), which replaces the one saved on blur, as a
      // click in `OmniboxViewViews` sets the selection after `OnFocus()`.
      popup_view->ClearSavedSelectionForFocusChange();
      popup_view->OnFocus(query_zps, /*select_all=*/false,
                          /*show_full_url=*/false);
    }
  }
}

void LocationBarView::OnOmniboxBlurred() {
  if (views::FocusRing::Get(this)) {
    views::FocusRing::Get(this)->Refresh();
  }
  RefreshBackground();

  // The AI mode page action should only be visible when the omnibox
  // is focused, so if there is a change in focus, refresh the icon.
  RefreshAiModePageAction();

  location_icon_view_->Update(false, false);
}

bool LocationBarView::IsFullWebUiOmniboxReady() const {
  return is_full_webui_omnibox_ && omnibox_popup_view_ &&
         omnibox_popup_view_->IsPopupHandlerReady();
}

void LocationBarView::OnOmniboxHovered(bool is_hovering) {
  if (is_hovering) {
    // Only show the hover animation when omnibox is in unfocused steady state.
    if (!omnibox_view_->HasFocus()) {
      hover_animation_.Show();
    }
  } else {
    hover_animation_.Hide();
  }
}

void LocationBarView::OnTouchUiChanged() {
  const gfx::FontList& font_list = views::TypographyProvider::Get().GetFont(
      CONTEXT_OMNIBOX_PRIMARY, views::style::STYLE_PRIMARY);
  location_icon_view_->SetFontList(font_list);
  omnibox_view_->SetFontList(font_list);
  ime_inline_autocomplete_view_->SetFontList(font_list);
  omnibox_additional_text_view_->SetFontList(font_list);
  selected_keyword_view_->SetFontList(font_list);
  for (ContentSettingImageView* view : content_setting_views_) {
    view->SetFontList(font_list);
  }
  location_icon_view_->Update(/*suppress_animations=*/false,
                              ShouldUsePopupOpenAppearance());
  PreferredSizeChanged();
}

bool LocationBarView::ShouldChipOverrideLocationIcon() {
  return permission_dashboard_view_ &&
         (permission_dashboard_view_->GetIndicatorChip()->GetVisible() ||
          permission_dashboard_view_->GetRequestChip()->GetVisible());
}

bool LocationBarView::IsEditingOrEmpty() const {
  return omnibox_view_ && omnibox_view_->IsEditingOrEmpty();
}

bool LocationBarView::IsMouseHovered() const {
  return views::View::IsMouseHovered();
}

bool LocationBarView::IsFocusWithin() const {
  // In Full WebUI mode, focus resides inside the WebUI popup's `WebContents` /
  // `RenderWidgetHost` rather than a native child View of `LocationBarView`.
  if (is_full_webui_omnibox_) {
    const OmniboxController* const controller = GetOmniboxController();
    if (controller && controller->edit_model()->has_focus()) {
      return true;
    }
  }
  const views::FocusManager* const focus_manager = GetFocusManager();
  return focus_manager && Contains(focus_manager->GetFocusedView());
}

bool LocationBarView::OpenContextMenu() {
  if (browser_ && ShouldShowAddContextButton()) {
    auto* web_contents = GetWrappedWebContents();
    if (!web_contents) {
      return false;
    }

    omnibox_context_menu_ = std::make_unique<OmniboxContextMenu>(
        GetWidget(), omnibox_popup_file_selector_.get(), web_contents);
    if (omnibox_context_menu_->IsEmpty()) {
      omnibox_context_menu_.reset();
      return false;
    }
    gfx::Point point(0, location_icon_view_->height());
    views::View::ConvertPointToScreen(location_icon_view_, &point);
    run_omnibox_context_menu_callback_.Run(omnibox_context_menu_.get(), point);
    return true;
  }
  return false;
}

bool LocationBarView::ShouldShowAddContextButton() {
  if (!browser_ || !omnibox_controller_) {
    return false;
  }

  bool aim_button_pref = browser_->GetProfile()->GetPrefs()->GetBoolean(
      omnibox::kShowAiModeOmniboxButton);
  bool is_aim_popup_enabled =
      omnibox_controller_->client()->IsAimPopupEnabled();
  bool is_variant_inline =
      omnibox::kWebUIOmniboxAimPopupAddContextButtonVariantParam.Get() ==
      omnibox::AddContextButtonVariant::kInline;
  bool is_popup_open = omnibox_controller_->IsPopupOpen();

  return aim_button_pref && is_aim_popup_enabled && is_variant_inline &&
         is_popup_open && HasAllowedInputs();
}

bool LocationBarView::HasAllowedInputs() {
  OmniboxPopupUI* popup_ui = GetOmniboxPopupUI();
  if (!popup_ui) {
    return false;
  }

  ComposeboxHandler* handler = popup_ui->composebox_handler();
  if (!handler) {
    return false;
  }
  contextual_search::InputStateModel* model = handler->input_state_model();
  if (!model) {
    return false;
  }
  const omnibox::InputState& state = model->GetInputState();
  return !state.allowed_input_types.empty() || !state.allowed_tools.empty() ||
         !state.allowed_models.empty();
}

content::WebContents* LocationBarView::GetWrappedWebContents() {
  if (!omnibox_popup_aim_presenter_ ||
      !omnibox_popup_aim_presenter_->GetWebUIContent()) {
    return nullptr;
  }
  return omnibox_popup_aim_presenter_->GetWebUIContent()
      ->GetWrappedWebContents();
}

void LocationBarView::OnLocationIconGestureEvent(ui::GestureEvent* event) {
  switch (event->type()) {
    case ui::EventType::kGestureTap:
    case ui::EventType::kGestureLongPress:
    case ui::EventType::kGestureLongTap:
    case ui::EventType::kGestureTwoFingerTap:
      OpenContextMenu();
      break;
    default:
      break;
  }
}

void LocationBarView::OnLocationIconPressed(const ui::MouseEvent& event) {
  // "Paste-and-Go" behavior should take priority over all other interactions.
  if (location_bar::InitiateMiddleClickPasteIfSupported(
          event.IsOnlyMiddleMouseButton(),
          base::BindOnce(&LocationBarView::OnMiddleClickPaste,
                         weak_factory_.GetWeakPtr(), event.time_stamp()))) {
    return;
  }

  OpenContextMenu();
}

void LocationBarView::OnMiddleClickPaste(base::TimeTicks event_timestamp,
                                         std::u16string text) {
  location_bar::ExecutePasteAndGo(
      *GetOmniboxController(),
      AutocompleteClassifierFactory::GetForProfile(GetProfile()), text,
      event_timestamp);
}

void LocationBarView::OnLocationIconDragged(const ui::MouseEvent& event) {
  if (!browser_) {
    return;
  }

  if (auto* popup_closer = omnibox::OmniboxPopupCloser::From(browser_)) {
    popup_closer->CloseWithReason(
        omnibox::PopupCloseReason::kLocationIconDragged);
  }
}

SkColor LocationBarView::GetSecurityChipColor(
    security_state::SecurityLevel security_level) const {
  ui::ColorId id = kColorOmniboxText;
  if (security_level == security_state::DANGEROUS) {
    id = kColorOmniboxSecurityChipDangerous;
  }

  return GetColorProvider()->GetColor(id);
}

bool LocationBarView::ShowPageInfoDialog() {
  WebContents* contents = GetWebContents();
  if (!contents) {
    return false;
  }

  content::NavigationEntry* entry = contents->GetController().GetVisibleEntry();
  if (entry->IsInitialEntry()) {
    return false;
  }

  DCHECK(GetWidget());

  std::unique_ptr<PageInfoBubbleSpecification> specification =
      PageInfoBubbleSpecification::Builder(views::BubbleAnchor(this),
                                           GetWidget()->GetNativeWindow(),
                                           contents, entry->GetVirtualURL())
          .AddInitializedCallback(
              GetPageInfoDialogCreatedCallbackForTesting()
                  ? std::move(GetPageInfoDialogCreatedCallbackForTesting())
                  : base::DoNothing())
          .AddPageInfoClosingCallback(
              base::BindOnce(&LocationBarView::OnPageInfoBubbleClosed,
                             weak_factory_.GetWeakPtr()))
          .Build();
  views::BubbleDialogDelegateView* const bubble =
      PageInfoBubbleView::CreatePageInfoBubble(std::move(specification));
  bubble->SetHighlightedElement(kLocationIconElementId);
  bubble->GetWidget()->Show();
  return true;
}

ui::ImageModel LocationBarView::GetLocationIcon(
    LocationIconView::Delegate::IconFetchedCallback on_icon_fetched) {
  bool dark_mode = false;
  if (location_icon_view_) {
    auto* background = location_icon_view_->GetBackground();
    auto* color_provider = location_icon_view_->GetColorProvider();
    if (background && color_provider) {
      dark_mode = color_utils::IsDark(
          background->color().ResolveToSkColor(color_provider));
    }
  }
  const int dip_size = GetLayoutConstant(LayoutConstant::kLocationBarIconSize);

  if (ShouldShowAddContextButton()) {
    return GetOmniboxController()->edit_model()->GetAddContextIcon(dip_size);
  }

  return omnibox_view_
             ? omnibox_view_->GetIcon(
                   dip_size, location_icon_view_->GetForegroundColor(),
                   View::GetColorProvider()->GetColor(kColorOmniboxResultsIcon),
                   View::GetColorProvider()->GetColor(
                       kColorOmniboxResultsStarterPackIcon),
                   View::GetColorProvider()->GetColor(
                       kColorOmniboxAnswerIconGM3Foreground),
                   std::move(on_icon_fetched), dark_mode)
             : ui::ImageModel();
}

OmniboxPopupUI* LocationBarView::GetOmniboxPopupUI() {
  auto* web_contents = GetWrappedWebContents();
  if (!web_contents) {
    return nullptr;
  }

  if (content::WebUI* web_ui = web_contents->GetWebUI()) {
    return web_ui->GetController()->GetAs<OmniboxPopupUI>();
  }
  return nullptr;
}

void LocationBarView::UpdateChipVisibility() {
  if (!omnibox_controller_ ||
      !omnibox_controller_->edit_model()->user_input_in_progress()) {
    return;
  }

  bool has_visible_chip = GetChipController()->chip()->GetVisible();
  bool has_permission_prompt =
      GetChipController()->active_permission_request_manager().has_value() &&
      GetChipController()
          ->active_permission_request_manager()
          .value()
          ->GetCurrentPrompt();

  if (has_visible_chip || has_permission_prompt) {
    // If a user starts typing, a permission request should be ignored and the
    // chip finalized.
    GetChipController()->ResetPermissionPromptChip();
  }

  // Hide the LHS indicator to prevent it appearing in the location bar
  // search panel.
  // This is needed only if the indicator is already visible. If the
  // location bar is in editing mode, we do not show new indicators.
  if (permission_dashboard_view_->GetVisible()) {
    permission_dashboard_view_->SetVisible(false);
  }
}

ui::MouseEvent LocationBarView::AdjustMouseEventLocationForOmniboxView(
    const ui::MouseEvent& event) const {
  ui::MouseEvent adjusted(event);
  adjusted.ConvertLocationToTarget<View>(this, omnibox_view_.get());
  return adjusted;
}

bool LocationBarView::GetPopupMode() const {
  return is_popup_mode_;
}

bool LocationBarView::in_popup_state_transition() const {
  return in_popup_state_transition_;
}

page_actions::PageActionController* LocationBarView::GetPageActionController() {
  if (!browser_) {
    return nullptr;
  }

  tabs::TabInterface* active_tab = browser_->GetActiveTabInterface();
  if (!active_tab) {
    return nullptr;
  }

  return page_actions::PageActionController::From(active_tab);
}

BEGIN_METADATA(LocationBarView)
ADD_READONLY_PROPERTY_METADATA(int, BorderRadius)
ADD_READONLY_PROPERTY_METADATA(gfx::Point, OmniboxViewOrigin)
ADD_PROPERTY_METADATA(std::u16string, ImeInlineAutocompletion)
ADD_PROPERTY_METADATA(std::u16string, OmniboxAdditionalText)
ADD_READONLY_PROPERTY_METADATA(int, MinimumLeadingWidth)
ADD_READONLY_PROPERTY_METADATA(int, MinimumTrailingWidth)
ADD_READONLY_PROPERTY_METADATA(gfx::Rect, LocalBoundsWithoutEndcaps)
ADD_READONLY_PROPERTY_METADATA(bool, PopupMode)
END_METADATA

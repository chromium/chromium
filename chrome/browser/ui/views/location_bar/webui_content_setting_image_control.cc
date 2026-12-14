// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/location_bar/webui_content_setting_image_control.h"

#include <tuple>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/strings/stringprintf.h"
#include "base/types/expected.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/content_settings/content_setting_bubble_model.h"
#include "chrome/browser/ui/content_settings/content_setting_image_model.h"
#include "chrome/browser/ui/content_settings/content_setting_image_view_delegate.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/views/content_setting_bubble_contents.h"
#include "chrome/browser/ui/views/permissions/chip/permission_dashboard_controller.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/grit/generated_resources.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api.mojom.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/mojom/base/error.mojom.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/widget/widget.h"

namespace {

using ImageType = ContentSettingImageModel::ImageType;
using Code = mojo_base::mojom::Code;
using Error = mojo_base::mojom::Error;

toolbar_ui_api::mojom::ContentSettingImageStatePtr GetImageStateForModel(
    ContentSettingImageModel* model,
    ContentSettingImageViewDelegate* delegate,
    content::WebContents* web_contents) {
  model->Update(delegate->ShouldHideContentSettingImage() ? nullptr
                                                          : web_contents);

  if (!model->is_visible()) {
    return nullptr;
  }

  auto state = toolbar_ui_api::mojom::ContentSettingImageState::New();
  state->type = model->image_type();
  state->is_blocked = model->is_blocked();
  state->tooltip = model->get_tooltip();
  if (model->explanatory_string_id() != 0) {
    state->explanatory_string =
        l10n_util::GetStringUTF16(model->explanatory_string_id());
  }
  if (model->AccessibilityAnnouncementStringId() != 0) {
    state->accessibility_string =
        l10n_util::GetStringUTF16(model->AccessibilityAnnouncementStringId());
  }
  state->should_run_animation = model->ShouldRunAnimation(web_contents);
  state->identifier = tracked_element::mojom::TrackedElementIdentifier::New(
      model->GetElementIdentifier().GetName(),
      /*secondary_identifier=*/std::string());

  return state;
}

}  // namespace

WebUIContentSettingImageControl::WebUIContentSettingImageControl(
    ContentSettingImageViewDelegate* setting_view_delegate)
    : setting_view_delegate_(setting_view_delegate) {}

WebUIContentSettingImageControl::~WebUIContentSettingImageControl() = default;

WebUIContentSettingImageControl::DeferredBubbleRequest::DeferredBubbleRequest(
    toolbar_ui_api::mojom::ContentSettingImageType type,
    base::WeakPtr<content::WebContents> web_contents,
    base::CallbackListSubscription subscription)
    : type(type),
      web_contents(std::move(web_contents)),
      subscription(std::move(subscription)) {}

WebUIContentSettingImageControl::DeferredBubbleRequest::
    ~DeferredBubbleRequest() = default;

WebUIContentSettingImageControl::DeferredBubbleRequest::DeferredBubbleRequest(
    DeferredBubbleRequest&&) = default;

void WebUIContentSettingImageControl::Init(
    WebUIToolbarControlDelegate* webui_delegate) {
  models_ = ContentSettingImageModel::GenerateContentSettingImageModels();
  webui_delegate_ = webui_delegate;
}

void WebUIContentSettingImageControl::InitForTesting(
    std::vector<std::unique_ptr<ContentSettingImageModel>> models,
    WebUIToolbarControlDelegate* webui_delegate) {
  models_ = std::move(models);
  webui_delegate_ = webui_delegate;
}

bool WebUIContentSettingImageControl::UpdatePermissionDashboard(
    PermissionDashboardController* permission_dashboard_controller) {
  if (!permission_dashboard_controller) {
    return false;
  }

  bool permission_dashboard_changed = false;
  bool dashboard_updated = false;

  // Prioritize Media Stream (kMediaStream) over Sensors (kSensors) by selecting
  // the first visible model, matching `LocationBarView`.
  if (ContentSettingImageModel::IsLeftHandSideIndicatorEnabled(
          ImageType::kMediaStream)) {
    if (ContentSettingImageModel* media_stream_model =
            GetModel(ImageType::kMediaStream)) {
      permission_dashboard_changed |=
          permission_dashboard_controller->Update(media_stream_model);
      dashboard_updated = media_stream_model->is_visible();
    }
  }

  if (!dashboard_updated &&
      ContentSettingImageModel::IsLeftHandSideIndicatorEnabled(
          ImageType::kSensors)) {
    if (ContentSettingImageModel* sensors_model =
            GetModel(ImageType::kSensors)) {
      permission_dashboard_changed |=
          permission_dashboard_controller->Update(sensors_model);
    }
  }

  return permission_dashboard_changed;
}

std::vector<toolbar_ui_api::mojom::ContentSettingImageStatePtr>
WebUIContentSettingImageControl::ProcessContentSettingState(
    content::WebContents* web_contents) {
  if (pending_bubble_ && pending_bubble_->web_contents.get() != web_contents) {
    pending_bubble_.reset();
  }

  std::vector<toolbar_ui_api::mojom::ContentSettingImageStatePtr> state;
  if (!web_contents || label_expanded_web_contents_.get() != web_contents) {
    label_expanded_types_.clear();
    label_expanded_web_contents_ =
        web_contents ? web_contents->GetWeakPtr() : nullptr;
  }
  if (!web_contents) {
    return state;
  }

  for (auto& model : models_) {
    // Activity indicators (camera, mic and sensors) are drawn on the left side
    // of the location bar by the Permissions Dashboard while the corresponding
    // feature is enabled, so they must not also appear as right-hand-side
    // content setting images. The model is still updated, because the dashboard
    // reads it.
    if (ContentSettingImageModel::IsLeftHandSideIndicatorEnabled(
            model->image_type())) {
      model->Update(setting_view_delegate_->ShouldHideContentSettingImage()
                        ? nullptr
                        : web_contents);
      continue;
    }

    auto image_state = GetImageStateForModel(
        model.get(), setting_view_delegate_.get(), web_contents);
    if (image_state) {
      const bool model_wants_keep_expanded =
          model->explanatory_string_id() != 0 &&
          model->should_keep_label_expanded();
      const bool should_run_animation = image_state->should_run_animation;
      // Keep the label expanded across subsequent updates on the same tab until
      // it should no longer stay expanded, is hidden, or the tab changes
      // (matching `ContentSettingImageView::Update()`).
      if (should_run_animation && model_wants_keep_expanded) {
        label_expanded_types_.insert(model->image_type());
        image_state->should_keep_label_expanded = true;
      } else if (!model_wants_keep_expanded) {
        label_expanded_types_.erase(model->image_type());
        image_state->should_keep_label_expanded = false;
      } else {
        image_state->should_keep_label_expanded =
            label_expanded_types_.contains(model->image_type());
      }

      // After gathering the state, we need to notify the model that it's been
      // shown / notified so it doesn't repeat itself in the next update.
      if (model->ShouldNotifyAccessibility(web_contents)) {
        auto name = l10n_util::GetStringUTF16(
            model->AccessibilityAnnouncementStringId());

        if (webui_delegate_) {
          webui_delegate_->AnnounceAlert(l10n_util::GetStringFUTF16(
              IDS_A11Y_INDICATORS_ANNOUNCEMENT, name,
              l10n_util::GetStringUTF16(IDS_A11Y_OMNIBOX_CHIP_HINT)));
        }

        model->AccessibilityWasNotified(web_contents);
      }
      if (model->ShouldAutoOpenBubble(web_contents)) {
        auto result = ShowContentSettingsBubbleImpl(model->image_type());
        CHECK(result.has_value()) << result.error()->message;
        model->SetBubbleWasAutoOpened(web_contents);
      } else if (pending_bubble_ &&
                 pending_bubble_->type == model->image_type() &&
                 pending_bubble_->web_contents.get() == web_contents) {
        pending_bubble_.reset();
      }
      if (model->ShouldRunAnimation(web_contents)) {
        int string_id = model->explanatory_string_id();
        if (string_id && webui_delegate_) {
          // Mimics IconLabelBubbleView::AnimateIn(), which announces the text
          // it's animating in addition to standard accessibility announcements.
          webui_delegate_->AnnounceAlert(l10n_util::GetStringUTF16(string_id));
        }
        // We set the animation as "ran" immediately upon generating the initial
        // update payload for the WebUI, matching ContentSettingImageView. WebUI
        // handles its own collapse timer locally, so C++ does not need to wait
        // for a completion callback. Marking it here prevents the icon from
        // reanimating when switching tabs (where the WebUI DOM element and its
        // local state get destroyed and recreated) and prevents subsequent C++
        // updates from triggering duplicate screen reader alerts.
        //
        // Note: Because WebUI renders visible icons via `repeat()`, switching
        // to a tab without the icon destroys the DOM element and terminates the
        // animation (upon switching back, only the static icon is shown). If
        // switching to a tab that also has the same icon, the DOM element is
        // reused and the animation continues on the new tab (same as Views).
        model->SetAnimationHasRun(web_contents);
      }

      state.push_back(std::move(image_state));
    } else {
      label_expanded_types_.erase(model->image_type());
      if (last_tracked_bubble_type_ == model->image_type()) {
        bubble_reopen_suppressor_.Close();
      }
      if (pending_bubble_ && pending_bubble_->type == model->image_type() &&
          pending_bubble_->web_contents.get() == web_contents) {
        pending_bubble_.reset();
      }
    }
  }

  return state;
}

ContentSettingImageModel* WebUIContentSettingImageControl::GetModel(
    ImageType type) const {
  auto it =
      std::ranges::find(models_, type, &ContentSettingImageModel::image_type);
  return it != models_.end() ? it->get() : nullptr;
}

void WebUIContentSettingImageControl::OnContentSettingImagePointerDown(
    ImageType type) {
  // Only suppress the click if the mouse press occurred on the exact same chip
  // that corresponds to the observed bubble. Clicking a different chip should
  // legitimately open a new bubble, even if another one just closed.
  if (last_tracked_bubble_type_ == type) {
    bubble_reopen_suppressor_.OnMousePressed();
  }
}

void WebUIContentSettingImageControl::ShowContentSettingsBubble(
    ImageType type,
    bool is_pointer_interaction,
    toolbar_ui_api::mojom::ToolbarUIService::ShowContentSettingsBubbleCallback
        callback) {
  bool should_suppress = bubble_reopen_suppressor_.ShouldSuppressBubbleShow(
      is_pointer_interaction);

  if (should_suppress) {
    std::move(callback).Run(std::monostate());
    return;
  }
  std::move(callback).Run(ShowContentSettingsBubbleImpl(type));
}

bool WebUIContentSettingImageControl::IsBubbleShowing() const {
  return bubble_reopen_suppressor_.IsShowing();
}

base::expected<std::monostate, mojo_base::mojom::ErrorPtr>
WebUIContentSettingImageControl::ShowContentSettingsBubbleImpl(ImageType type) {
  content::WebContents* web_contents =
      setting_view_delegate_->GetContentSettingWebContents();
  if (!web_contents) {
    return std::monostate();
  }

  ContentSettingImageModel* model = GetModel(type);

  if (!model) {
    return base::unexpected(Error::New(
        Code::kFailedPrecondition,
        base::StringPrintf("WebUIContentSettingImageControl: cannot create "
                           "bubble for non-existent icon for type: %d",
                           static_cast<int32_t>(type))));
  }

  std::unique_ptr<ContentSettingBubbleModel> bubble_model =
      model->CreateBubbleModel(
          setting_view_delegate_->GetContentSettingBubbleModelDelegate(),
          web_contents);
  if (!bubble_model) {
    // The state backing the icon is gone, so there is nothing to display. Not
    // an error.
    return std::monostate();
  }

  // Create and show the bubble contents.
  BrowserWindowInterface* browser =
      webui::GetBrowserWindowInterface(web_contents);
  if (!browser) {
    // The window may be shutting down, so not an error.
    return std::monostate();
  }
  // TODO: crbug.com/500069767 - When we support multiple window types, change
  // this from hard-coded to something that get the right anchor for the
  // current window type.
  ui::TrackedElement* const location_bar_element =
      BrowserElements::From(browser)->GetElement(kLocationBarElementId);
  if (!location_bar_element) {
    pending_bubble_.emplace(
        type, web_contents->GetWeakPtr(),
        ui::ElementTracker::GetElementTracker()->AddElementShownCallback(
            kLocationBarElementId, BrowserElements::From(browser)->GetContext(),
            base::BindRepeating(&WebUIContentSettingImageControl::
                                    OnDeferredLocationBarElementShownForBubble,
                                weak_factory_.GetWeakPtr())));
    return std::monostate();
  }

  pending_bubble_.reset();
  views::BubbleAnchor anchor(location_bar_element);

  auto bubble_contents = std::make_unique<ContentSettingBubbleContents>(
      std::move(bubble_model), web_contents, anchor,
      views::BubbleBorder::TOP_RIGHT);
  bubble_contents->SetHighlightedElement(model->GetElementIdentifier());

  ContentSettingBubbleContents* bubble_contents_ptr = bubble_contents.get();
  views::Widget* bubble_widget =
      views::BubbleDialogDelegateView::CreateBubble(std::move(bubble_contents));
  if (bubble_widget) {
    if (views::BubbleFrameView* const frame_view =
            bubble_contents_ptr->GetBubbleFrameView()) {
      if (views::Label* title_label = frame_view->default_title()) {
        title_label->SetTextStyle(views::style::STYLE_HEADLINE_4);
        title_label->SetEnabledColor(kColorActivityIndicatorForeground);
      }
    }
    bubble_reopen_suppressor_.Observe(bubble_widget);
    last_tracked_bubble_type_ = type;
    bubble_widget->Show();
  }

  return std::monostate();
}

void WebUIContentSettingImageControl::
    OnDeferredLocationBarElementShownForBubble(ui::TrackedElement* element) {
  if (!pending_bubble_.has_value()) {
    return;
  }
  const ImageType type = pending_bubble_->type;
  const content::WebContents* web_contents =
      pending_bubble_->web_contents.get();
  pending_bubble_.reset();

  content::WebContents* current_web_contents =
      setting_view_delegate_->GetContentSettingWebContents();
  if (!current_web_contents || current_web_contents != web_contents) {
    return;
  }

  std::ignore = ShowContentSettingsBubbleImpl(type);
}

bool WebUIContentSettingImageControl::TestPressed(size_t index) {
  if (!IsContentSettingImageVisible(index)) {
    return false;
  }
  auto result = ShowContentSettingsBubbleImpl(models_[index]->image_type());
  return result.has_value();
}

bool WebUIContentSettingImageControl::IsBubbleShowing(size_t index) const {
  if (index >= models_.size()) {
    return false;
  }
  return IsBubbleShowing() &&
         last_tracked_bubble_type_ == models_[index]->image_type();
}

bool WebUIContentSettingImageControl::IsContentSettingImageVisible(
    size_t index) const {
  return index < models_.size() && models_[index]->is_visible();
}

views::Widget* WebUIContentSettingImageControl::GetBubbleWidget(size_t index) {
  if (!IsBubbleShowing(index)) {
    return nullptr;
  }
  return bubble_reopen_suppressor_.GetWidget();
}

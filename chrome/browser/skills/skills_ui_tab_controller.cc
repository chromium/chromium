// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/skills/skills_ui_tab_controller.h"

#include <utility>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "chrome/browser/glic/browser_ui/glic_modal.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_passkeys.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/skills/skills_glic_mojom_util.h"
#include "chrome/browser/skills/skills_service_factory.h"
#include "chrome/browser/skills/skills_ui_window_controller.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/webui/skills/skills_dialog_delegate.h"
#include "chrome/browser/ui/webui/skills/skills_ui.h"
#include "chrome/common/webui_url_constants.h"
#include "components/skills/features.h"
#include "components/skills/public/skill.h"
#include "components/skills/public/skill.mojom.h"
#include "components/skills/public/skills_metrics.h"
#include "components/skills/public/skills_service.h"
#include "components/sync/protocol/skill_specifics.pb.h"
#include "components/tabs/public/tab_interface.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"

namespace {

// Width and height constants for the Skills creation/editing dialog.
constexpr int kWebViewWidth = 512;
constexpr int kWebViewMinHeight = 527;
constexpr int kWebViewMaxHeight = 601;  // Extra space needed for errors and
                                        // multi-line user account info.
constexpr int kWebViewMinHeight2 = 200;
constexpr int kWebViewMaxHeight2 = 710;  // Extra space needed for errors and
                                         // multi-line user account info.

gfx::Size GetWebViewMinSize() {
  const int min_height =
      base::FeatureList::IsEnabled(features::kSkillsWebViewV2Enabled)
          ? kWebViewMinHeight2
          : kWebViewMinHeight;
  return gfx::Size(kWebViewWidth, min_height);
}

gfx::Size GetWebViewMaxSize() {
  const int max_height =
      base::FeatureList::IsEnabled(features::kSkillsWebViewV2Enabled)
          ? kWebViewMaxHeight2
          : kWebViewMaxHeight;
  return gfx::Size(kWebViewWidth, max_height);
}

}  // namespace

namespace skills {

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(SkillsUiTabController,
                                      kSkillsDialogElementId);

SkillsUiTabController::SkillsUiTabController(tabs::TabInterface& tab)
    : SkillsUiTabControllerInterface(tab), tab_(tab) {
  will_detach_subscription_ = tab.RegisterWillDetach(base::BindRepeating(
      &SkillsUiTabController::OnTabWillDetach, base::Unretained(this)));
}

SkillsUiTabController::~SkillsUiTabController() {
  OnDialogClosing();
}

void SkillsUiTabController::OnTabWillDetach(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  // Synchronously close the modal on 'kDelete' while the tab's UI
  // scaffolding is still valid. This prevents re-entrancy crashes during tab
  // closure.
  if (reason == tabs::TabInterface::DetachReason::kDelete) {
    OnDialogClosing();
  }
}

void SkillsUiTabController::ShowDialog(Skill skill,
                                       SkillsDialogEntryPoint entrypoint,
                                       mojom::SkillsDialogType dialog_type,
                                       std::unique_ptr<glic::Target> target) {
  if (dialog_modal_) {
    dialog_modal_->Activate();
    return;
  }
  if (!tab_->CanShowModalUI()) {
    return;
  }

  GURL dialog_url =
      skills::AppendOpenStartTime(GURL(std::string(chrome::kChromeUISkillsURL) +
                                       chrome::kChromeUISkillsDialogPath));

  glic::GlicModal::Params params;
  params.content_url = dialog_url;
  params.element_identifier = kSkillsDialogElementId;
  params.close_on_navigate = true;
  params.min_size = GetWebViewMinSize();
  params.max_size = GetWebViewMaxSize();
  params.initial_size = params.min_size;
  params.size_to_content = true;

  params.on_webui_created = base::BindOnce(
      [](base::WeakPtr<SkillsUiTabController> controller, Skill skill_param,
         SkillsDialogEntryPoint entrypoint_param,
         mojom::SkillsDialogType dialog_type_param, content::WebUI* web_ui) {
        if (!controller || !web_ui) {
          return;
        }
        if (auto* skills_ui =
                web_ui->GetController()->GetAs<skills::SkillsUI>()) {
          skills_ui->InitializeDialog(std::move(controller),
                                      std::move(skill_param), entrypoint_param,
                                      dialog_type_param);
        }
        if (!base::FeatureList::IsEnabled(features::kSkillsWebViewV2Enabled)) {
          content::WebContents* dialog_contents = web_ui->GetWebContents();
          zoom::ZoomController::CreateForWebContents(dialog_contents);
          zoom::ZoomController::FromWebContents(dialog_contents)
              ->SetZoomMode(zoom::ZoomController::ZOOM_MODE_DISABLED);
        }
      },
      weak_ptr_factory_.GetWeakPtr(), skill, entrypoint, dialog_type);

  params.on_closed = base::BindOnce(&SkillsUiTabController::OnDialogClosing,
                                    weak_ptr_factory_.GetWeakPtr());

  dialog_modal_ = glic::GlicModal::Show(*tab_, std::move(params));
  if (!dialog_modal_) {
    return;
  }

  // TODO(crbug.com/477385216): Update to use an enum for creation mode.
  RecordSkillsDialogAction(SkillsDialogAction::kOpened, entrypoint,
                           /*is_edit_mode=*/IsEditMode(&skill));
  current_skill_ = std::move(skill);
  target_ = std::move(target);
}

void SkillsUiTabController::OnDialogClosing() {
  if (!dialog_modal_) {
    return;
  }
  dialog_modal_.reset();
  current_skill_.reset();
  if (on_dialog_closed_callback_for_testing_) {
    std::move(on_dialog_closed_callback_for_testing_).Run();
  }
}

void SkillsUiTabController::CloseDialog() {
  if (!dialog_modal_) {
    return;
  }
  dialog_modal_->Close();
}

BrowserWindowInterface* SkillsUiTabController::GetBrowserWindowInterface() {
  return tab_->GetBrowserWindowInterface();
}

void SkillsUiTabController::OnSkillSaved(const std::string& skill_id) {
  OnSkillSaved(skill_id, "", "");
}

void SkillsUiTabController::OnSkillSaved(const std::string& skill_id,
                                         const std::string& skill_name,
                                         const std::string& skill_icon) {
  if (auto* window_interface = tab_->GetBrowserWindowInterface()) {
    // Delegate the global toast action to the Window Controller.
    if (auto* window_controller =
            SkillsUiWindowController::From(window_interface)) {
      bool is_skills_page =
          tab_->GetContents()->GetVisibleURL().spec().starts_with(
              chrome::kChromeUISkillsURL);
      if (is_skills_page || skill_id.empty()) {
        window_controller->ShowToast(ToastId::kSkillSavedWithoutInvokeButton);
      } else {
        window_controller->StoreLastSavedSkillMetadata(skill_id, skill_name,
                                                       skill_icon);
        window_controller->ShowToast(ToastId::kSkillSaved);
      }
    }
  }
}

void SkillsUiTabController::OnSkillDeleted(const std::string& skill_id) {
  OnSkillDeleted(skill_id, base::NullCallback());
}

void SkillsUiTabController::OnSkillDeleted(
    const std::string& skill_id,
    base::OnceCallback<void(bool)> callback) {
  if (auto* window_interface = tab_->GetBrowserWindowInterface()) {
    // Delegate the global toast action to the Window Controller.
    if (auto* window_controller =
            SkillsUiWindowController::From(window_interface)) {
      if (callback) {
        window_controller->ShowToast(ToastId::kSkillDeleted, skill_id,
                                     std::move(callback));
      } else {
        window_controller->OnSkillDeleted(skill_id);
      }
    }
  }
}

void SkillsUiTabController::InvokeSkill(std::string_view skill_id) {
  InvokeSkill(skill_id, "", "", /*auto_submit=*/true);
}

bool SkillsUiTabController::IsShowing() const {
  return dialog_modal_ != nullptr;
}

void SkillsUiTabController::SetTargetForTesting(
    std::unique_ptr<glic::Target> target) {
  target_ = std::move(target);
}

Profile* SkillsUiTabController::GetProfile() {
  content::WebContents* contents = tab_->GetContents();
  if (!contents) {
    return nullptr;
  }
  return Profile::FromBrowserContext(contents->GetBrowserContext());
}

void SkillsUiTabController::InvokeSkill(std::string_view skill_id,
                                        std::string_view skill_name,
                                        std::string_view skill_icon,
                                        bool auto_submit) {
  if (!SkillsServiceFactory::IsSkillsEnabledForProfile(GetProfile())) {
    return;
  }

  last_invoked_skill_id_for_testing_ = skill_id;

  const skills::Skill* skill = nullptr;
  if (!base::FeatureList::IsEnabled(features::kSkillsWebViewV2Enabled)) {
    skill = GetSkill(skill_id);

    if (!skill) {
      // TODO(https://crbug.com/475549806): provide user feedback.
      RecordSkillsInvokeResult(SkillsInvokeResult::kSkillNotFound);
      return;
    }

    RecordSkillsInvokeResult(SkillsInvokeResult::kSuccess);
    switch (skill->source) {
      case sync_pb::SkillSource::SKILL_SOURCE_FIRST_PARTY:
        RecordSkillsInvokeAction(SkillsInvokeAction::kFirstParty);
        break;
      case sync_pb::SkillSource::SKILL_SOURCE_USER_CREATED:
        RecordSkillsInvokeAction(SkillsInvokeAction::kUserCreated);
        break;
      case sync_pb::SkillSource::SKILL_SOURCE_DERIVED_FROM_FIRST_PARTY:
        RecordSkillsInvokeAction(SkillsInvokeAction::kDerivedFromFirstParty);
        break;
      case sync_pb::SkillSource::SKILL_SOURCE_ENTERPRISE:
        RecordSkillsInvokeAction(SkillsInvokeAction::kEnterprise);
        break;
      case sync_pb::SkillSource::SKILL_SOURCE_DERIVED_FROM_ENTERPRISE:
        RecordSkillsInvokeAction(SkillsInvokeAction::kDerivedFromEnterprise);
        break;
      // This is an edge case. It occurs when there is an update that introduces
      // a new SkillSource, but the user is using an older version of Chrome
      // that isn't updated to support the new SkillSource.
      case sync_pb::SkillSource::SKILL_SOURCE_UNKNOWN:
        RecordSkillsInvokeAction(SkillsInvokeAction::kUnknown);
        break;
    }
  }

  if (auto* service = GetGlicService()) {
    glic::GlicInvokeOptions options(
        glic::Target(tab_.get(), glic::DefaultConversation()),
        glic::mojom::InvocationSource::kSkills);
    // For v2, the skill would not exist.
    if (skill) {
      options.prompts.push_back(skill->prompt);
    }
    // TODO(b/537830140): Remove this field entirely once we settled on the new
    // struct and old web clients are updated.
    options.skill_id = std::string(skill_id);

    auto mojo_skills_payload = glic::mojom::SkillsPayload::New();
    mojo_skills_payload->skill_id = std::string(skill_id);
    // Pass in extra items for skills v2.
    if (base::FeatureList::IsEnabled(features::kSkillsWebViewV2Enabled)) {
      // We know these exist in V2, because they are mandatory in the page
      // handler.
      mojo_skills_payload->skill_name = std::string(skill_name);
      mojo_skills_payload->skill_icon = std::string(skill_icon);
    }
    options.source_or_payload =
        glic::mojom::InvocationPayload::NewSkillsPayload(
            std::move(mojo_skills_payload));

    if (!base::FeatureList::IsEnabled(features::kSkillsWebViewV2Enabled) &&
        target_) {
      // For v1, copy target. For v2, default to DefaultConversation.
      options.target = std::move(*target_);
    }
    target_.reset();
    if (auto_submit) {
      service->InvokeWithAutoSubmit(
          glic::InvokeWithAutoSubmitPasskeyProvider::GetPassKey(),
          std::move(options));
    } else {
      service->Invoke(std::move(options));
    }
  }
}

void SkillsUiTabController::SendPrompt(std::string_view prompt,
                                       bool new_conversation) {
  if (auto* service = GetGlicService()) {
    glic::GlicInvokeOptions options(
        new_conversation
            ? glic::Target(tab_.get(), glic::NewConversation())
            : glic::Target(tab_.get(), glic::DefaultConversation()),
        glic::mojom::InvocationSource::kSkills);
    options.prompts.emplace_back(prompt);
    const bool is_skills_page =
        tab_->GetURL().spec().starts_with(chrome::kChromeUISkillsURL);
    options.pin_on_bind = !is_skills_page;
    if (!new_conversation && target_) {
      options.target = std::move(*target_);
    }
    target_.reset();
    service->InvokeWithAutoSubmit(
        glic::InvokeWithAutoSubmitPasskeyProvider::GetPassKey(),
        std::move(options));
  }
}

glic::GlicKeyedService* SkillsUiTabController::GetGlicService() {
  content::WebContents* contents = tab_->GetContents();
  if (!contents) {
    return nullptr;
  }
  return glic::GlicKeyedServiceFactory::GetGlicKeyedService(
      contents->GetBrowserContext());
}

const skills::Skill* SkillsUiTabController::GetSkill(
    std::string_view skill_id) {
  content::WebContents* contents = tab_->GetContents();
  if (!contents) {
    return nullptr;
  }

  Profile* profile = Profile::FromBrowserContext(contents->GetBrowserContext());
  auto* service = skills::SkillsServiceFactory::GetForProfile(profile);
  return service ? service->GetSkillById(skill_id) : nullptr;
}

}  // namespace skills

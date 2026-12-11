// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/cocoa/renderer_context_menu/render_view_context_menu_mac.h"

#include <utility>

#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/mac/mac_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "base/strings/sys_string_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/spellchecker/spellcheck_factory.h"
#include "chrome/browser/spellchecker/spellcheck_service.h"
#include "chrome/grit/generated_resources.h"
#include "components/permissions/permission_request_manager.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/permission_controller_delegate.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/context_menu_data/context_menu_data.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/resources/grit/ui_resources.h"
#include "ui/strings/grit/ui_strings.h"

namespace {

std::u16string GetUserAddedWord(content::BrowserContext* browser_context,
                                const std::u16string& selection_text) {
  std::u16string trimmed_text = std::u16string(
      base::TrimWhitespace(selection_text, base::TrimPositions::TRIM_ALL));
  if (trimmed_text.empty()) {
    return std::u16string();
  }

  SpellcheckService* spellcheck_service =
      SpellcheckServiceFactory::GetForContext(browser_context);
  if (!spellcheck_service) {
    return std::u16string();
  }

  bool is_user_added_word =
      spellcheck_platform::IsUserAddedWord(
          spellcheck_service->platform_spell_checker(), trimmed_text) ||
      spellcheck_service->GetCustomDictionary()->HasWord(
          base::UTF16ToUTF8(trimmed_text));
  if (is_user_added_word) {
    return trimmed_text;
  }

  return std::u16string();
}

}  // namespace

class RenderViewContextMenuMac::PermissionPromptObserver
    : public permissions::PermissionRequestManager::Observer {
 public:
  // `parent` must be non-null and outlive this observer.
  PermissionPromptObserver(RenderViewContextMenuMac* parent,
                           content::WebContents* web_contents)
      : parent_(CHECK_DEREF(parent)) {
    if (web_contents) {
      if (auto* permission_request_manager =
              permissions::PermissionRequestManager::FromWebContents(
                  web_contents->GetOutermostWebContents())) {
        observation_.Observe(permission_request_manager);
      }
    }
  }

  PermissionPromptObserver(const PermissionPromptObserver&) = delete;
  PermissionPromptObserver& operator=(const PermissionPromptObserver&) = delete;

  ~PermissionPromptObserver() override = default;

  // permissions::PermissionRequestManager::Observer:
  void OnTabActiveChanged(bool is_active) override {
    if (!is_active) {
      // NOTE: Cancel() may synchronously destroy `this`.
      parent_->Cancel();
    }
  }

  void OnPromptAdded() override {
    // NOTE: Cancel() may synchronously destroy `this`.
    parent_->Cancel();
  }

  void OnPermissionRequestManagerDestructed() override { observation_.Reset(); }

 private:
  const raw_ref<RenderViewContextMenuMac> parent_;
  base::ScopedObservation<permissions::PermissionRequestManager,
                          permissions::PermissionRequestManager::Observer>
      observation_{this};
};

// macOS implementation of the ToolkitDelegate.
// This simply (re)delegates calls to RVContextMenuMac.
class ToolkitDelegateMacCocoa : public RenderViewContextMenu::ToolkitDelegate {
 public:
  explicit ToolkitDelegateMacCocoa(RenderViewContextMenuMac* context_menu)
      : context_menu_(context_menu) {}

  ToolkitDelegateMacCocoa(const ToolkitDelegateMacCocoa&) = delete;
  ToolkitDelegateMacCocoa& operator=(const ToolkitDelegateMacCocoa&) = delete;

  ~ToolkitDelegateMacCocoa() override {}

 private:
  // ToolkitDelegate:
  void Init(ui::SimpleMenuModel* menu_model) override {
    context_menu_->InitToolkitMenu();
  }

  void Cancel() override { context_menu_->CancelToolkitMenu(); }

  void UpdateMenuItem(int command_id,
                      bool enabled,
                      bool hidden,
                      const std::u16string& title) override {
    context_menu_->UpdateToolkitMenuItem(command_id, enabled, hidden, title);
  }

  raw_ptr<RenderViewContextMenuMac> context_menu_;
};

RenderViewContextMenuMac::RenderViewContextMenuMac(
    content::RenderFrameHost& render_frame_host,
    const content::ContextMenuParams& params,
    bool is_paste_enabled,
    bool is_paste_and_match_style_enabled)
    : RenderViewContextMenu(render_frame_host,
                            params,
                            is_paste_enabled,
                            is_paste_and_match_style_enabled),
      text_services_context_menu_(this),
      web_contents_(source_web_contents_ ? source_web_contents_->GetWeakPtr()
                                         : nullptr) {
  user_added_word_ = GetUserAddedWord(browser_context_, params_.selection_text);
  auto delegate = std::make_unique<ToolkitDelegateMacCocoa>(this);
  set_toolkit_delegate(std::move(delegate));
}

RenderViewContextMenuMac::~RenderViewContextMenuMac() = default;

void RenderViewContextMenuMac::MenuClosed(ui::SimpleMenuModel* source) {
  if (source == &menu_model_) {
    StopObservingPermissionPrompts();
  }
  RenderViewContextMenu::MenuClosed(source);
}

content::WebContents* RenderViewContextMenuMac::ResolveWebContents() {
  if (content::WebContents* web_contents =
          content::WebContents::FromRenderFrameHost(GetRenderFrameHost())) {
    return web_contents;
  }
  return web_contents_.get();
}

bool RenderViewContextMenuMac::HasActivePermissionPrompt() const {
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(GetRenderFrameHost());
  if (!web_contents) {
    web_contents = web_contents_.get();
  }
  if (!web_contents) {
    // Fail closed if the WebContents can no longer be resolved.
    return true;
  }
  content::WebContents* outermost_web_contents =
      web_contents->GetOutermostWebContents();
  content::PermissionControllerDelegate* delegate =
      outermost_web_contents->GetBrowserContext()
          ->GetPermissionControllerDelegate();
  if (!delegate) {
    return false;
  }
  return delegate->GetExclusionAreaBoundsInScreen(outermost_web_contents)
      .has_value();
}

void RenderViewContextMenuMac::StartObservingPermissionPrompts() {
  permission_prompt_observer_ =
      std::make_unique<PermissionPromptObserver>(this, ResolveWebContents());
}

base::ScopedClosureRunner
RenderViewContextMenuMac::StartObservingPermissionPromptsScoped() {
  StartObservingPermissionPrompts();
  return base::ScopedClosureRunner(
      base::BindOnce(&RenderViewContextMenuMac::StopObservingPermissionPrompts,
                     weak_ptr_factory_.GetWeakPtr()));
}

void RenderViewContextMenuMac::StopObservingPermissionPrompts() {
  permission_prompt_observer_.reset();
}

bool RenderViewContextMenuMac::ExecPlatformCommand(int command_id,
                                                   int event_flags) {
  switch (command_id) {
    case IDC_CONTENT_CONTEXT_LOOK_UP:
      LookUpInDictionary();
      return true;
    case IDC_SPELLCHECK_REMOVE_FROM_DICTIONARY:
      RemoveFromDictionary();
      return true;
    default:
      return false;
  }
}

bool RenderViewContextMenuMac::IsCommandIdChecked(int command_id) const {
  if (text_services_context_menu_.SupportsCommand(command_id)) {
    return text_services_context_menu_.IsCommandIdChecked(command_id);
  }

  if (command_id == IDC_CONTENT_CONTEXT_LOOK_UP ||
      command_id == IDC_SPELLCHECK_REMOVE_FROM_DICTIONARY) {
    return false;
  }

  return RenderViewContextMenu::IsCommandIdChecked(command_id);
}

bool RenderViewContextMenuMac::IsCommandIdEnabled(int command_id) const {
  if (text_services_context_menu_.SupportsCommand(command_id)) {
    return text_services_context_menu_.IsCommandIdEnabled(command_id);
  }

  switch (command_id) {
    case IDC_CONTENT_CONTEXT_LOOK_UP:
      return true;
    case IDC_SPELLCHECK_REMOVE_FROM_DICTIONARY:
      return !user_added_word_.empty();
    default:
      return RenderViewContextMenu::IsCommandIdEnabled(command_id);
  }
}

std::u16string_view RenderViewContextMenuMac::GetSelectedText() const {
  return params_.selection_text;
}

bool RenderViewContextMenuMac::IsTextDirectionEnabled(
    base::i18n::TextDirection direction) const {
  return ParamsForTextDirection(direction) &
         blink::ContextMenuData::kCheckableMenuItemEnabled;
}

bool RenderViewContextMenuMac::IsTextDirectionChecked(
    base::i18n::TextDirection direction) const {
  return ParamsForTextDirection(direction) &
         blink::ContextMenuData::kCheckableMenuItemChecked;
}

void RenderViewContextMenuMac::UpdateTextDirection(
    base::i18n::TextDirection direction) {
  // TODO(crbug.com/588530929): CHECK-exclusion: Convert to a CHECK once we are confident it won't
  // be triggered.
  DCHECK_NE(direction, base::i18n::UNKNOWN_DIRECTION);

  int command_id = IDC_WRITING_DIRECTION_LTR;
  if (direction == base::i18n::RIGHT_TO_LEFT) {
    command_id = IDC_WRITING_DIRECTION_RTL;
  }

  // Note: we get the local render frame host so that the writing mode settings
  // changes apply to the correct frame. See crbug.com/40149229 for a
  // description of what happens if we use the outermost frame.
  content::RenderFrameHost* rfh = GetRenderFrameHost();
  // It's possible that the frame drops out from under us or loses focus while
  // the context menu is open. In this case, we'll not perform the action, but
  // still record metrics.
  if (rfh && CanSendEditCommandToSourceFrame()) {
    rfh->GetRenderWidgetHost()->UpdateTextDirection(direction);
    rfh->GetRenderWidgetHost()->NotifyTextDirection();
  }

  RenderViewContextMenu::RecordUsedItem(command_id);
}

void RenderViewContextMenuMac::AppendPlatformEditableItems() {
  text_services_context_menu_.AppendEditableItems(&menu_model_);
}

void RenderViewContextMenuMac::InitToolkitMenu() {
  if (params_.form_control_type ==
      blink::mojom::FormControlType::kInputPassword) {
    return;
  }

  if (!params_.selection_text.empty() && params_.link_url.is_empty()) {
    // In case the user has selected a word that triggers spelling suggestions,
    // show the dictionary lookup under the group that contains the command to
    // “Add to Dictionary” or “Remove from Dictionary”.
    const std::optional<size_t> index_opt =
        menu_model_.GetIndexOfCommandId(IDC_SPELLCHECK_ADD_TO_DICTIONARY);
    size_t index = index_opt.value_or(0);
    if (index_opt.has_value()) {
      while (menu_model_.GetTypeAt(index) != ui::MenuModel::TYPE_SEPARATOR) {
        index++;
      }
      ++index;  // Place it below the separator.
    }

    if (!user_added_word_.empty() && params_.misspelled_word.empty()) {
      menu_model_.InsertItemAt(index++, IDC_SPELLCHECK_REMOVE_FROM_DICTIONARY,
                               l10n_util::GetStringUTF16(
                                   IDS_CONTENT_CONTEXT_REMOVE_FROM_DICTIONARY));
    }

    std::u16string printable_selection_text = PrintableSelectionText();
    EscapeAmpersands(&printable_selection_text);
    menu_model_.InsertItemAt(
        index++, IDC_CONTENT_CONTEXT_LOOK_UP,
        l10n_util::GetStringFUTF16(IDS_CONTENT_CONTEXT_LOOK_UP,
                                   printable_selection_text));
    menu_model_.InsertSeparatorAt(index++, ui::NORMAL_SEPARATOR);
  }

  if (!params_.selection_text.empty()) {
    text_services_context_menu_.AppendToContextMenu(&menu_model_);
  }
}

void RenderViewContextMenuMac::LookUpInDictionary() {
  content::RenderFrameHost* rfh = GetRenderFrameHost();
  // The frame may have been deleted while the context menu was open.
  if (!rfh) {
    return;
  }

  content::RenderWidgetHostView* view = rfh->GetRenderWidgetHost()->GetView();
  if (view) {
    view->ShowDefinitionForSelection();
  }
}

void RenderViewContextMenuMac::RemoveFromDictionary() {
  SpellcheckService* spellcheck =
      SpellcheckServiceFactory::GetForContext(browser_context_);
  if (!spellcheck) {
    return;
  }

  spellcheck->GetCustomDictionary()->RemoveWord(
      base::UTF16ToUTF8(user_added_word_));
  spellcheck_platform::RemoveWord(spellcheck->platform_spell_checker(),
                                  user_added_word_);
}

int RenderViewContextMenuMac::ParamsForTextDirection(
    base::i18n::TextDirection direction) const {
  switch (direction) {
    case base::i18n::UNKNOWN_DIRECTION:
      return params_.writing_direction_default;
    case base::i18n::RIGHT_TO_LEFT:
      return params_.writing_direction_right_to_left;
    case base::i18n::LEFT_TO_RIGHT:
      return params_.writing_direction_left_to_right;
  }
}

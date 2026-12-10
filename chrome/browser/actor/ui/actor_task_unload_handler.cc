// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/ui/actor_task_unload_handler.h"

#include <memory>

#include "base/command_line.h"
#include "base/functional/callback_helpers.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_tab_close_skip_beforeunload_user_data.h"
#include "chrome/browser/actor/ui/actor_ui_tab_controller.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/strings/grit/ui_strings.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/widget/widget.h"

namespace actor {

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(ActorTaskTabCloseConfirmDialog, kViewId);

namespace {

class ActorTaskTabCloseConfirmDialogDelegate
    : public ::ui::DialogModelDelegate {
 public:
  ActorTaskTabCloseConfirmDialogDelegate(
      std::unique_ptr<tabs::ScopedTabModalUI> scoped_tab_modal_ui,
      ActorTaskTabCloseConfirmDialog::CloseCallback callback)
      : scoped_tab_modal_ui_(std::move(scoped_tab_modal_ui)),
        callback_(std::move(callback)) {}

  void OnAccept() {
    scoped_tab_modal_ui_.reset();
    if (callback_) {
      std::move(callback_).Run(true);
    }
  }

  void OnCancel() {
    scoped_tab_modal_ui_.reset();
    if (callback_) {
      std::move(callback_).Run(false);
    }
  }

  void OnClose() {
    scoped_tab_modal_ui_.reset();
    if (callback_) {
      std::move(callback_).Run(false);
    }
  }

  base::WeakPtr<ActorTaskTabCloseConfirmDialogDelegate> AsWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  std::unique_ptr<tabs::ScopedTabModalUI> scoped_tab_modal_ui_;
  ActorTaskTabCloseConfirmDialog::CloseCallback callback_;
  base::WeakPtrFactory<ActorTaskTabCloseConfirmDialogDelegate>
      weak_ptr_factory_{this};
};

bool g_always_show_for_testing = false;
bool g_suppress_for_testing = false;

void ActivateTabIfInactive(base::WeakPtr<tabs::TabInterface> tab) {
  if (!tab || !tab->GetBrowserWindowInterface()) {
    return;
  }
  TabStripModel* tab_strip_model =
      tab->GetBrowserWindowInterface()->GetTabStripModel();
  if (tab_strip_model && tab_strip_model->GetActiveTab() != tab.get()) {
    tab_strip_model->ActivateTab(tab.get());
  }
}

}  // namespace

// static
void ActorTaskTabCloseConfirmDialog::
    SetShowAlwaysReturnsTrueForTesting(  // IN-TEST
        bool always_show) {
  g_always_show_for_testing = always_show;
}

// static
bool ActorTaskTabCloseConfirmDialog::ShouldAlwaysShowForTesting() {
  return g_always_show_for_testing;
}

// static
void ActorTaskTabCloseConfirmDialog::SetSuppressForTesting(bool suppress) {
  g_suppress_for_testing = suppress;
}

// static
bool ActorTaskTabCloseConfirmDialog::ShouldSuppressForTesting() {
  return g_suppress_for_testing;
}

// static
bool ActorTaskTabCloseConfirmDialog::ShouldShow(
    content::WebContents* web_contents) {
  // Do not create new Actor confirmation dialogs after shutdown has started.
  if (g_suppress_for_testing || browser_shutdown::HasShutdownStarted()) {
    return false;
  }
  if (!base::FeatureList::IsEnabled(features::kGlicConfirmTabClose)) {
    return false;
  }
#if !BUILDFLAG(IS_ANDROID)
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents);
  if (!tab || !tab->GetBrowserWindowInterface() ||
      !tab->GetBrowserWindowInterface()->GetProfile()) {
    return false;
  }
  if (g_always_show_for_testing ||
      base::CommandLine::ForCurrentProcess()->HasSwitch(
          "always-show-actor-unload-dialog")) {
    return true;
  }
  auto* actor_service = actor::ActorKeyedService::Get(
      tab->GetBrowserWindowInterface()->GetProfile());
  bool is_active = actor_service && actor_service->IsActiveOnTab(*tab);
  bool has_task =
      is_active && (actor_service->GetTaskFromActorSurface(
                        ActorSurfaceHandle::From(tab->GetHandle())) != nullptr);
  if (has_task) {
    return true;
  }
#endif
  return false;
}

// static
std::unique_ptr<views::Widget>
ActorTaskTabCloseConfirmDialog::ShowModalIfActuating(
    content::WebContents* web_contents,
    ActorTaskTabCloseConfirmDialog::CloseCallback callback) {
  std::unique_ptr<views::BubbleDialogModelHost> delegate =
      CreateDelegateIfActuating(web_contents, std::move(callback));
  if (!delegate) {
    return nullptr;
  }
  auto* raw_delegate = delegate.get();
  raw_delegate->SetOwnershipOfNewWidget(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET);

  std::unique_ptr<views::Widget> widget =
      constrained_window::ShowWebModalDialogViewsOwned(
          raw_delegate, web_contents,
          views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  if (widget) {
    delegate.release();
  }
  return widget;
}

// static
std::unique_ptr<views::BubbleDialogModelHost>
ActorTaskTabCloseConfirmDialog::CreateDelegateIfActuating(
    content::WebContents* web_contents,
    ActorTaskTabCloseConfirmDialog::CloseCallback callback) {
  if (!ShouldShow(web_contents)) {
    return nullptr;
  }

#if !BUILDFLAG(IS_ANDROID)
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents);
  if (!tab || !tab->GetBrowserWindowInterface() ||
      !tab->GetBrowserWindowInterface()->GetProfile()) {
    return nullptr;
  }
  auto* actor_service = actor::ActorKeyedService::Get(
      tab->GetBrowserWindowInterface()->GetProfile());

  actor::TaskId task_id;
  if (actor_service) {
    if (actor::ActorTask* task = actor_service->GetTaskFromActorSurface(
            ActorSurfaceHandle::From(tab->GetHandle()))) {
      task_id = task->id();
    }
  }

  // Activate the target tab so the dialog anchors to it. Posted because
  // activating during a TabStripModel close fails its re-entrancy check.
  // TODO(crbug.com/573292574): Remove task posting and redesign unload handler
  // functionality to meet Actor requirements without bypassing TabStripModel
  // re-entrancy checks.
  TabStripModel* tab_strip_model =
      tab->GetBrowserWindowInterface()->GetTabStripModel();
  if (tab_strip_model && tab_strip_model->GetActiveTab() != tab) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&ActivateTabIfInactive, tab->GetWeakPtr()));
  }

  auto stop_task_and_run_callback = base::BindOnce(
      [](base::WeakPtr<actor::ActorKeyedService> service, actor::TaskId id,
         base::OnceCallback<void(bool)> original_callback, bool accepted) {
        if (accepted && service && !id.is_null()) {
          service->StopTask(id,
                            actor::ActorTask::StoppedReason::kStoppedByUser);
        }
        std::move(original_callback).Run(accepted);
      },
      actor_service ? actor_service->GetWeakPtr() : nullptr, task_id,
      std::move(callback));

  return CreateDelegate(web_contents, std::move(stop_task_and_run_callback));
#else
  return nullptr;
#endif
}

// static
std::unique_ptr<views::BubbleDialogModelHost>
ActorTaskTabCloseConfirmDialog::CreateDelegate(
    content::WebContents* web_contents,
    ActorTaskTabCloseConfirmDialog::CloseCallback callback) {
  tabs::TabInterface* tab = tabs::TabInterface::GetFromContents(web_contents);
  if (!tab || !tab->CanShowModalUI()) {
    return nullptr;
  }

  auto delegate = std::make_unique<ActorTaskTabCloseConfirmDialogDelegate>(
      tab->ShowModalUI(), std::move(callback));
  auto delegate_weak_ptr = delegate->AsWeakPtr();

  auto dialog_model =
      ::ui::DialogModel::Builder(std::move(delegate))
          .SetElementIdentifier(kViewId)
          .SetTitle(
              l10n_util::GetStringUTF16(IDS_ACTOR_LEAVE_SITE_DIALOG_TITLE))
          .AddParagraph(::ui::DialogModelLabel(l10n_util::GetStringUTF16(
              IDS_ACTOR_LEAVE_SITE_DIALOG_DESCRIPTION)))
          .AddOkButton(
              base::BindOnce(&ActorTaskTabCloseConfirmDialogDelegate::OnAccept,
                             delegate_weak_ptr),
              ::ui::DialogModel::Button::Params()
                  .SetLabel(l10n_util::GetStringUTF16(
                      IDS_ACTOR_LEAVE_SITE_DIALOG_LEAVE_SITE))
                  .SetStyle(::ui::ButtonStyle::kProminent))
          .AddCancelButton(
              base::BindOnce(&ActorTaskTabCloseConfirmDialogDelegate::OnCancel,
                             delegate_weak_ptr),
              ::ui::DialogModel::Button::Params().SetLabel(
                  l10n_util::GetStringUTF16(IDS_APP_CANCEL)))
          .SetDialogDestroyingCallback(
              base::BindOnce(&ActorTaskTabCloseConfirmDialogDelegate::OnClose,
                             delegate_weak_ptr))
          .Build();

  return views::BubbleDialogModelHost::CreateModal(
      std::move(dialog_model), ::ui::mojom::ModalType::kChild);
}

ActorTaskUnloadHandler::ActorTaskUnloadHandler() = default;

ActorTaskUnloadHandler::~ActorTaskUnloadHandler() = default;

bool ActorTaskUnloadHandler::ShouldSkipBeforeUnload(
    content::WebContents* contents) const {
  return actor::ActorTabCloseSkipBeforeUnloadUserData::FromWebContents(
             contents) != nullptr;
}

bool ActorTaskUnloadHandler::ShouldShowCustomConfirmation(
    content::WebContents* contents) const {
  return ActorTaskTabCloseConfirmDialog::ShouldShow(contents);
}

bool ActorTaskUnloadHandler::ShowCustomConfirmation(
    content::WebContents* contents,
    base::OnceCallback<void(bool)> on_closed) {
  // Show and activate the existing confirmation dialog.
  if (active_widget_ && !active_widget_->IsClosed()) {
    active_widget_->Show();
    active_widget_->Activate();
    return true;
  }
  auto stop_and_create_tag_callback = base::BindOnce(
      [](base::WeakPtr<ActorTaskUnloadHandler> handler,
         base::WeakPtr<content::WebContents> contents,
         base::OnceCallback<void(bool)> on_closed, bool confirmed) {
        if (confirmed && contents) {
          // Tag the WebContents so that subsequent unload checks skip showing
          // duplicate custom confirmation dialogs or standard website prompts.
          actor::ActorTabCloseSkipBeforeUnloadUserData::CreateForWebContents(
              contents.get());
        }
        if (handler && handler->owned_widget_) {
          base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
              FROM_HERE,
              base::DoNothingWithBoundArgs(std::move(handler->owned_widget_)));
        }
        std::move(on_closed).Run(confirmed);
      },
      weak_factory_.GetWeakPtr(), contents ? contents->GetWeakPtr() : nullptr,
      std::move(on_closed));
  // Closing the tab supersedes a pending navigation confirmation on it. Close
  // that dialog first so it rejects its navigation and frees the tab-modal slot
  // that the close confirmation below needs.
  if (contents) {
    tabs::TabInterface* tab =
        tabs::TabInterface::MaybeGetFromContents(contents);
    if (auto* tab_controller = ui::ActorUiTabControllerInterface::From(tab)) {
      tab_controller->CancelNavigationConfirmation(tab);
    }
  }
  owned_widget_ = ActorTaskTabCloseConfirmDialog::ShowModalIfActuating(
      contents, std::move(stop_and_create_tag_callback));
  if (owned_widget_) {
    active_widget_ = owned_widget_->GetWeakPtr();
    owned_widget_->MakeCloseSynchronous(base::BindOnce(
        [](base::WeakPtr<ActorTaskUnloadHandler> handler,
           views::Widget::ClosedReason reason) {
          if (handler && handler->owned_widget_) {
            base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
                FROM_HERE, base::DoNothingWithBoundArgs(
                               std::move(handler->owned_widget_)));
          }
        },
        weak_factory_.GetWeakPtr()));
    return true;
  }
  return false;
}

views::Widget* ActorTaskUnloadHandler::GetActiveDialogWidgetForTesting() const {
  return active_widget_.get();
}

}  // namespace actor

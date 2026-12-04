// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/default_browser/setters/default_browser_visual_guided_setter.h"

#include <utility>

#include "base/callback_list.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/to_address.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/default_browser/default_browser_features.h"
#include "chrome/browser/default_browser/default_browser_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/common/webui_url_constants.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/url_constants.h"
#include "net/base/url_util.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace default_browser {

class DefaultBrowserVisualGuidedSetter::ExecutionRunner
    : public content::WebContentsObserver {
 public:
  ExecutionRunner(Profile& profile,
                  DefaultBrowserSetterCompletionCallback on_complete)
      : profile_(profile), on_complete_(std::move(on_complete)) {}

  // Destroying the runner ends the run without reporting.
  ~ExecutionRunner() override {
    // Nothing drives the guide tab once this runner is gone (e.g. a newer
    // setter run replaced it), so close the tab if it's still open.
    if (content::WebContents* contents = web_contents()) {
      Observe(nullptr);
      tab_detach_subscription_ = {};
      // Close it after the caller returns, since the accept that replaced this
      // run may come from UI inside the tab.
      if (auto* tab = tabs::TabInterface::MaybeGetFromContents(contents)) {
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindOnce(
                           [](base::WeakPtr<tabs::TabInterface> tab) {
                             if (tab && tab->GetBrowserWindowInterface()) {
                               tab->Close();
                             }
                           },
                           tab->GetWeakPtr()));
      }
    }
  }

  void Run(const ExecuteParams& params) {
    GURL url = GetDefaultBrowserVisualGuideURL();

    if (params.can_pin_to_taskbar) {
      url = net::AppendQueryParameter(url, "can_pin_to_taskbar", "true");
    }

    NavigateParams navigation_params(base::to_address(profile_), url,
                                     ui::PAGE_TRANSITION_LINK);
    navigation_params.disposition =
        ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    navigation_params.window_action = NavigateParams::WindowAction::kShowWindow;
    Navigate(&navigation_params);

    if (!navigation_params.navigated_or_inserted_contents) {
      Finish(DefaultBrowserState::NOT_DEFAULT);
      return;
    }

    Observe(navigation_params.navigated_or_inserted_contents);

    if (auto* tab = tabs::TabInterface::MaybeGetFromContents(web_contents())) {
      tab_discard_subscription_ = tab->RegisterWillDiscardContents(
          base::BindRepeating(&ExecutionRunner::OnTabWillDiscardContents,
                              weak_ptr_factory_.GetWeakPtr()));
      tab_detach_subscription_ = tab->RegisterWillDetach(base::BindRepeating(
          &ExecutionRunner::OnTabWillDetach, weak_ptr_factory_.GetWeakPtr()));
    }

    if (auto* manager = DefaultBrowserManager::From(g_browser_process)) {
      manager_subscription_ = manager->RegisterDefaultBrowserChanged(
          base::BindRepeating(&ExecutionRunner::OnDefaultBrowserChanged,
                              weak_ptr_factory_.GetWeakPtr()));
      manager->GetDefaultBrowserState(
          base::BindOnce(&ExecutionRunner::OnDefaultBrowserChanged,
                         weak_ptr_factory_.GetWeakPtr()));
    }
  }

  // content::WebContentsObserver:
  void WasDiscarded() override { Finish(DefaultBrowserState::NOT_DEFAULT); }

  void PrimaryPageChanged(content::Page& page) override {
    if (web_contents() && (!web_contents()->GetLastCommittedURL().SchemeIs(
                               content::kChromeUIScheme) ||
                           web_contents()->GetLastCommittedURL().host() !=
                               GetDefaultBrowserVisualGuideURL().host())) {
      Finish(DefaultBrowserState::NOT_DEFAULT);
    }
  }

 private:
  void OnTabWillDiscardContents(tabs::TabInterface* tab,
                                content::WebContents* old_contents,
                                content::WebContents* new_contents) {
    Finish(DefaultBrowserState::NOT_DEFAULT);
  }

  void OnTabWillDetach(tabs::TabInterface* tab,
                       tabs::TabInterface::DetachReason reason) {
    if (reason == tabs::TabInterface::DetachReason::kDelete) {
      Finish(DefaultBrowserState::NOT_DEFAULT);
    } else if (reason ==
               tabs::TabInterface::DetachReason::kInsertIntoOtherWindow) {
      tab_detach_subscription_ = tab->RegisterDidInsert(base::BindRepeating(
          &ExecutionRunner::OnTabInserted, weak_ptr_factory_.GetWeakPtr()));
    }
  }

  void OnTabInserted(tabs::TabInterface* tab) {
    CHECK(tab);
    tab_detach_subscription_ = tab->RegisterWillDetach(base::BindRepeating(
        &ExecutionRunner::OnTabWillDetach, weak_ptr_factory_.GetWeakPtr()));
  }

  void OnDefaultBrowserChanged(DefaultBrowserState state) {
    if (state != DefaultBrowserState::IS_DEFAULT) {
      return;
    }
    Finish(state);
  }

  void Finish(DefaultBrowserState state) {
    // Navigation can notify observers synchronously. End the run first.
    weak_ptr_factory_.InvalidateWeakPtrs();
    content::WebContents* contents = web_contents();
    Observe(nullptr);
    tab_discard_subscription_ = {};
    tab_detach_subscription_ = {};
    manager_subscription_ = {};
    if (state == DefaultBrowserState::IS_DEFAULT && contents) {
      NavigateParams params(base::to_address(profile_),
                            GURL(chrome::kChromeUINewTabURL),
                            ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
      params.source_contents = contents;
      params.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
      // An observer can destroy the setter or replace this run during
      // navigation.
      auto weak_this = weak_ptr_factory_.GetWeakPtr();
      Navigate(&params);
      if (!weak_this) {
        return;
      }
    }
    if (on_complete_) {
      std::move(on_complete_).Run(state);
    }
  }

  const raw_ref<Profile> profile_;
  DefaultBrowserSetterCompletionCallback on_complete_;
  base::CallbackListSubscription tab_discard_subscription_;
  base::CallbackListSubscription tab_detach_subscription_;
  base::CallbackListSubscription manager_subscription_;
  base::WeakPtrFactory<ExecutionRunner> weak_ptr_factory_{this};
};

DefaultBrowserVisualGuidedSetter::DefaultBrowserVisualGuidedSetter(
    Profile& profile)
    : profile_(profile) {}

DefaultBrowserVisualGuidedSetter::~DefaultBrowserVisualGuidedSetter() = default;

DefaultBrowserSetterType DefaultBrowserVisualGuidedSetter::GetType() const {
  return DefaultBrowserSetterType::kVisualGuide;
}

void DefaultBrowserVisualGuidedSetter::Execute(
    DefaultBrowserSetterCompletionCallback on_complete,
    const ExecuteParams& params) {
  runner_ =
      std::make_unique<ExecutionRunner>(*profile_, std::move(on_complete));
  runner_->Run(params);
}

}  // namespace default_browser

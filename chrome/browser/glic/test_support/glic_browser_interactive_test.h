// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_TEST_SUPPORT_GLIC_BROWSER_INTERACTIVE_TEST_H_
#define CHROME_BROWSER_GLIC_TEST_SUPPORT_GLIC_BROWSER_INTERACTIVE_TEST_H_

#include <concepts>
#include <optional>
#include <string>

#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/time/time.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "chrome/test/user_education/interactive_feature_promo_test.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/view_utils.h"

namespace glic {

template <typename T>
  requires(std::derived_from<T, PlatformBrowserTest> &&
           std::derived_from<T, InteractiveBrowserTestApi>)
class GlicBrowserInteractiveTestMixin : public GlicBrowserTestMixin<T> {
 public:
  using Api = InteractiveBrowserTestApi;
  using GlicBrowserTestMixin<T>::GlicBrowserTestMixin;

  // Desktop interactive tests frequently pass browser() to UI helpers.
  using PlatformBrowserTest::browser;

  // A Kombucha test step which polls `fn()` until it returns `desired_result`.
  template <typename F>
  auto WaitUntil(F fn,
                 std::string desired_result,
                 std::string description = "") {
    auto fn_callback = ui::test::internal::MaybeBindRepeating(fn);
    auto wrapped = [](const auto& fn, std::string desired_result,
                      std::string description,
                      std::optional<std::string>& last_result,
                      std::optional<base::TimeTicks>& last_log_time) {
      auto result = fn.Run();
      if (result == desired_result) {
        return true;
      }
      if (last_result) {
        bool should_print =
            *last_result != result || !last_log_time ||
            *last_log_time < base::TimeTicks::Now() - base::Seconds(1);
        if (should_print) {
          LOG(WARNING) << "WaitUntil(" << description
                       << ") still waiting. Received value " << result
                       << " != " << desired_result;
          last_log_time = base::TimeTicks::Now();
        }
      }
      last_result = result;
      return false;
    };
    base::RepeatingCallback<bool()> callback = base::BindRepeating(
        wrapped, base::OwnedRef(std::move(fn_callback)), desired_result,
        description, base::OwnedRef(std::optional<std::string>()),
        base::OwnedRef(std::optional<base::TimeTicks>()));
    return Api::PollUntil(callback, description);
  }

  // Waits until a visible GlicView holds WebContents.
  auto WaitForGlicViewWebContents() {
    return Api::PollUntil(
        []() {
          for (views::View* view : views::ElementTrackerViews::GetInstance()
                                       ->GetAllMatchingViewsInAnyContext(
                                           kGlicViewElementId,
                                           /*require_visible=*/true)) {
            auto* web_view = views::AsViewClass<views::WebView>(view);
            if (web_view && web_view->web_contents()) {
              return true;
            }
          }
          return false;
        },
        "WaitForGlicViewWebContents");
  }

  // Polls until the sole Glic instance is showing (and optionally ready).
  auto WaitForGlicPanelOpen(bool wait_for_client = true) {
    return Api::PollUntil(
        [this, wait_for_client]() {
          auto* instance = this->GetOnlyGlicInstance();
          if (!instance || !instance->IsShowing()) {
            return false;
          }
          return !wait_for_client || instance->host().client_load_state() ==
                                         ClientLoadState::kReady;
        },
        wait_for_client ? "WaitForGlicPanelOpenAndReady"
                        : "WaitForGlicPanelOpen");
  }

  // Polls until the active tab's Glic instance is showing (and optionally
  // ready).
  auto WaitForGlicPanelOpenForActiveTab(bool wait_for_client = true) {
    return Api::PollUntil(
        [this, wait_for_client]() {
          auto* tab_list = T::GetTabListInterface();
          auto* tab = tab_list ? tab_list->GetActiveTab() : nullptr;
          auto* instance = tab ? this->GetInstanceForTab(tab) : nullptr;
          if (!instance || !instance->IsShowing()) {
            return false;
          }
          return !wait_for_client || instance->host().client_load_state() ==
                                         ClientLoadState::kReady;
        },
        wait_for_client ? "WaitForGlicPanelOpenForActiveTabAndReady"
                        : "WaitForGlicPanelOpenForActiveTab");
  }

  // Polls until `instance` (or the sole Glic instance if null) is hidden or
  // closed.
  auto WaitForGlicPanelClosed(GlicInstanceImpl* instance = nullptr) {
    std::optional<InstanceId> id =
        instance ? std::make_optional(instance->id()) : std::nullopt;
    return Api::PollUntil(
        [this, id]() {
          auto* target =
              id ? this->GetInstanceById(*id) : this->GetOnlyGlicInstance();
          return !target || !target->IsShowing();
        },
        "WaitForGlicPanelClosed");
  }

  // Waits for the sole Glic instance to be showing (and optionally
  // client-connected) and instruments `kGlicContentsElementId` and
  // `kGlicHostElementId`.
  auto WaitForAndInstrumentGlic(bool wait_for_client = true) {
    auto steps =
        Api::Steps(Api::UninstrumentWebContents(kGlicContentsElementId, false),
                   Api::UninstrumentWebContents(kGlicHostElementId, false),
                   WaitForGlicPanelOpen(wait_for_client), InstrumentGlicView());
    Api::AddDescriptionPrefix(steps, "WaitForAndInstrumentGlic");
    return steps;
  }

  // Waits for the active tab's Glic instance to be showing (and optionally
  // client-connected) and instruments `kGlicContentsElementId` and
  // `kGlicHostElementId`.
  auto WaitForAndInstrumentGlicForActiveTab(bool wait_for_client = true) {
    auto steps =
        Api::Steps(Api::UninstrumentWebContents(kGlicContentsElementId, false),
                   Api::UninstrumentWebContents(kGlicHostElementId, false),
                   WaitForGlicPanelOpenForActiveTab(wait_for_client),
                   InstrumentGlicView());
    Api::AddDescriptionPrefix(steps, "WaitForAndInstrumentGlicForActiveTab");
    return steps;
  }

  // Opens Glic in the side panel for the active tab, waits for the client to
  // connect, optionally instruments `kGlicContentsElementId`/
  // `kGlicHostElementId`, and optionally registers a conversation.
  auto OpenGlicSidePanel(
      bool instrument = true,
      std::optional<std::string> conversation_id = "conversation_id_default") {
    auto steps = Api::Steps(
        Api::Do(
            [this]() { this->ToggleGlicForActiveTab(/*prevent_close=*/true); }),
        instrument
            ? WaitForAndInstrumentGlicForActiveTab(
                  /*wait_for_client=*/true)
            : WaitForGlicPanelOpenForActiveTab(/*wait_for_client=*/true));
    if (conversation_id.has_value()) {
      steps.push_back(Api::Do([this, id = *conversation_id]() {
        auto* tab = T::GetTabListInterface()->GetActiveTab();
        if (auto* instance = tab ? this->GetInstanceForTab(tab) : nullptr) {
          this->RegisterConversation(instance, id);
        }
      }));
    }
    Api::AddDescriptionPrefix(steps, "OpenGlicSidePanel");
    return steps;
  }

  // Opens Glic as a detached floating window, waits for the client to connect,
  // optionally instruments `kGlicContentsElementId`/`kGlicHostElementId`, and
  // optionally registers a conversation.
  auto OpenGlicFloatingWindow(
      bool instrument = true,
      std::optional<std::string> conversation_id = "conversation_id_default") {
    auto steps = Api::Steps(
        Api::Do([this]() {
          this->coordinator().Toggle(
              /*browser=*/nullptr, /*prevent_close=*/true,
              mojom::InvocationSource::kOsButton);
        }),
        instrument ? WaitForAndInstrumentGlic(/*wait_for_client=*/true)
                   : WaitForGlicPanelOpen(/*wait_for_client=*/true));
    if (conversation_id.has_value()) {
      steps.push_back(Api::Do([this, id = *conversation_id]() {
        if (auto* instance = this->GetOnlyGlicInstance()) {
          this->RegisterConversation(instance, id);
        }
      }));
    }
    Api::AddDescriptionPrefix(steps, "OpenGlicFloatingWindow");
    return steps;
  }

  // Closes `instance` (or the sole Glic instance if null) and waits for it to
  // hide.
  auto CloseGlicPanel(GlicInstanceImpl* instance = nullptr) {
    std::optional<InstanceId> id =
        instance ? std::make_optional(instance->id()) : std::nullopt;
    auto steps =
        Api::Steps(Api::Do([this, id]() {
                     if (auto* target = id ? this->GetInstanceById(*id)
                                           : this->GetOnlyGlicInstance()) {
                       target->CloseAllEmbedders({});
                     }
                   }),
                   WaitForGlicPanelClosed(instance));
    Api::AddDescriptionPrefix(steps, "CloseGlicPanel");
    return steps;
  }

  // Clicks an element in the instrumented Glic guest WebContents.
  auto ClickMockGlicElement(
      const WebContentsInteractionTestUtil::DeepQuery& where,
      bool click_closes_window = false) {
    auto steps = Api::Steps(
        Api::WaitForElementVisible(kGlicContentsElementId, {"body"}),
        Api::ExecuteJsAt(
            kGlicContentsElementId, where, "(el)=>el.click()",
            click_closes_window
                ? InteractiveBrowserTestApi::ExecuteJsMode::kFireAndForget
                : InteractiveBrowserTestApi::ExecuteJsMode::
                      kWaitForCompletion));
    Api::AddDescriptionPrefix(steps, "ClickMockGlicElement");
    return steps;
  }

 private:
  auto InstrumentGlicView() {
    return Api::Steps(
        WaitForGlicViewWebContents(),
        Api::InAnyContext(Api::Steps(
            Api::InstrumentNonTabWebView(kGlicContentsElementId,
                                         kGlicViewElementId),
            Api::InstrumentNonTabWebView(kGlicHostElementId, kGlicViewElementId,
                                         /*wait_for_ready=*/false))));
  }
};

using GlicBrowserInteractiveTest =
    GlicBrowserInteractiveTestMixin<InteractiveBrowserTest>;

// For testing IPH associated with glic (e.g. help bubbles anchored in Chrome).
using GlicBrowserFeaturePromoTest =
    GlicBrowserInteractiveTestMixin<InteractiveFeaturePromoTest>;

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_TEST_SUPPORT_GLIC_BROWSER_INTERACTIVE_TEST_H_

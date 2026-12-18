// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/test/chromedriver/chrome/chrome_impl.h"

#include <stddef.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/test/chromedriver/chrome/browser_info.h"
#include "chrome/test/chromedriver/chrome/chrome.h"
#include "chrome/test/chromedriver/chrome/devtools_client.h"
#include "chrome/test/chromedriver/chrome/devtools_client_impl.h"
#include "chrome/test/chromedriver/chrome/devtools_event_listener.h"
#include "chrome/test/chromedriver/chrome/devtools_http_client.h"
#include "chrome/test/chromedriver/chrome/status.h"
#include "chrome/test/chromedriver/chrome/tab_tracker.h"
#include "chrome/test/chromedriver/chrome/target_utils.h"
#include "chrome/test/chromedriver/chrome/web_view_impl.h"
#include "components/devtools/protocol_helpers/bounds_constants.h"

namespace {
Status MakeFailedStatus(const std::string& desired_state,
                        const std::string& current_state) {
  return Status(kUnknownError, "failed to change window state to '" +
                                   desired_state + "', current state is '" +
                                   current_state + "'");
}

}  // namespace

namespace internal {

WindowBounds::WindowBounds() = default;

WindowBounds::~WindowBounds() = default;

base::DictValue WindowBounds::ToDict() const {
  base::DictValue dict;
  if (left.has_value()) {
    dict.Set("left", *left);
  }
  if (top.has_value()) {
    dict.Set("top", *top);
  }
  if (width.has_value()) {
    dict.Set("width", *width);
  }
  if (height.has_value()) {
    dict.Set("height", *height);
  }
  if (state.has_value()) {
    dict.Set("windowState", *state);
  }
  return dict;
}

bool WindowBounds::Matches(const Window& window) const {
  return (!left || *left == window.left) && (!top || *top == window.top) &&
         (!width || *width == window.width) &&
         (!height || *height == window.height) &&
         (!state || *state == window.state);
}

}  // namespace internal

ChromeImpl::~ChromeImpl() = default;

Status ChromeImpl::GetAsDesktop(ChromeDesktopImpl** desktop) {
  return Status(kUnknownError, "operation unsupported");
}

const BrowserInfo* ChromeImpl::GetBrowserInfo() const {
  return &browser_info_;
}

bool ChromeImpl::HasCrashedWebView() {
  for (const auto& view : web_views_) {
    if (view->WasCrashed())
      return true;
  }
  return false;
}

Status ChromeImpl::GetWebViewIdForFirstTab(std::string* web_view_id,
                                           bool w3c_compliant) {
  WebViewsInfo views_info;
  Status status = target_utils::GetTopLevelViewsInfo(
      *devtools_websocket_client_, nullptr, views_info);
  if (status.IsError())
    return status;
  do {
    status = UpdateWebViews(views_info, w3c_compliant);
  } while (status.code() == kTargetDetached);
  if (status.IsError())
    return status;
  for (int i = views_info.GetSize() - 1; i >= 0; --i) {
    const WebViewInfo& view = views_info.Get(i);
    if (view.type != WebViewInfo::kTab) {
      continue;
    }

    // Extension tab targets can initialize earlier than actual start pages.
    // Skip chrome extension pages from being start pages unless extension
    // target capability is enabled.
    if (view.url.starts_with("chrome-extension://") &&
        !enable_extension_targets_) {
      continue;
    }

    // When auto-open-devtools-for-tabs is used, the DevTools target can race
    // against the primary web view; exclude devtools tabs from primary window
    // determination.
    if (view.url.starts_with("devtools://")) {
      continue;
    }

    *web_view_id = view.id;
    return Status(kOk);
  }
  return Status(kUnknownError, "unable to discover open window in chrome");
}

int ChromeImpl::GetWebViewCount() const {
  return web_views_.size();
}

Status ChromeImpl::GetTopLevelWebViewIds(std::list<std::string>* web_view_ids,
                                         bool w3c_compliant) {
  WebViewsInfo views_info;
  Status status = target_utils::GetTopLevelViewsInfo(
      *devtools_websocket_client_, nullptr, views_info);
  if (status.IsError()) {
    return status;
  }
  do {
    status = UpdateWebViews(views_info, w3c_compliant);
  } while (status.code() == kTargetDetached);
  if (status.IsError()) {
    return status;
  }
  std::list<std::string> web_view_ids_tmp;
  for (const auto& view : web_views_)
    web_view_ids_tmp.push_back(view->GetId());
  web_view_ids->swap(web_view_ids_tmp);
  return Status(kOk);
}

bool ChromeImpl::IsBrowserWindow(const WebViewInfo& view) const {
  return window_types_.contains(view.type);
}

Status ChromeImpl::UpdateWebViews(const WebViewsInfo& views_info,
                                  bool w3c_compliant) {
  // Check if some web views are closed (or in the case of background pages,
  // become inactive).
  auto it = web_views_.begin();
  while (it != web_views_.end()) {
    const WebViewInfo* view = views_info.GetForId((*it)->GetId());
    if (!view) {
      it = web_views_.erase(it);
    } else {
      ++it;
    }
  }

  // Check for newly-opened web views.
  for (size_t i = 0; i < views_info.GetSize(); ++i) {
    const WebViewInfo& view = views_info.Get(i);
    if (!IsBrowserWindow(view)) {
      continue;
    }

    // Skip over extension targets if not enabled.
    if (view.IsExtensionTarget() && !enable_extension_targets_) {
      continue;
    }

    // Check if we already attached to this target.
    auto found = std::ranges::find(web_views_, view.id, &WebViewImpl::GetId);
    if (found != web_views_.end()) {
      continue;
    }

    std::unique_ptr<DevToolsClient> client;
    Status status = target_utils::AttachToPageOrTabTarget(
        *devtools_websocket_client_, view.id, nullptr, client,
        view.type == WebViewInfo::kTab);
    // This web view may have closed itself between when it was returned by
    // `Target.getTargets` and when `chromedriver` attempted to attach to
    // it. In that case, ignore this web view. See crbug.com/40947509 for an
    // example of this race.
    if (status.code() == kNoSuchWindow) {
      continue;
    } else if (status.IsError()) {
      return status;
    }

    for (const auto& listener : devtools_event_listeners_) {
      client->AddListener(listener.get());
    }
    // OnConnected will fire when DevToolsClient connects later.
    CHECK(!page_load_strategy_.empty());
    if (view.type == WebViewInfo::kServiceWorker) {
      web_views_.push_back(WebViewImpl::CreateServiceWorkerWebView(
          view.id, w3c_compliant, &browser_info_, std::move(client)));
    } else if (view.type == WebViewInfo::kTab) {
      web_views_.push_back(WebViewImpl::CreateTabTargetWebView(
          view.id, w3c_compliant, &browser_info_, std::move(client),
          mobile_device_, page_load_strategy_, autoaccept_beforeunload_,
          &devtools_event_listeners_));
    } else {
      std::optional<MobileDevice> mobile_device = mobile_device_;
      if (view.type == WebViewInfo::Type::kApp) {
        // Apps and extensions don't work on Android, so it doesn't make
        // sense to provide mobile_device in mobile emulation mode, and can
        // also potentially crash the renderer, for more details see:
        // https://code.google.com/p/chromedriver/issues/detail?id=1205
        mobile_device.reset();
      }
      web_views_.push_back(WebViewImpl::CreateTopLevelWebView(
          view.id, w3c_compliant, nullptr, &browser_info_, std::move(client),
          mobile_device, page_load_strategy_, autoaccept_beforeunload_));
    }
    status = web_views_.back()->AttachTo(devtools_websocket_client_.get());
    if (status.IsError()) {
      return status;
    }
  }

  return Status(kOk);
}

Status ChromeImpl::GetWebViewById(const std::string& id, WebView** web_view) {
  for (const auto& view : web_views_) {
    if (view->GetId() == id) {
      *web_view = view.get();
      return Status(kOk);
    }
    if (!view->IsTab()) {
      continue;
    }
    WebView* active_page = nullptr;
    if (!view->GetActivePage(&active_page).IsError()) {
      if (active_page->GetId() == id) {
        *web_view = active_page;
        return Status(kOk);
      }
    }
  }
  return Status(kUnknownError, "web view not found");
}

Status ChromeImpl::GetActivePageByWebViewId(const std::string& id,
                                            WebView** active_page_view,
                                            bool wait_for_page) {
  WebView* web_view = nullptr;
  Status status = GetWebViewById(id, &web_view);
  if (status.IsError()) {
    return status;
  }
  if (web_view->IsTab()) {
    if (wait_for_page) {
      Timeout timeout;
      status = web_view->WaitForPendingActivePage(timeout);
      if (status.IsError()) {
        return status;
      }
    }
    status = web_view->GetActivePage(&web_view);
    if (status.IsError()) {
      return status;
    }
  }
  *active_page_view = web_view;
  return Status(kOk);
}

Status ChromeImpl::NewHiddenTarget(const std::string& target_id,
                                   bool w3c_compliant,
                                   std::string* window_handle) {
  WebView* tab = nullptr;
  Status status = GetWebViewById(target_id, &tab);
  if (status.IsError()) {
    return Status(kNoSuchWindow);
  }

  base::DictValue params;
  params.Set("url", "about:blank");
  params.Set("hidden", true);

  base::DictValue result;
  status = devtools_websocket_client_->SendCommandAndGetResult(
      "Target.createTarget", params, &result);
  if (status.IsError()) {
    return status;
  }

  const std::string* target_id_str = result.FindString("targetId");
  if (!target_id_str) {
    return Status(kUnknownError, "no targetId from createTarget");
  }

  // Refresh ChromeDriver's internal tab list to capture the newly created
  // tab.
  std::list<std::string> tab_view_ids;
  // Hidden targets are only supported in W3C mode.
  status = GetTopLevelWebViewIds(&tab_view_ids, w3c_compliant);
  if (status.IsError()) {
    return status;
  }

  WebView* new_page = nullptr;
  status = GetActivePageByWebViewId(*target_id_str, &new_page,
                                    /*wait_for_page=*/true);
  if (status.IsError()) {
    return status;
  }

  *window_handle = new_page->GetId();

  return Status(kOk);
}

Status ChromeImpl::NewWindow(const std::string& target_id,
                             WindowType type,
                             bool is_background,
                             bool w3c_compliant,
                             std::string* window_handle) {
  // https://w3c.github.io/webdriver/#dfn-new-window
  // If session's current top-level browsing context is no longer open, return
  // error with error code no such window.
  WebView* tab = nullptr;
  Status status = GetWebViewById(target_id, &tab);
  if (status.IsError())
    return Status(kNoSuchWindow);

  base::DictValue params;
  params.Set("url", "about:blank");
  if (type == WindowType::kWindow) {
    params.Set("newWindow", true);
    // otherwise omit the parameter so that Incognito mode would create a new
    // browser context automatically.
  }
  params.Set("background", is_background);
  params.Set("forTab", true);  // Request a tab id be returned.
  base::DictValue result;
  status = devtools_websocket_client_->SendCommandAndGetResult(
      "Target.createTarget", params, &result);
  if (status.IsError())
    return status;

  const std::string* target_id_str = result.FindString("targetId");
  if (!target_id_str)
    return Status(kUnknownError, "no targetId from createTarget");

  // Refresh ChromeDriver's internal tab list to capture the newly created
  // tab.
  std::list<std::string> tab_view_ids;
  status = GetTopLevelWebViewIds(&tab_view_ids, w3c_compliant);
  if (status.IsError()) {
    return status;
  }

  WebView* new_page = nullptr;
  status = GetActivePageByWebViewId(*target_id_str, &new_page,
                                    /*wait_for_page=*/true);
  if (status.IsError()) {
    return status;
  }

  *window_handle = new_page->GetId();

  return Status(kOk);
}

Status ChromeImpl::GetWindow(const std::string& tab_target_id,
                             internal::Window& window) {
  // TODO: This tab->page->window lookup is to work around a bug in Headless
  // implementation in acquiring WebContents against a tab target id.
  // Once Headless's BrowserHandler::GetWindowForTarget matches that of
  // content shell, we should be able to call GetWindow directly on tab target's
  // id.
  WebView* page = nullptr;
  Status status =
      GetActivePageByWebViewId(tab_target_id, &page, /*wait_for_page=*/true);
  if (status.IsError()) {
    return status;
  }

  base::DictValue params;
  params.Set("targetId", page->GetId());
  base::DictValue result;
  status = devtools_websocket_client_->SendCommandAndGetResult(
      "Browser.getWindowForTarget", params, &result);
  if (status.IsError())
    return status;

  return ParseWindow(std::move(result), window);
}

Status ChromeImpl::GetWindowRect(const std::string& target_id,
                                 WindowRect* rect) {
  internal::Window window;
  Status status = GetWindow(target_id, window);
  if (status.IsError())
    return status;

  rect->x = window.left;
  rect->y = window.top;
  rect->width = window.width;
  rect->height = window.height;
  return Status(kOk);
}

Status ChromeImpl::MaximizeWindow(const std::string& target_id) {
  internal::Window window;
  Status status = GetWindow(target_id, window);
  if (status.IsError())
    return status;

  if (window.state == "maximized")
    return Status(kOk);

  internal::WindowBounds bounds;
  bounds.state = "maximized";
  return SetWindowBounds(window, target_id, bounds);
}

Status ChromeImpl::MinimizeWindow(const std::string& target_id) {
  internal::Window window;
  Status status = GetWindow(target_id, window);
  if (status.IsError())
    return status;

  if (window.state == "minimized")
    return Status(kOk);

  internal::WindowBounds bounds;
  bounds.state = "minimized";
  return SetWindowBounds(window, target_id, bounds);
}

Status ChromeImpl::FullScreenWindow(const std::string& target_id) {
  internal::Window window;
  Status status = GetWindow(target_id, window);
  if (status.IsError())
    return status;

  if (window.state == "fullscreen")
    return Status(kOk);

  internal::WindowBounds bounds;
  bounds.state = "fullscreen";
  return SetWindowBounds(window, target_id, bounds);
}

Status ChromeImpl::SetWindowRect(const std::string& target_id,
                                 const base::DictValue& params) {
  internal::Window window;
  Status status = GetWindow(target_id, window);
  if (status.IsError()) {
    return status;
  }

  internal::WindowBounds bounds;
  auto clamp_coord = [](std::optional<int> value) -> std::optional<int> {
    if (!value) {
      return std::nullopt;
    }
    return std::clamp(*value, -devtools::protocol_helpers::kMaxWindowCoordinate,
                      devtools::protocol_helpers::kMaxWindowCoordinate);
  };
  auto clamp_dim = [](std::optional<int> value) -> std::optional<int> {
    if (!value) {
      return std::nullopt;
    }
    return std::clamp(*value, 0,
                      devtools::protocol_helpers::kMaxWindowDimension);
  };
  bounds.left = clamp_coord(params.FindInt("x"));
  bounds.top = clamp_coord(params.FindInt("y"));
  bounds.width = clamp_dim(params.FindInt("width"));
  bounds.height = clamp_dim(params.FindInt("height"));

  const int effective_width = bounds.width.value_or(window.width);
  const int effective_height = bounds.height.value_or(window.height);
  if (effective_width > 0 && effective_height > 0 &&
      int64_t{effective_width} * effective_height >
          devtools::protocol_helpers::kMaxWindowArea) {
    if (bounds.width && bounds.height) {
      const double scale = std::sqrt(
          static_cast<double>(devtools::protocol_helpers::kMaxWindowArea) /
          (static_cast<double>(*bounds.width) * *bounds.height));
      bounds.width = static_cast<int>(*bounds.width * scale);
      bounds.height = static_cast<int>(*bounds.height * scale);
      if (int64_t{*bounds.width} * *bounds.height >
          devtools::protocol_helpers::kMaxWindowArea) {
        --(*bounds.width);
      }
    } else if (bounds.width) {
      bounds.width = static_cast<int>(
          devtools::protocol_helpers::kMaxWindowArea / effective_height);
    } else if (bounds.height) {
      bounds.height = static_cast<int>(
          devtools::protocol_helpers::kMaxWindowArea / effective_width);
    }
  }

  return SetWindowBounds(window, target_id, bounds);
}

Status ChromeImpl::GetWindowBounds(int window_id, internal::Window& window) {
  base::DictValue params;
  params.Set("windowId", window_id);
  base::DictValue result;
  Status status = devtools_websocket_client_->SendCommandAndGetResult(
      "Browser.getWindowBounds", params, &result);
  if (status.IsError())
    return status;

  return ParseWindowBounds(std::move(result), window);
}

Status ChromeImpl::SetWindowBounds(
    internal::Window window,
    const std::string& target_id,
    const internal::WindowBounds& window_bounds) {
  Status status{kOk};
  base::DictValue params;
  params.Set("windowId", window.id);
  const std::string normal = "normal";
  if (window.state == "fullscreen" && !GetBrowserInfo()->is_headless_shell) {
    // Counterpart of the requestFullscreen() call below. The browser window
    // can report "normal" before the renderer learns that fullscreen ended,
    // so leave fullscreen through the page and wait until it has settled.
    // This is best effort: on failure, Browser.setWindowBounds below still
    // restores the window. The wait is bounded in case the page never settles
    // the promise.
    WebView* web_view = nullptr;
    if (GetActivePageByWebViewId(target_id, &web_view, /*wait_for_page=*/false)
            .IsOk()) {
      std::unique_ptr<WebViewHolder> holder = web_view->GetHolder();

      base::DictValue exit_params;
      exit_params.Set("expression",
                      "document.fullscreenElement && Promise.race(["
                      "document.exitFullscreen(), "
                      "new Promise(r => setTimeout(r, 2000))])");
      exit_params.Set("awaitPromise", true);
      if (web_view->SendCommand("Runtime.evaluate", exit_params).IsOk()) {
        status = GetWindowBounds(window.id, window);
        if (status.IsError()) {
          return status;
        }
      }
    }
  }

  if (window.state != normal) {
    params.SetByDottedPath("bounds.windowState", normal);
    status = devtools_websocket_client_->SendCommand("Browser.setWindowBounds",
                                                     params);
    // Preserve compatibility with browsers that do not implement
    // Browser.setWindowBounds. crbug.com/40193012
    if (status.code() == kUnknownCommand)
      return Status(kOk);

    if (status.IsError())
      return status;

    status = GetWindowBounds(window.id, window);
    if (status.IsError())
      return status;

    Timeout timeout(base::Milliseconds(300));
    int waiting_time_ms = 10;
    while (window.state != normal) {
      // Waiting until the window state change animation is over.
      // This can take up to 5 iterations because 10 + 20 + 40 + 80 + 160 > 300
      base::PlatformThread::Sleep(base::Milliseconds(waiting_time_ms));
      waiting_time_ms *= 2;
      status = GetWindowBounds(window.id, window);
      if (status.IsError()) {
        return status;
      }
      // It can happen that under high load the timeout expires before the first
      // iteration. Therefore it is better to check its expiration in the loop
      // body instead of the loop condition.
      if (timeout.IsExpired()) {
        break;
      }
    }

    if (window.state != normal) {
      status = RetrySetWindowBounds(params, normal, window);
      if (status.IsError()) {
        return status;
      }
    }
  }

  // The code above makes sure that the window is in the normal state
  DCHECK(window.state == normal);

  std::optional<std::string> desired_state = window_bounds.state;

  if (desired_state && *desired_state == "fullscreen" &&
      !GetBrowserInfo()->is_headless_shell) {
    // Work around crbug.com/41469696. This block of code is necessary to ensure
    // that document.webkitIsFullScreen and document.fullscreenElement return
    // the correct values.
    // But do not run when headless. see https://crbug.com/40672477
    WebView* web_view;
    status =
        GetActivePageByWebViewId(target_id, &web_view, /*wait_for_page=*/false);
    if (status.IsError())
      return status;

    std::unique_ptr<WebViewHolder> holder = web_view->GetHolder();

    base::DictValue fullscreen_params;
    fullscreen_params.Set("expression",
                          "document.documentElement.requestFullscreen()");
    fullscreen_params.Set("userGesture", true);
    fullscreen_params.Set("awaitPromise", true);
    status = web_view->SendCommand("Runtime.evaluate", fullscreen_params);
    if (status.IsError())
      return status;

    status = GetWindowBounds(window.id, window);
    if (status.IsError())
      return status;

    if (window.state == *desired_state) {
      return Status(kOk);
    }
    return MakeFailedStatus(*desired_state, window.state);
  }

  // The code transitioning to "fullscreen" always returns. If this point is
  // reached then the "fullscreen" block was not executed and therefore the
  // state must remain the same as before the "fullscreen" block.
  DCHECK(window.state == normal);

  // crbug.com/41449121. When setWindowBounds is run before requestFullscreen,
  // we sometimes see a devtools crash. Because the latter call will
  // set fullscreen, do not call setWindowBounds with a fullscreen request
  // unless running headless. see https://crbug.com/40672477
  params.Set("bounds", window_bounds.ToDict());
  status = devtools_websocket_client_->SendCommand("Browser.setWindowBounds",
                                                   params);

  // From this point the assertion window->state == normal does not have to hold

  // Preserve compatibility with browsers that do not implement
  // Browser.setWindowBounds. crbug.com/40193012
  if (status.code() == kUnknownCommand)
    return Status(kOk);

  if (status.IsError())
    return status;

  Timeout timeout(base::Milliseconds(300));
  int waiting_time_ms = 10;
  while (!window_bounds.Matches(window)) {
    // Waiting until the window state change animation is over.
    // This can take up to 5 iterations because 10 + 20 + 40 + 80 + 160 > 300
    base::PlatformThread::Sleep(base::Milliseconds(waiting_time_ms));
    waiting_time_ms *= 2;
    status = GetWindowBounds(window.id, window);
    if (status.IsError()) {
      return status;
    }
    // It can happen that under high load the timeout expires before the first
    // iteration. Therefore it is better to check its expiration in the loop
    // body instead of the loop condition.
    if (timeout.IsExpired()) {
      break;
    }
  }

  if (!desired_state || desired_state->empty())
    return Status(kOk);

  status = GetWindowBounds(window.id, window);
  if (status.IsError())
    return status;

  if (window.state == *desired_state) {
    return Status(kOk);
  }

  if (*desired_state == "maximized" && window.state == "normal") {
    // Maximize window is not supported in some environment, such as Mac Chrome
    // version 70 and above, or Linux without a window manager.
    // In these cases, we simulate window maximization by setting window size
    // to equal to screen size. This is accordance with the W3C spec at
    // https://www.w3.org/TR/webdriver1/#dfn-maximize-the-window.
    // Get a WebView, then use it to send JavaScript to query screen size.
    WebView* web_view;
    status = GetWebViewById(target_id, &web_view);
    if (status.IsError())
      return status;
    std::unique_ptr<base::Value> result;
    status = web_view->EvaluateScript(
        std::string(),
        "({width: screen.availWidth, height: screen.availHeight})", false,
        &result);
    if (status.IsError())
      return Status(kUnknownError, "JavaScript code failed", status);
    const std::optional<int> width = result->GetDict().FindInt("width");
    const std::optional<int> height = result->GetDict().FindInt("height");
    if (!width || !height) {
      return Status(kUnknownError, "unexpected JavaScript result");
    }
    base::DictValue bounds;
    bounds.Set("width", width.value());
    bounds.Set("height", height.value());
    bounds.Set("left", 0);
    bounds.Set("top", 0);
    params.Set("bounds", std::move(bounds));
    return devtools_websocket_client_->SendCommand("Browser.setWindowBounds",
                                                   params);
  }

  return RetrySetWindowBounds(params, *desired_state, window);
}

Status ChromeImpl::RetrySetWindowBounds(const base::DictValue& params,
                                        const std::string& desired_state,
                                        internal::Window& window) {
  // Wait and retry for 1 second.
  for (int retries = 0; retries < 10; ++retries) {
    // Errors from Browser.setWindowBounds are ignored here: the command is
    // only re-sent as a best effort, and the outcome is determined by the
    // window state reported by Browser.getWindowBounds below.
    devtools_websocket_client_->SendCommand("Browser.setWindowBounds", params);

    base::PlatformThread::Sleep(base::Milliseconds(100));

    Status status = GetWindowBounds(window.id, window);
    if (status.IsError()) {
      return status;
    }
    if (window.state == desired_state) {
      return Status(kOk);
    }
  }

  return MakeFailedStatus(desired_state, window.state);
}

Status ChromeImpl::ParseWindow(const base::DictValue& params,
                               internal::Window& window) {
  std::optional<int> id = params.FindInt("windowId");
  if (!id)
    return Status(kUnknownError, "no window id in response");
  window.id = *id;

  return ParseWindowBounds(std::move(params), window);
}

Status ChromeImpl::ParseWindowBounds(const base::DictValue& params,
                                     internal::Window& window) {
  const base::DictValue* value = params.FindDict("bounds");
  if (!value) {
    return Status(kUnknownError, "no window bounds in response");
  }

  const std::string* state = value->FindString("windowState");
  if (!state)
    return Status(kUnknownError, "no window state in window bounds");
  window.state = *state;

  std::optional<int> left = value->FindInt("left");
  if (!left)
    return Status(kUnknownError, "no left offset in window bounds");
  window.left = *left;

  std::optional<int> top = value->FindInt("top");
  if (!top)
    return Status(kUnknownError, "no top offset in window bounds");
  window.top = *top;

  std::optional<int> width = value->FindInt("width");
  if (!width)
    return Status(kUnknownError, "no width in window bounds");
  window.width = *width;

  std::optional<int> height = value->FindInt("height");
  if (!height)
    return Status(kUnknownError, "no height in window bounds");
  window.height = *height;

  return Status(kOk);
}

Status ChromeImpl::CloseTarget(const std::string& id) {
  base::DictValue params;
  params.Set("targetId", id);
  Status status =
      devtools_websocket_client_->SendCommand("Target.closeTarget", params);

  if (status.IsError())
    return status;

  // Wait for the target window to be completely closed.
  Timeout timeout(base::Seconds(20));
  while (!timeout.IsExpired()) {
    WebViewsInfo views_info;
    status = target_utils::GetTopLevelViewsInfo(*devtools_websocket_client_,
                                                &timeout, views_info);
    if (status.code() == kDisconnected)  // The closed target has gone
      return Status(kOk);
    if (status.IsError())
      return status;
    if (!views_info.GetForId(id))
      return Status(kOk);
    base::PlatformThread::Sleep(base::Milliseconds(50));
  }
  return Status(kUnknownError, "failed to close window in 20 seconds");
}

Status ChromeImpl::CloseWebView(const std::string& id) {
  Status status = CloseTarget(id);
  if (status.IsError()) {
    return status;
  }

  auto it = std::ranges::find(web_views_, id, &WebViewImpl::GetId);
  if (it != web_views_.end()) {
    web_views_.erase(it);
  }

  return Status(kOk);
}

Status ChromeImpl::ActivateWebView(const std::string& id) {
  WebView* webview = nullptr;
  GetWebViewById(id, &webview);
  if (webview && webview->IsServiceWorker())
    return Status(kOk);

  base::DictValue params;
  params.Set("targetId", id);
  Status status =
      devtools_websocket_client_->SendCommand("Target.activateTarget", params);
  return status;
}

Status ChromeImpl::SetAcceptInsecureCerts() {
  base::DictValue params;
  params.Set("ignore", true);
  return devtools_websocket_client_->SendCommand(
      "Security.setIgnoreCertificateErrors", params);
}

Status ChromeImpl::SetPermission(
    std::unique_ptr<base::DictValue> permission_descriptor,
    PermissionState desired_state,
    WebView* current_view,
    const std::string& current_frame_id) {
  // Process URL.
  std::string top_frame_url;
  Status status = current_view->GetUrl(&top_frame_url);
  if (status.IsError())
    top_frame_url = "";

  std::string current_url;
  {
    std::unique_ptr<base::Value> frame_url_result;
    Status frame_status = current_view->EvaluateScript(
        current_frame_id, "self.location.href", /*await_promise=*/false,
        &frame_url_result);
    if (frame_status.IsError() || !frame_url_result ||
        !frame_url_result->is_string()) {
      current_url = top_frame_url;
    } else {
      current_url = frame_url_result->GetString();
    }
  }

  std::string permission_setting;
  if (desired_state == PermissionState::kGranted)
    permission_setting = "granted";
  else if (desired_state == PermissionState::kDenied)
    permission_setting = "denied";
  else if (desired_state == PermissionState::kPrompt)
    permission_setting = "prompt";
  else
    return Status(kInvalidArgument, "unsupported PermissionState");

  base::DictValue args;
  args.Set("origin", top_frame_url);
  args.Set("embeddedOrigin", current_url);
  args.Set("permission", std::move(*permission_descriptor));
  args.Set("setting", permission_setting);
  return devtools_websocket_client_->SendCommand("Browser.setPermission", args);
}

bool ChromeImpl::IsMobileEmulationEnabled() const {
  return false;
}

bool ChromeImpl::HasTouchScreen() const {
  return false;
}

std::string ChromeImpl::page_load_strategy() const {
  CHECK(!page_load_strategy_.empty());
  return page_load_strategy_;
}

Status ChromeImpl::Quit() {
  Status status = QuitImpl();
  if (status.IsOk())
    quit_ = true;
  return status;
}

DevToolsClient* ChromeImpl::Client() const {
  return devtools_websocket_client_.get();
}

ChromeImpl::ChromeImpl(BrowserInfo browser_info,
                       std::set<WebViewInfo::Type> window_types,
                       std::unique_ptr<DevToolsClient> websocket_client,
                       std::vector<std::unique_ptr<DevToolsEventListener>>
                           devtools_event_listeners,
                       std::optional<MobileDevice> mobile_device,
                       std::string page_load_strategy,
                       bool autoaccept_beforeunload,
                       bool enable_extension_targets)
    : mobile_device_(std::move(mobile_device)),
      browser_info_(std::move(browser_info)),
      window_types_(std::move(window_types)),
      devtools_websocket_client_(std::move(websocket_client)),
      autoaccept_beforeunload_(autoaccept_beforeunload),
      devtools_event_listeners_(std::move(devtools_event_listeners)),
      page_load_strategy_(page_load_strategy),
      enable_extension_targets_(enable_extension_targets) {
  window_types_.insert(WebViewInfo::kTab);
  window_types_.insert(WebViewInfo::kApp);
  tab_tracker_ = std::make_unique<TabTracker>(devtools_websocket_client_.get(),
                                              &web_views_);
}

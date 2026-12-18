// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/hung_renderer/hung_renderer_dialog_android.h"

#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

#include "base/android/device_info.h"
#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/ui/android/hung_renderer/hung_renderer_dialog_bridge.h"
#include "chrome/browser/ui/android/hung_renderer/hung_renderer_tab_tracker.h"
#include "chrome/grit/generated_resources.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/result_codes.h"
#include "ui/base/l10n/l10n_util.h"

// static
void HungRendererDialogAndroid::Show(
    content::WebContents* contents,
    content::RenderWidgetHost* render_widget_host,
    base::RepeatingClosure hang_monitor_restarter) {
  if (!contents || !render_widget_host || !render_widget_host->GetProcess() ||
      !base::android::device_info::is_desktop() ||
      !base::FeatureList::IsEnabled(
          chrome::android::kHungRendererDialogAndroid)) {
    return;
  }
  GetOrCreateForWebContents(contents)->OnRendererUnresponsive(
      render_widget_host, std::move(hang_monitor_restarter));
}

// static
void HungRendererDialogAndroid::Hide(
    content::WebContents* contents,
    const content::RenderWidgetHost* render_widget_host) {
  auto* controller = contents ? FromWebContents(contents) : nullptr;
  if (controller && controller->render_widget_host_ == render_widget_host) {
    controller->CloseDialogWithNoAction();
  }
}

// static
bool HungRendererDialogAndroid::IsShowingForWebContentsForTesting(
    const content::WebContents* contents) {
  const auto* controller = contents ? FromWebContents(contents) : nullptr;
  return controller && controller->is_showing_;
}

HungRendererDialogAndroid::HungRendererDialogAndroid(
    content::WebContents* web_contents)
    : content::WebContentsUserData<HungRendererDialogAndroid>(*web_contents),
      tab_tracker_(
          base::BindRepeating(
              &HungRendererDialogAndroid::CloseDialogWithNoAction,
              base::Unretained(this)),
          base::BindRepeating(&HungRendererDialogAndroid::RestartHangTimer,
                              base::Unretained(this),
                              /*dismiss_dialog=*/true)),
      bridge_(HungRendererDialogBridge::Create(this)) {}

HungRendererDialogAndroid::~HungRendererDialogAndroid() {
  CloseDialogWithNoAction();
}

void HungRendererDialogAndroid::SetBridgeForTesting(
    std::unique_ptr<HungRendererDialogBridge> bridge) {
  CHECK(bridge);
  CHECK(!is_showing_);
  bridge_ = std::move(bridge);
}

void HungRendererDialogAndroid::OnRendererUnresponsive(
    content::RenderWidgetHost* render_widget_host,
    base::RepeatingClosure hang_monitor_restarter) {
  if (is_showing_) {
    return;
  }
  render_widget_host_ = render_widget_host;
  hang_monitor_restarter_ = std::move(hang_monitor_restarter);
  process_observation_.Observe(render_widget_host_->GetProcess());
  widget_observation_.Observe(render_widget_host_.get());

  content::WebContents* web_contents = &GetWebContents();
  HungRendererTabTracker::HungPages pages = tab_tracker_.CollectAndObserve(
      web_contents, render_widget_host_->GetProcess());
  const size_t page_count = pages.titles.size();
  is_showing_ = true;
  if (!bridge_->Show(
          web_contents->GetTopLevelNativeWindow(),
          l10n_util::GetPluralStringFUTF16(
              IDS_BROWSER_HANGMONITOR_RENDERER_TITLE, page_count),
          l10n_util::GetPluralStringFUTF16(IDS_BROWSER_HANGMONITOR_RENDERER,
                                           page_count),
          l10n_util::GetStringUTF16(IDS_BROWSER_HANGMONITOR_RENDERER_WAIT),
          l10n_util::GetPluralStringFUTF16(IDS_BROWSER_HANGMONITOR_RENDERER_END,
                                           page_count),
          pages.titles, pages.favicons)) {
    if (is_showing_) {
      RestartHangTimer(/*dismiss_dialog=*/false);
    }
  }
}

void HungRendererDialogAndroid::OnWait() {
  RestartHangTimer(/*dismiss_dialog=*/false);
}

void HungRendererDialogAndroid::OnExitPages() {
  content::RenderProcessHost* rph =
      render_widget_host_ ? render_widget_host_->GetProcess() : nullptr;
  ResetState();
  if (rph) {
    // Shutdown(RESULT_CODE_HUNG) terminates via Android AMS even if the
    // renderer IO thread is blocked, emitting Reporting API reason
    // "unresponsive" without inflating CrashMetricsReporter crash or OOM
    // counts.
    rph->Shutdown(content::RESULT_CODE_HUNG);
  }
}

void HungRendererDialogAndroid::OnUserDismissed() {
  RestartHangTimer(/*dismiss_dialog=*/false);
}

void HungRendererDialogAndroid::OnSystemDismissed() {
  RestartHangTimer(/*dismiss_dialog=*/false);
}

void HungRendererDialogAndroid::CloseDialogWithNoAction() {
  const bool was_showing = is_showing_;
  ResetState();
  if (was_showing) {
    bridge_->Dismiss();
  }
}

void HungRendererDialogAndroid::RestartHangTimer(bool dismiss_dialog) {
  const bool was_showing = is_showing_;
  base::RepeatingClosure restarter = std::move(hang_monitor_restarter_);
  ResetState();
  if (dismiss_dialog && was_showing) {
    bridge_->Dismiss();
  }
  if (restarter) {
    restarter.Run();
  }
}

void HungRendererDialogAndroid::ResetState() {
  is_showing_ = false;
  process_observation_.Reset();
  widget_observation_.Reset();
  tab_tracker_.Reset();
  render_widget_host_ = nullptr;
  hang_monitor_restarter_.Reset();
}

void HungRendererDialogAndroid::RenderProcessExited(
    content::RenderProcessHost* host,
    const content::ChildProcessTerminationInfo& info) {
  CloseDialogWithNoAction();
}

void HungRendererDialogAndroid::RenderProcessHostDestroyed(
    content::RenderProcessHost* host) {
  CloseDialogWithNoAction();
}

void HungRendererDialogAndroid::RenderWidgetHostDestroyed(
    content::RenderWidgetHost* widget_host) {
  CloseDialogWithNoAction();
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(HungRendererDialogAndroid);

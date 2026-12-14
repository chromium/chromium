// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/sensitive_data_taint.h"

#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/no_destructor.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/document_user_data.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/weak_document_ptr.h"

namespace actor {

namespace {

using DocumentTaintedCallbackList =
    base::RepeatingCallbackList<void(content::RenderFrameHost&)>;

DocumentTaintedCallbackList& GetDocumentTaintedCallbacks() {
  static base::NoDestructor<DocumentTaintedCallbackList> callbacks;
  return *callbacks;
}

// Attached to documents that an actor tool filled sensitive values into.
class SensitiveDataTaint
    : public content::DocumentUserData<SensitiveDataTaint> {
 public:
  ~SensitiveDataTaint() override = default;

 private:
  explicit SensitiveDataTaint(content::RenderFrameHost* rfh)
      : DocumentUserData(rfh) {}

  friend DocumentUserData;
  DOCUMENT_USER_DATA_KEY_DECL();
};

DOCUMENT_USER_DATA_KEY_IMPL(SensitiveDataTaint);

}  // namespace

void TaintDocument(content::RenderFrameHost& rfh) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (IsDocumentTainted(rfh)) {
    return;
  }
  SensitiveDataTaint::CreateForCurrentDocument(&rfh);
  GetDocumentTaintedCallbacks().Notify(rfh);
}

base::CallbackListSubscription RegisterDocumentTaintedCallback(
    base::RepeatingCallback<void(content::RenderFrameHost&)> callback) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  return GetDocumentTaintedCallbacks().Add(std::move(callback));
}

void TaintAllDocumentsInPage(content::RenderFrameHost& rfh) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  std::vector<content::WeakDocumentPtr> newly_tainted;
  rfh.GetOutermostMainFrame()->ForEachRenderFrameHost(
      [&newly_tainted](content::RenderFrameHost* frame) {
        if (IsDocumentTainted(*frame)) {
          return;
        }
        SensitiveDataTaint::CreateForCurrentDocument(frame);
        newly_tainted.push_back(frame->GetWeakDocumentPtr());
      });
  for (const content::WeakDocumentPtr& document : newly_tainted) {
    if (content::RenderFrameHost* frame = document.AsRenderFrameHostIfValid()) {
      GetDocumentTaintedCallbacks().Notify(*frame);
    }
  }
}

bool IsDocumentTainted(const content::RenderFrameHost& rfh) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  return SensitiveDataTaint::GetForCurrentDocument(&rfh) != nullptr;
}

bool CanScriptReachTaintedDocument(content::RenderFrameHost& rfh) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  // Script can access same-origin frames anywhere in its page. Checking every
  // frame, whatever its origin, errs on the side of blocking.
  bool reachable = false;
  rfh.GetOutermostMainFrame()->ForEachRenderFrameHostWithAction(
      [&reachable](content::RenderFrameHost* frame) {
        if (IsDocumentTainted(*frame)) {
          reachable = true;
          return content::RenderFrameHost::FrameIterationAction::kStop;
        }
        return content::RenderFrameHost::FrameIterationAction::kContinue;
      });
  if (reachable) {
    return true;
  }

  // Script can also access other windows of its browsing context group, such
  // as its opener or popups it opened, and their frames, as long as they are
  // same-origin, which requires them to share its process. Documents that
  // aren't active, e.g. in the back/forward cache, can't be scripted.
  content::SiteInstance* site_instance = rfh.GetSiteInstance();
  rfh.GetProcess()->ForEachRenderFrameHost(
      [&reachable, site_instance](content::RenderFrameHost* frame) {
        if (!reachable && frame->IsActive() && IsDocumentTainted(*frame) &&
            site_instance->IsRelatedSiteInstance(frame->GetSiteInstance())) {
          reachable = true;
        }
      });
  return reachable;
}

}  // namespace actor

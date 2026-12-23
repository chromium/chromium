// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/test_utils.h"

#include <algorithm>
#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "chrome/browser/actor/tools/click_tool_request.h"
#include "chrome/browser/ttc/core/output_volume_monitor.h"
#include "chrome/browser/ttc/core/session_controller.h"
#include "components/actor/core/safety_list_manager.h"
#include "components/actor/core/shared_types.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/content/browser/page_context_eligibility.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_api.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"

namespace ttc {

namespace {

bool IsIneligibleTestUrl(std::string_view host, std::string_view path) {
  return host.contains("ineligible") || path.contains("ineligible");
}

bool IsConditionalTestHost(std::string_view host) {
  return host.contains("conditional");
}

bool HasBlockingFrameMetadata(
    const std::vector<optimization_guide::FrameMetadata>& frame_metadata) {
  for (const optimization_guide::FrameMetadata& frame : frame_metadata) {
    if (IsIneligibleTestUrl(frame.host, frame.path)) {
      return true;
    }
    for (const optimization_guide::MetaTag& tag : frame.meta_tags) {
      if (tag.name == "block-context" && tag.content == "true") {
        return true;
      }
    }
  }
  return false;
}

constexpr optimization_guide::PageContextEligibilityAPI kTestEligibilityApi = {
    .IsPageContextEligible =
        [](const std::string& host,
           const std::string& path,
           const std::vector<optimization_guide::FrameMetadata>&
               frame_metadata) {
          return !IsIneligibleTestUrl(host, path) &&
                 !HasBlockingFrameMetadata(frame_metadata);
        },
    .IsPageContextEligibleWithAccount =
        [](const std::string& host,
           const std::string& path,
           const std::string&,
           const std::vector<optimization_guide::FrameMetadata>&
               frame_metadata) {
          return !IsIneligibleTestUrl(host, path) &&
                 !HasBlockingFrameMetadata(frame_metadata);
        },
    .ShouldReextractPageContext =
        [](const std::string&,
           const std::string&,
           const std::vector<std::string>&) { return false; },
    .GetMetaTagNamesAffectingEligibility =
        [](std::string_view,
           std::string_view,
           const std::vector<optimization_guide::FrameMetadata>&) {
          return optimization_guide::StringViewSpan{};
        },
    .CheckPageEligibility =
        [](const std::vector<optimization_guide::FrameUrl>& frames) {
          if (std::ranges::any_of(frames, [](const auto& frame) {
                return IsIneligibleTestUrl(frame.host, frame.path);
              })) {
            return optimization_guide::PageEligibilityResult{
                .status = optimization_guide::PageEligibility::kIneligible};
          }
          if (std::ranges::any_of(frames, &IsConditionalTestHost,
                                  &optimization_guide::FrameUrl::host)) {
            return optimization_guide::PageEligibilityResult{
                .status = optimization_guide::PageEligibility::
                    kConditionalOnMetaTags};
          }
          return optimization_guide::PageEligibilityResult{
              .status = optimization_guide::PageEligibility::kEligible};
        },
};

}  // namespace

MockConversation::MockConversation() = default;

MockConversation::~MockConversation() = default;

FakeSessionViewDelegate::FakeSessionViewDelegate() = default;

FakeSessionViewDelegate::~FakeSessionViewDelegate() = default;

Profile* FakeSessionViewDelegate::GetProfile() {
  return profile_;
}

BrowserWindowInterface* FakeSessionViewDelegate::GetBrowserWindowInterface() {
  return nullptr;
}

content::WebContents* FakeSessionViewDelegate::GetVoiceFocusedWebContents() {
  return nullptr;
}

void FakeSessionViewDelegate::EndSessionAsync() {}

SessionLifecycle FakeSessionViewDelegate::GetSessionLifecycle() const {
  return session_lifecycle_;
}

bool FakeSessionViewDelegate::SetMicMuted(bool muted) {
  if (app_mic_muted_ == muted) {
    return false;
  }
  app_mic_muted_ = muted;
  return true;
}

bool FakeSessionViewDelegate::IsMicMuted() const {
  return app_mic_muted_;
}

Speaker FakeSessionViewDelegate::GetSpeaker() const {
  return Speaker::kIdle;
}

bool FakeSessionViewDelegate::CanSaveDebugTrace() const {
  return false;
}

void FakeSessionViewDelegate::SaveDebugTrace() {}

void FakeSessionViewDelegate::AnswerHotlConfirmationAsync(bool approved) {}

SessionJournal& FakeSessionViewDelegate::GetJournal() {
  NOTREACHED();
}

struct ScopedNullOutputVolumeMonitor::Impl {
  OutputVolumeMonitor::ScopedFactoryForTesting factory{base::BindRepeating(
      [](OutputVolumeMonitor::StateChangedCallback)
          -> std::unique_ptr<OutputVolumeMonitor> { return nullptr; })};
};

ScopedNullOutputVolumeMonitor::ScopedNullOutputVolumeMonitor()
    : impl_(std::make_unique<Impl>()) {}

ScopedNullOutputVolumeMonitor::~ScopedNullOutputVolumeMonitor() = default;

struct ScopedTestPageContextEligibility::Impl {
  Impl() {
    optimization_guide::PageContextEligibility::SetForTesting(&eligibility);
  }
  ~Impl() {
    optimization_guide::PageContextEligibility::SetForTesting(nullptr);
  }

  optimization_guide::PageContextEligibility eligibility{&kTestEligibilityApi};
};

ScopedTestPageContextEligibility::ScopedTestPageContextEligibility()
    : impl_(std::make_unique<Impl>()) {}

ScopedTestPageContextEligibility::~ScopedTestPageContextEligibility() = default;

void FlushMessageLoop() {
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

void TinyWait() {
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), TestTimeouts::tiny_timeout());
  run_loop.Run();
}

struct ScopedBlockedSafetyListLoad::Impl {
  struct SharedState : public base::RefCountedThreadSafe<SharedState> {
    base::WaitableEvent allow_load;
    base::WaitableEvent finished;
    std::atomic<bool> started{false};

   private:
    friend class base::RefCountedThreadSafe<SharedState>;
    ~SharedState() = default;
  };

  Impl() : shared(base::MakeRefCounted<SharedState>()) {
    actor::SafetyListManager::GetInstance()->SetLoadSafetyListsClosure(
        base::BindOnce(
            [](scoped_refptr<SharedState> state,
               base::OnceClosure on_started) -> std::optional<std::string> {
              state->started.store(true, std::memory_order_release);
              std::move(on_started).Run();
              base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
              state->allow_load.Wait();
              state->finished.Signal();
              return "{}";
            },
            shared, started_future.GetSequenceBoundCallback()));
  }

  ~Impl() { Release(); }

  void Release() {
    if (released) {
      return;
    }
    released = true;
    shared->allow_load.Signal();
    if (shared->started.load(std::memory_order_acquire)) {
      base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
      shared->finished.Wait();
    } else {
      actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                      "{}");
    }
  }

  scoped_refptr<SharedState> shared;
  base::test::TestFuture<void> started_future;
  bool released = false;
};

ScopedBlockedSafetyListLoad::ScopedBlockedSafetyListLoad()
    : impl_(std::make_unique<Impl>()) {}

ScopedBlockedSafetyListLoad::ScopedBlockedSafetyListLoad(
    ScopedBlockedSafetyListLoad&&) = default;

ScopedBlockedSafetyListLoad& ScopedBlockedSafetyListLoad::operator=(
    ScopedBlockedSafetyListLoad&&) = default;

ScopedBlockedSafetyListLoad::~ScopedBlockedSafetyListLoad() = default;

bool ScopedBlockedSafetyListLoad::WaitUntilStarted() {
  return impl_ && impl_->started_future.Wait();
}

void ScopedBlockedSafetyListLoad::Release() {
  if (impl_) {
    impl_->Release();
  }
}

std::string GetDocumentId(content::RenderFrameHost* rfh) {
  return optimization_guide::DocumentIdentifierUserData::
      GetOrCreateForCurrentDocument(rfh)
          ->serialized_token();
}

void ProcessToolCall(SessionController* session_controller,
                     ToolRequest tool_request,
                     ToolResponseCallback callback) {
  std::vector<PendingToolCall> batch;
  batch.emplace_back(std::move(tool_request), std::move(callback));
  session_controller->ProcessToolCallBatch(std::move(batch));
}

ToolRequest MakeClickRequest(std::string_view document_id,
                             int dom_node_id,
                             std::optional<bool> new_tab) {
  ToolRequest tool_request;
  tool_request.name = std::string(actor::ClickToolRequest::kModelFacingName);
  tool_request.arguments.Set(actor::ClickToolRequest::kDomNodeIdParam,
                             base::DictValue()
                                 .Set("document_id", document_id)
                                 .Set("dom_node_id", dom_node_id));
  if (new_tab.has_value()) {
    tool_request.arguments.Set("new_tab", *new_tab);
  }
  return tool_request;
}

ToolRequest MakeClickRequest(const actor::DomNode& node,
                             std::optional<bool> new_tab) {
  return MakeClickRequest(node.document_identifier, node.node_id, new_tab);
}

ToolResponse RunClick(SessionController* session_controller,
                      std::string_view document_id,
                      int dom_node_id,
                      std::optional<bool> new_tab) {
  // Start a fresh model turn so prior tool errors do not cancel this call.
  session_controller->OnModelTurnStarted();
  base::test::TestFuture<ToolResponse> future;
  ProcessToolCall(session_controller,
                  MakeClickRequest(document_id, dom_node_id, new_tab),
                  future.GetCallback());
  return future.Take();
}

ToolResponse RunClick(SessionController* session_controller,
                      const actor::DomNode& node,
                      std::optional<bool> new_tab) {
  return RunClick(session_controller, node.document_identifier, node.node_id,
                  new_tab);
}

}  // namespace ttc

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/test_utils.h"

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/test_timeouts.h"
#include "chrome/browser/ttc/core/output_volume_monitor.h"
#include "components/optimization_guide/content/browser/page_context_eligibility.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_api.h"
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

}  // namespace ttc

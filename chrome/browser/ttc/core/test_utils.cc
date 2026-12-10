// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/test_utils.h"

#include <memory>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/test_timeouts.h"
#include "chrome/browser/ttc/core/output_volume_monitor.h"
#include "content/public/browser/web_contents.h"

namespace ttc {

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

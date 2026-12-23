// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_TEST_UTILS_H_
#define CHROME_BROWSER_TTC_CORE_TEST_UTILS_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/memory/raw_ptr.h"
#include "chrome/browser/ttc/core/session_view_delegate.h"
#include "chrome/browser/ttc/core/states.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/ttc/app/public/conversation.h"
#include "components/ttc/app/public/page_context_types.h"
#include "components/ttc/app/public/session_journal.h"
#include "components/ttc/app/public/tool_types.h"
#include "testing/gmock/include/gmock/gmock.h"

// Asserts that `response` (a `ttc::ToolResponse`) is an error and expects its
// code to be `expected_code`. Must be used in a void-returning function.
#define EXPECT_TOOL_ERROR(response, expected_code)               \
  do {                                                           \
    const ::ttc::ToolResponse& ttc_tool_response_ = (response);  \
    ASSERT_FALSE(ttc_tool_response_.Ok());                       \
    EXPECT_EQ(ttc_tool_response_.error().code, (expected_code)); \
  } while (0)

namespace actor {
struct DomNode;
}  // namespace actor

namespace content {
class RenderFrameHost;
}  // namespace content

namespace ttc {

class SessionController;

class MockConversation : public Conversation {
 public:
  MockConversation();
  ~MockConversation() override;

  MOCK_METHOD(void, Start, (), (override));
  MOCK_METHOD(void, Stop, (), (override));
  MOCK_METHOD(void, SendTextInput, (const std::string&), (override));
  MOCK_METHOD(void, SendContextUpdate, (PageContextUpdate), (override));
  MOCK_METHOD(void, OnPageContextInvalidated, (), (override));
  MOCK_METHOD(void, SetMicMuted, (bool), (override));
  MOCK_METHOD(void, SetHotlAudioSink, (HotlAudioSinkCallback), (override));
  MOCK_METHOD(void, SetAudioCaptureTap, (AudioCaptureTapCallback), (override));
  MOCK_METHOD(SessionJournal&, GetJournal, (), (override));
};

// A SessionViewDelegate whose state tests set directly.
class FakeSessionViewDelegate : public SessionViewDelegate {
 public:
  FakeSessionViewDelegate();
  ~FakeSessionViewDelegate() override;

  void set_profile(Profile* profile) { profile_ = profile; }
  void set_session_lifecycle(SessionLifecycle lifecycle) {
    session_lifecycle_ = lifecycle;
  }
  void set_app_mic_muted(bool muted) { app_mic_muted_ = muted; }

  // SessionViewDelegate:
  Profile* GetProfile() override;
  BrowserWindowInterface* GetBrowserWindowInterface() override;
  content::WebContents* GetVoiceFocusedWebContents() override;
  void EndSessionAsync() override;
  SessionLifecycle GetSessionLifecycle() const override;
  bool SetMicMuted(bool muted) override;
  bool IsMicMuted() const override;
  Speaker GetSpeaker() const override;
  bool CanSaveDebugTrace() const override;
  void SaveDebugTrace() override;
  void AnswerHotlConfirmationAsync(bool approved) override;
  SessionJournal& GetJournal() override;

 private:
  raw_ptr<Profile> profile_ = nullptr;
  SessionLifecycle session_lifecycle_ = SessionLifecycle::kInitializing;
  bool app_mic_muted_ = false;
};

// Suppresses OutputVolumeMonitor creation in unrelated tests so they do not
// read host OS audio mixers (macOS/Windows/Linux) or emit fake-CRAS journal
// noise and timers (ChromeOS).
class ScopedNullOutputVolumeMonitor {
 public:
  ScopedNullOutputVolumeMonitor();
  ScopedNullOutputVolumeMonitor(const ScopedNullOutputVolumeMonitor&) = delete;
  ScopedNullOutputVolumeMonitor& operator=(
      const ScopedNullOutputVolumeMonitor&) = delete;
  ~ScopedNullOutputVolumeMonitor();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// Installs a deterministic test `optimization_guide::PageContextEligibility`
// singleton for the lifetime of this object. Hosts or paths containing
// "ineligible" and frames with a `block-context=true` meta tag are marked
// ineligible; hosts containing "conditional" return `kConditionalOnMetaTags`
// from `CheckPageEligibility()`.
class ScopedTestPageContextEligibility {
 public:
  ScopedTestPageContextEligibility();
  ScopedTestPageContextEligibility(const ScopedTestPageContextEligibility&) =
      delete;
  ScopedTestPageContextEligibility& operator=(
      const ScopedTestPageContextEligibility&) = delete;
  ~ScopedTestPageContextEligibility();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// Flushes all tasks currently queued on the default sequenced task runner.
void FlushMessageLoop();

// Runs the message loop for a short amount of time. Useful to check something
// doesn't happen but, since it can't prove the thing won't happen later, use
// this only when there's no event to wait on.
void TinyWait();

// Holds the next `actor::SafetyListManager` load open until `Release()` is
// called or this object is destroyed.
//
// `actor::SafetyListManager` is a process-wide singleton holding JSON
// allow/block rules for actor navigations and actions (delivered in production
// via Component Updater as `ActorSafetyLists/listdata.json` by
// `ActorSafetyListsComponentInstallerPolicy` and parsed lazily on a worker
// thread on the first lookup). TTC queries it asynchronously via
// `GetPageRestriction()` and `GetPageRestrictionForNavigation()` to gate page
// context sharing and click/navigation destination URLs.
//
// This helper exists only to pause that async load so tests can exercise
// mid-check cancellation (such as session end, tab switch, or navigation). It
// replaces the pending loader closure with one that blocks and returns `"{}"`,
// which overwrites any unparsed test rules while leaving already-parsed rules
// unchanged (resolving to `Decision::kNone` when no rules are loaded).
// Destruction always unblocks the worker thread and, if the load had already
// started, waits for it to exit the wait before returning.
class ScopedBlockedSafetyListLoad {
 public:
  ScopedBlockedSafetyListLoad();
  ScopedBlockedSafetyListLoad(ScopedBlockedSafetyListLoad&&);
  ScopedBlockedSafetyListLoad& operator=(ScopedBlockedSafetyListLoad&&);
  ~ScopedBlockedSafetyListLoad();

  // Waits until the blocked safety list load starts on the worker thread.
  [[nodiscard]] bool WaitUntilStarted();

  // Unblocks the worker thread and waits for it to finish waiting if started.
  void Release();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// Returns the serialized APC document identifier for `rfh`'s current document.
std::string GetDocumentId(content::RenderFrameHost* rfh);

// Passes `tool_request` to `session_controller` as a batch of one call.
void ProcessToolCall(SessionController* session_controller,
                     ToolRequest tool_request,
                     ToolResponseCallback callback);

// Builds a `click` tool request targeting `(document_id, dom_node_id)`.
ToolRequest MakeClickRequest(std::string_view document_id,
                             int dom_node_id,
                             std::optional<bool> new_tab = false);
ToolRequest MakeClickRequest(const actor::DomNode& node,
                             std::optional<bool> new_tab = false);

// Dispatches a `click` tool call and waits for its response.
ToolResponse RunClick(SessionController* session_controller,
                      std::string_view document_id,
                      int dom_node_id,
                      std::optional<bool> new_tab = false);
ToolResponse RunClick(SessionController* session_controller,
                      const actor::DomNode& node,
                      std::optional<bool> new_tab = false);

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_TEST_UTILS_H_

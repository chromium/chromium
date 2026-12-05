// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/web_modal/web_contents_modal_dialog_manager.h"

#include <array>
#include <cstddef>
#include <map>
#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "build/build_config.h"
#include "components/web_modal/single_web_contents_dialog_manager.h"
#include "components/web_modal/test_web_contents_modal_dialog_host.h"
#include "components/web_modal/test_web_contents_modal_dialog_manager_delegate.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/native_ui_types.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_MAC)
#include "components/web_modal/web_contents_modal_dialog_manager_unittest_mac_helper.h"
#endif

namespace web_modal {

namespace {

class MockObserver : public WebContentsModalDialogManager::Observer {
 public:
  MockObserver() = default;
  ~MockObserver() override = default;

  MOCK_METHOD(void, OnWillShow, (), (override));
};

}  // namespace

// Tracks persistent state changes of the native WC-modal dialog manager.
class NativeManagerTracker {
 public:
  enum DialogState {
    UNKNOWN,
    NOT_SHOWN,
    SHOWN,
    HIDDEN,
    CLOSED
  };

  NativeManagerTracker() = default;

  void SetState(DialogState state) {
    state_ = state;
    if (state_ == SHOWN) {
      ++shown_times_;
      host_at_last_show_ = last_host_;
    }
  }

  bool was_shown() { return shown_times_ > 0; }
  void RecordHostChanged(WebContentsModalDialogHost* host) {
    ++host_changed_times_;
    last_host_ = host;
  }

  DialogState state_ = DialogState::UNKNOWN;
  int shown_times_ = 0;
  int host_changed_times_ = 0;
  raw_ptr<WebContentsModalDialogHost> last_host_ = nullptr;
  raw_ptr<WebContentsModalDialogHost> host_at_last_show_ = nullptr;
};

class TestNativeWebContentsModalDialogManager
    : public SingleWebContentsDialogManager {
 public:
  TestNativeWebContentsModalDialogManager(
      gfx::NativeWindow dialog,
      SingleWebContentsDialogManagerDelegate* delegate,
      NativeManagerTracker* tracker)
      : delegate_(delegate),
        dialog_(dialog),
        tracker_(tracker) {
    if (tracker_)
      tracker_->SetState(NativeManagerTracker::NOT_SHOWN);
  }

  TestNativeWebContentsModalDialogManager(
      const TestNativeWebContentsModalDialogManager&) = delete;
  TestNativeWebContentsModalDialogManager& operator=(
      const TestNativeWebContentsModalDialogManager&) = delete;

  void Show() override {
    if (tracker_)
      tracker_->SetState(NativeManagerTracker::SHOWN);
    if (show_callback_) {
      std::move(show_callback_).Run();
    }
  }
  void Hide() override {
    if (tracker_)
      tracker_->SetState(NativeManagerTracker::HIDDEN);
  }
  void Close() override {
    if (tracker_) {
      tracker_->SetState(NativeManagerTracker::CLOSED);
      tracker_ = nullptr;
    }
    delegate_->WillClose(dialog_);
  }
  void Focus() override {}
  void Pulse() override {}
  void HostChanged(WebContentsModalDialogHost* new_host) override {
    if (tracker_) {
      tracker_->RecordHostChanged(new_host);
    }
    if (host_changed_callback_) {
      std::move(host_changed_callback_).Run();
    }
  }
  gfx::NativeWindow dialog() override { return dialog_; }
  bool IsActive() const override { return is_active_; }

  void StopTracking() { tracker_ = nullptr; }
  void SetIsActive(bool is_active) { is_active_ = is_active; }
  void SetHostChangedCallback(base::OnceClosure callback) {
    host_changed_callback_ = std::move(callback);
  }
  void SetShowCallback(base::OnceClosure callback) {
    show_callback_ = std::move(callback);
  }

 private:
  raw_ptr<SingleWebContentsDialogManagerDelegate> delegate_;
  gfx::NativeWindow dialog_;
  raw_ptr<NativeManagerTracker> tracker_;
  bool is_active_;
  base::OnceClosure host_changed_callback_;
  base::OnceClosure show_callback_;
};

class WebContentsModalDialogManagerTest
    : public content::RenderViewHostTestHarness {
 public:
  WebContentsModalDialogManagerTest() = default;

  WebContentsModalDialogManagerTest(const WebContentsModalDialogManagerTest&) =
      delete;
  WebContentsModalDialogManagerTest& operator=(
      const WebContentsModalDialogManagerTest&) = delete;

  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();

    delegate = std::make_unique<TestWebContentsModalDialogManagerDelegate>();
    WebContentsModalDialogManager::CreateForWebContents(web_contents());
    manager = WebContentsModalDialogManager::FromWebContents(web_contents());
    manager->SetDelegate(delegate.get());
    test_api =
        std::make_unique<WebContentsModalDialogManager::TestApi>(manager);
  }

  void TearDown() override {
#if BUILDFLAG(IS_MAC)
    TearDownFakeNativeWindowsForTesting();
#endif
    manager = nullptr;
    test_api.reset();
    content::RenderViewHostTestHarness::TearDown();
  }

  void DestroyWebContents() {
    manager = nullptr;
    test_api.reset();
    DeleteContents();
  }

 protected:
  gfx::NativeWindow MakeFakeDialog() {
#if BUILDFLAG(IS_MAC)
    return FakeNativeWindowForTesting();
#else
    // WebContentsModalDialogManager treats the dialog window as an opaque
    // type, so creating fake dialog windows using reinterpret_cast is valid.
    return reinterpret_cast<gfx::NativeWindow>(next_dialog_id++);
#endif
  }

#if !BUILDFLAG(IS_MAC)
  int next_dialog_id = 1;
#endif
  std::unique_ptr<TestWebContentsModalDialogManagerDelegate> delegate;
  raw_ptr<WebContentsModalDialogManager> manager = nullptr;
  std::unique_ptr<WebContentsModalDialogManager::TestApi> test_api;
};

// Test that the dialog is shown immediately when the delegate indicates the web
// contents is visible.
TEST_F(WebContentsModalDialogManagerTest, WebContentsVisible) {
  // Dialog should be shown while WebContents is visible.
  const gfx::NativeWindow dialog = MakeFakeDialog();

  NativeManagerTracker tracker;
  TestNativeWebContentsModalDialogManager* native_manager =
      new TestNativeWebContentsModalDialogManager(dialog, manager, &tracker);
  manager->ShowDialogWithManager(dialog, base::WrapUnique(native_manager));

  EXPECT_EQ(NativeManagerTracker::SHOWN, tracker.state_);
  EXPECT_TRUE(manager->IsDialogActive());
  EXPECT_TRUE(delegate->web_contents_blocked());
  EXPECT_TRUE(tracker.was_shown());

  native_manager->StopTracking();
}

// Test that setting a new delegate correctly synchronizes the blocked state
// if a dialog is currently active. This is crucial for split-view window moves.
TEST_F(WebContentsModalDialogManagerTest, SetDelegateSyncsBlockedState) {
  const gfx::NativeWindow dialog = MakeFakeDialog();

  NativeManagerTracker tracker;
  TestNativeWebContentsModalDialogManager* native_manager =
      new TestNativeWebContentsModalDialogManager(dialog, manager, &tracker);
  manager->ShowDialogWithManager(dialog, base::WrapUnique(native_manager));

  EXPECT_TRUE(manager->IsDialogActive());
  EXPECT_TRUE(delegate->web_contents_blocked());

  auto new_delegate =
      std::make_unique<TestWebContentsModalDialogManagerDelegate>();
  EXPECT_FALSE(new_delegate->web_contents_blocked());

  manager->SetDelegate(new_delegate.get());

  // The new delegate should be updated with the current blocked state.
  EXPECT_TRUE(new_delegate->web_contents_blocked());

  // Restore the original delegate so new_delegate doesn't dangle after
  // destruction.
  manager->SetDelegate(delegate.get());

  native_manager->StopTracking();
}

// Test that the dialog is not shown immediately when the delegate indicates the
// web contents is not visible.
TEST_F(WebContentsModalDialogManagerTest, WebContentsNotVisible) {
  // Dialog should not be shown while WebContents is not visible.
  delegate->set_web_contents_visible(false);

  const gfx::NativeWindow dialog = MakeFakeDialog();

  NativeManagerTracker tracker;
  TestNativeWebContentsModalDialogManager* native_manager =
      new TestNativeWebContentsModalDialogManager(dialog, manager, &tracker);
  manager->ShowDialogWithManager(dialog, base::WrapUnique(native_manager));

  EXPECT_EQ(NativeManagerTracker::NOT_SHOWN, tracker.state_);
  EXPECT_TRUE(manager->IsDialogActive());
  EXPECT_TRUE(delegate->web_contents_blocked());
  EXPECT_FALSE(tracker.was_shown());

  native_manager->StopTracking();
}

// Test that only the first of multiple dialogs is shown.
TEST_F(WebContentsModalDialogManagerTest, ShowDialogs) {
  const gfx::NativeWindow dialog1 = MakeFakeDialog();
  const gfx::NativeWindow dialog2 = MakeFakeDialog();
  const gfx::NativeWindow dialog3 = MakeFakeDialog();

  NativeManagerTracker tracker1;
  NativeManagerTracker tracker2;
  NativeManagerTracker tracker3;
  TestNativeWebContentsModalDialogManager* native_manager1 =
      new TestNativeWebContentsModalDialogManager(dialog1, manager, &tracker1);
  TestNativeWebContentsModalDialogManager* native_manager2 =
      new TestNativeWebContentsModalDialogManager(dialog2, manager, &tracker2);
  TestNativeWebContentsModalDialogManager* native_manager3 =
      new TestNativeWebContentsModalDialogManager(dialog3, manager, &tracker3);
  manager->ShowDialogWithManager(dialog1, base::WrapUnique(native_manager1));
  manager->ShowDialogWithManager(dialog2, base::WrapUnique(native_manager2));
  manager->ShowDialogWithManager(dialog3, base::WrapUnique(native_manager3));

  EXPECT_TRUE(delegate->web_contents_blocked());
  EXPECT_EQ(NativeManagerTracker::SHOWN, tracker1.state_);
  EXPECT_EQ(NativeManagerTracker::NOT_SHOWN, tracker2.state_);
  EXPECT_EQ(NativeManagerTracker::NOT_SHOWN, tracker3.state_);

  native_manager1->StopTracking();
  native_manager2->StopTracking();
  native_manager3->StopTracking();
}

// Test that the dialog is shown/hidden when the WebContents is shown/hidden.
TEST_F(WebContentsModalDialogManagerTest, VisibilityObservation) {
  const gfx::NativeWindow dialog = MakeFakeDialog();

  NativeManagerTracker tracker;
  TestNativeWebContentsModalDialogManager* native_manager =
      new TestNativeWebContentsModalDialogManager(dialog, manager, &tracker);
  manager->ShowDialogWithManager(dialog, base::WrapUnique(native_manager));

  EXPECT_TRUE(manager->IsDialogActive());
  EXPECT_TRUE(delegate->web_contents_blocked());
  EXPECT_EQ(NativeManagerTracker::SHOWN, tracker.state_);

  test_api->WebContentsVisibilityChanged(content::Visibility::HIDDEN);

  EXPECT_TRUE(manager->IsDialogActive());
  EXPECT_TRUE(delegate->web_contents_blocked());
  EXPECT_EQ(NativeManagerTracker::HIDDEN, tracker.state_);

  test_api->WebContentsVisibilityChanged(content::Visibility::VISIBLE);

  EXPECT_TRUE(manager->IsDialogActive());
  EXPECT_TRUE(delegate->web_contents_blocked());
  EXPECT_EQ(NativeManagerTracker::SHOWN, tracker.state_);

  native_manager->StopTracking();
}

// Tests that the dialog shows when switching from occluded to visible.
TEST_F(WebContentsModalDialogManagerTest, OccludedToVisible) {
  const gfx::NativeWindow dialog = MakeFakeDialog();

  delegate->set_web_contents_visible(false);
  test_api->WebContentsVisibilityChanged(content::Visibility::OCCLUDED);

  NativeManagerTracker tracker;
  TestNativeWebContentsModalDialogManager* native_manager =
      new TestNativeWebContentsModalDialogManager(dialog, manager, &tracker);
  native_manager->SetIsActive(false);

  manager->ShowDialogWithManager(dialog, base::WrapUnique(native_manager));

  EXPECT_TRUE(manager->IsDialogActive());
  EXPECT_TRUE(delegate->web_contents_blocked());
  EXPECT_EQ(NativeManagerTracker::NOT_SHOWN, tracker.state_);

  test_api->WebContentsVisibilityChanged(content::Visibility::VISIBLE);

  EXPECT_TRUE(manager->IsDialogActive());
  EXPECT_TRUE(delegate->web_contents_blocked());
  EXPECT_EQ(NativeManagerTracker::SHOWN, tracker.state_);

  native_manager->StopTracking();
}

// Tests that the dialog is not shown when switching from visible to occluded.
// Regression test for crbug.com/350745485.
TEST_F(WebContentsModalDialogManagerTest, VisibleToOccluded) {
  const gfx::NativeWindow dialog = MakeFakeDialog();

  delegate->set_web_contents_visible(true);
  test_api->WebContentsVisibilityChanged(content::Visibility::VISIBLE);

  NativeManagerTracker tracker;
  TestNativeWebContentsModalDialogManager* native_manager =
      new TestNativeWebContentsModalDialogManager(dialog, manager, &tracker);

  manager->ShowDialogWithManager(dialog, base::WrapUnique(native_manager));

  EXPECT_TRUE(manager->IsDialogActive());
  EXPECT_TRUE(delegate->web_contents_blocked());
  EXPECT_EQ(NativeManagerTracker::SHOWN, tracker.state_);
  EXPECT_EQ(tracker.shown_times_, 1);

  // Simulate e.g. the user clicking on another window.
  native_manager->SetIsActive(false);
  test_api->WebContentsVisibilityChanged(content::Visibility::OCCLUDED);

  // The dialog should still be shown, but Show() should not have been called
  // again.
  EXPECT_TRUE(manager->IsDialogActive());
  EXPECT_TRUE(delegate->web_contents_blocked());
  EXPECT_EQ(NativeManagerTracker::SHOWN, tracker.state_);
  EXPECT_EQ(tracker.shown_times_, 1);

  native_manager->StopTracking();
}

// Test that the first dialog is always shown, regardless of the order in which
// dialogs are closed.
TEST_F(WebContentsModalDialogManagerTest, CloseDialogs) {
  // The front dialog is always shown regardless of dialog close order.
  const gfx::NativeWindow dialog1 = MakeFakeDialog();
  const gfx::NativeWindow dialog2 = MakeFakeDialog();
  const gfx::NativeWindow dialog3 = MakeFakeDialog();
  const gfx::NativeWindow dialog4 = MakeFakeDialog();

  NativeManagerTracker tracker1;
  NativeManagerTracker tracker2;
  NativeManagerTracker tracker3;
  NativeManagerTracker tracker4;
  TestNativeWebContentsModalDialogManager* native_manager1 =
      new TestNativeWebContentsModalDialogManager(dialog1, manager, &tracker1);
  TestNativeWebContentsModalDialogManager* native_manager2 =
      new TestNativeWebContentsModalDialogManager(dialog2, manager, &tracker2);
  TestNativeWebContentsModalDialogManager* native_manager3 =
      new TestNativeWebContentsModalDialogManager(dialog3, manager, &tracker3);
  TestNativeWebContentsModalDialogManager* native_manager4 =
      new TestNativeWebContentsModalDialogManager(dialog4, manager, &tracker4);
  manager->ShowDialogWithManager(dialog1, base::WrapUnique(native_manager1));
  manager->ShowDialogWithManager(dialog2, base::WrapUnique(native_manager2));
  manager->ShowDialogWithManager(dialog3, base::WrapUnique(native_manager3));
  manager->ShowDialogWithManager(dialog4, base::WrapUnique(native_manager4));

  native_manager1->Close();

  EXPECT_TRUE(manager->IsDialogActive());
  EXPECT_TRUE(delegate->web_contents_blocked());
  EXPECT_EQ(NativeManagerTracker::CLOSED, tracker1.state_);
  EXPECT_EQ(NativeManagerTracker::SHOWN, tracker2.state_);
  EXPECT_EQ(NativeManagerTracker::NOT_SHOWN, tracker3.state_);
  EXPECT_EQ(NativeManagerTracker::NOT_SHOWN, tracker4.state_);

  native_manager3->Close();

  EXPECT_TRUE(manager->IsDialogActive());
  EXPECT_TRUE(delegate->web_contents_blocked());
  EXPECT_EQ(NativeManagerTracker::CLOSED, tracker1.state_);
  EXPECT_EQ(NativeManagerTracker::SHOWN, tracker2.state_);
  EXPECT_EQ(NativeManagerTracker::CLOSED, tracker3.state_);
  EXPECT_EQ(NativeManagerTracker::NOT_SHOWN, tracker4.state_);
  EXPECT_FALSE(tracker3.was_shown());

  native_manager2->Close();

  EXPECT_TRUE(manager->IsDialogActive());
  EXPECT_TRUE(delegate->web_contents_blocked());
  EXPECT_EQ(NativeManagerTracker::CLOSED, tracker1.state_);
  EXPECT_EQ(NativeManagerTracker::CLOSED, tracker2.state_);
  EXPECT_EQ(NativeManagerTracker::CLOSED, tracker3.state_);
  EXPECT_EQ(NativeManagerTracker::SHOWN, tracker4.state_);
  EXPECT_FALSE(tracker3.was_shown());

  native_manager4->Close();

  EXPECT_FALSE(manager->IsDialogActive());
  EXPECT_FALSE(delegate->web_contents_blocked());
  EXPECT_EQ(NativeManagerTracker::CLOSED, tracker1.state_);
  EXPECT_EQ(NativeManagerTracker::CLOSED, tracker2.state_);
  EXPECT_EQ(NativeManagerTracker::CLOSED, tracker3.state_);
  EXPECT_EQ(NativeManagerTracker::CLOSED, tracker4.state_);
  EXPECT_TRUE(tracker1.was_shown());
  EXPECT_TRUE(tracker2.was_shown());
  EXPECT_FALSE(tracker3.was_shown());
  EXPECT_TRUE(tracker4.was_shown());
}

// Test that CloseAllDialogs does what it says.
TEST_F(WebContentsModalDialogManagerTest, CloseAllDialogs) {
  const int kWindowCount = 4;
  std::array<NativeManagerTracker, kWindowCount> trackers;
  std::array<TestNativeWebContentsModalDialogManager*, kWindowCount>
      native_managers;
  for (int i = 0; i < kWindowCount; i++) {
    const gfx::NativeWindow dialog = MakeFakeDialog();
    native_managers[i] =
        new TestNativeWebContentsModalDialogManager(
            dialog, manager, &(trackers[i]));
    manager->ShowDialogWithManager(dialog,
                                   base::WrapUnique(native_managers[i]));
  }

  for (int i = 0; i < kWindowCount; i++)
    EXPECT_NE(NativeManagerTracker::CLOSED, trackers[i].state_);

  test_api->CloseAllDialogs();

  EXPECT_FALSE(delegate->web_contents_blocked());
  EXPECT_FALSE(manager->IsDialogActive());
  for (int i = 0; i < kWindowCount; i++)
    EXPECT_EQ(NativeManagerTracker::CLOSED, trackers[i].state_);
}

// Test that dialogs are closed on cross-site WebContents navigation.
TEST_F(WebContentsModalDialogManagerTest, CloseOnNavigation) {
  const gfx::NativeWindow dialog = MakeFakeDialog();
  NativeManagerTracker tracker;
  TestNativeWebContentsModalDialogManager* native_manager =
      new TestNativeWebContentsModalDialogManager(dialog, manager, &tracker);
  manager->ShowDialogWithManager(dialog, base::WrapUnique(native_manager));

  NavigateAndCommit(GURL("https://example.com/"));
  EXPECT_EQ(NativeManagerTracker::CLOSED, tracker.state_);
  EXPECT_FALSE(manager->IsDialogActive());
}

// Test that Observer::OnWillShow() is called when ShowDialogWithManager() is
// invoked while observing, and not after RemoveObserver().
TEST_F(WebContentsModalDialogManagerTest, ObserverOnWillShow) {
  testing::StrictMock<MockObserver> observer;
  base::ScopedObservation<WebContentsModalDialogManager,
                          WebContentsModalDialogManager::Observer>
      observation(&observer);
  observation.Observe(manager);

  const gfx::NativeWindow dialog1 = MakeFakeDialog();
  EXPECT_CALL(observer, OnWillShow());
  manager->ShowDialogWithManager(
      dialog1, std::make_unique<TestNativeWebContentsModalDialogManager>(
                   dialog1, manager, nullptr));
  testing::Mock::VerifyAndClearExpectations(&observer);

  const gfx::NativeWindow dialog2 = MakeFakeDialog();
  EXPECT_CALL(observer, OnWillShow());
  manager->ShowDialogWithManager(
      dialog2, std::make_unique<TestNativeWebContentsModalDialogManager>(
                   dialog2, manager, nullptr));
  testing::Mock::VerifyAndClearExpectations(&observer);

  observation.Reset();

  const gfx::NativeWindow dialog3 = MakeFakeDialog();
  manager->ShowDialogWithManager(
      dialog3, std::make_unique<TestNativeWebContentsModalDialogManager>(
                   dialog3, manager, nullptr));

  test_api->CloseAllDialogs();
}

// Regression test for https://crbug.com/590077499: enqueuing additional modal
// dialogs synchronously inside HostChanged() reallocates `child_dialogs_` while
// UpdateDialogHost() is iterating the queue.
TEST_F(WebContentsModalDialogManagerTest,
       UpdateDialogHostReentrantEnqueueReallocatesQueue) {
  constexpr size_t kInitialCount = 4;
  constexpr size_t kExtraCount = 8;
  std::array<NativeManagerTracker, kInitialCount> initial_trackers;
  std::array<TestNativeWebContentsModalDialogManager*, kInitialCount>
      initial_managers;
  std::array<NativeManagerTracker, kExtraCount> extra_trackers;

  for (size_t i = 0; i < kInitialCount; ++i) {
    const gfx::NativeWindow dialog = MakeFakeDialog();
    initial_managers[i] = new TestNativeWebContentsModalDialogManager(
        dialog, manager, &initial_trackers[i]);
    manager->ShowDialogWithManager(dialog,
                                   base::WrapUnique(initial_managers[i]));
    EXPECT_EQ(initial_trackers[i].host_changed_times_, 1);
  }

  std::array<gfx::NativeWindow, kExtraCount> extra_dialogs;
  for (size_t i = 0; i < kExtraCount; ++i) {
    extra_dialogs[i] = MakeFakeDialog();
  }

  initial_managers[0]->SetHostChangedCallback(base::BindOnce(
      [](WebContentsModalDialogManager* mgr,
         const std::array<gfx::NativeWindow, kExtraCount>& dialogs,
         std::array<NativeManagerTracker, kExtraCount>* trackers) {
        for (size_t i = 0; i < kExtraCount; ++i) {
          mgr->ShowDialogWithManager(
              dialogs[i],
              std::make_unique<TestNativeWebContentsModalDialogManager>(
                  dialogs[i], mgr, &(*trackers)[i]));
        }
      },
      manager.get(), extra_dialogs, &extra_trackers));

  manager->UpdateDialogHost();

  for (size_t i = 0; i < kInitialCount; ++i) {
    EXPECT_EQ(initial_trackers[i].host_changed_times_, 2);
  }
  for (size_t i = 0; i < kExtraCount; ++i) {
    EXPECT_EQ(extra_trackers[i].host_changed_times_, 1);
  }

  test_api->CloseAllDialogs();
}

// Closing queued or active dialogs synchronously inside HostChanged() must not
// invalidate UpdateDialogHost() iteration, and any promoted dialog must receive
// the updated host before Show() is invoked.
TEST_F(WebContentsModalDialogManagerTest, UpdateDialogHostReentrantClose) {
  TestWebContentsModalDialogHost new_host{gfx::NativeView()};
  NativeManagerTracker tracker0;
  NativeManagerTracker tracker1;
  NativeManagerTracker tracker2;

  const gfx::NativeWindow dialog0 = MakeFakeDialog();
  const gfx::NativeWindow dialog1 = MakeFakeDialog();
  const gfx::NativeWindow dialog2 = MakeFakeDialog();

  auto* native_manager0 =
      new TestNativeWebContentsModalDialogManager(dialog0, manager, &tracker0);
  auto* native_manager1 =
      new TestNativeWebContentsModalDialogManager(dialog1, manager, &tracker1);
  auto* native_manager2 =
      new TestNativeWebContentsModalDialogManager(dialog2, manager, &tracker2);

  manager->ShowDialogWithManager(dialog0, base::WrapUnique(native_manager0));
  manager->ShowDialogWithManager(dialog1, base::WrapUnique(native_manager1));
  manager->ShowDialogWithManager(dialog2, base::WrapUnique(native_manager2));

  native_manager0->SetHostChangedCallback(base::BindOnce(
      [](TestNativeWebContentsModalDialogManager* mgr0,
         TestNativeWebContentsModalDialogManager* mgr1) {
        mgr1->Close();
        mgr0->Close();
      },
      native_manager0, native_manager1));

  delegate->set_web_contents_modal_dialog_host(&new_host);
  manager->UpdateDialogHost();

  EXPECT_EQ(tracker0.state_, NativeManagerTracker::CLOSED);
  EXPECT_EQ(tracker1.state_, NativeManagerTracker::CLOSED);
  EXPECT_FALSE(tracker1.was_shown());
  EXPECT_EQ(tracker2.state_, NativeManagerTracker::SHOWN);
  EXPECT_EQ(tracker0.host_changed_times_, 2);
  EXPECT_EQ(tracker1.host_changed_times_, 1);
  EXPECT_EQ(tracker2.host_changed_times_, 2);
  EXPECT_EQ(tracker2.host_at_last_show_, &new_host);
  EXPECT_TRUE(manager->IsDialogActive());

  delegate->set_web_contents_modal_dialog_host(nullptr);
  test_api->CloseAllDialogs();
}

// Closing a dialog synchronously inside ShowDialogWithManager() ->
// HostChanged() must erase the dialog rather than leaving it queued.
TEST_F(WebContentsModalDialogManagerTest,
       ShowDialogWithManagerReentrantCloseInHostChanged) {
  NativeManagerTracker tracker;
  const gfx::NativeWindow dialog = MakeFakeDialog();
  auto native_manager =
      std::make_unique<TestNativeWebContentsModalDialogManager>(dialog, manager,
                                                                &tracker);
  native_manager->SetHostChangedCallback(
      base::BindOnce(&TestNativeWebContentsModalDialogManager::Close,
                     base::Unretained(native_manager.get())));

  manager->ShowDialogWithManager(dialog, std::move(native_manager));

  EXPECT_EQ(tracker.state_, NativeManagerTracker::CLOSED);
  EXPECT_FALSE(tracker.was_shown());
  EXPECT_FALSE(manager->IsDialogActive());
  EXPECT_FALSE(delegate->web_contents_blocked());

  test_api->CloseAllDialogs();
}

// Enqueuing a second dialog synchronously inside ShowDialogWithManager() ->
// HostChanged() on an initially empty queue must still block WebContents
// interaction and show the front dialog once.
TEST_F(WebContentsModalDialogManagerTest,
       ShowDialogWithManagerReentrantEnqueueFromEmptyQueue) {
  NativeManagerTracker tracker0;
  NativeManagerTracker tracker1;
  const gfx::NativeWindow dialog0 = MakeFakeDialog();
  const gfx::NativeWindow dialog1 = MakeFakeDialog();

  auto native_manager0 =
      std::make_unique<TestNativeWebContentsModalDialogManager>(
          dialog0, manager, &tracker0);
  native_manager0->SetHostChangedCallback(base::BindOnce(
      [](WebContentsModalDialogManager* mgr, gfx::NativeWindow second_dialog,
         NativeManagerTracker* second_tracker) {
        mgr->ShowDialogWithManager(
            second_dialog,
            std::make_unique<TestNativeWebContentsModalDialogManager>(
                second_dialog, mgr, second_tracker));
      },
      manager.get(), dialog1, &tracker1));

  manager->ShowDialogWithManager(dialog0, std::move(native_manager0));

  EXPECT_EQ(tracker0.state_, NativeManagerTracker::SHOWN);
  EXPECT_EQ(tracker0.shown_times_, 1);
  EXPECT_EQ(tracker1.state_, NativeManagerTracker::NOT_SHOWN);
  EXPECT_TRUE(delegate->web_contents_blocked());

  test_api->CloseAllDialogs();
}

// Re-entrantly switching the delegate inside HostChanged() must not nest
// HostChanged() calls and must converge all queued dialogs to the latest host
// and synchronize blocked state with the new delegate.
TEST_F(WebContentsModalDialogManagerTest,
       UpdateDialogHostReentrantSetDelegateConvergesToLatestHost) {
  TestWebContentsModalDialogHost host_a{gfx::NativeView()};
  TestWebContentsModalDialogHost host_b{gfx::NativeView()};
  TestWebContentsModalDialogManagerDelegate new_delegate;
  new_delegate.set_web_contents_modal_dialog_host(&host_b);

  NativeManagerTracker tracker0;
  NativeManagerTracker tracker1;
  const gfx::NativeWindow dialog0 = MakeFakeDialog();
  const gfx::NativeWindow dialog1 = MakeFakeDialog();

  auto* native_manager0 =
      new TestNativeWebContentsModalDialogManager(dialog0, manager, &tracker0);
  auto* native_manager1 =
      new TestNativeWebContentsModalDialogManager(dialog1, manager, &tracker1);
  manager->ShowDialogWithManager(dialog0, base::WrapUnique(native_manager0));
  manager->ShowDialogWithManager(dialog1, base::WrapUnique(native_manager1));

  bool nested_host_changed_deferred = false;
  native_manager0->SetHostChangedCallback(base::BindOnce(
      [](WebContentsModalDialogManager* mgr,
         TestWebContentsModalDialogManagerDelegate* next_delegate,
         NativeManagerTracker* tracker,
         TestWebContentsModalDialogHost* expected_in_flight_host,
         bool* deferred) {
        mgr->SetDelegate(next_delegate);
        *deferred = (tracker->last_host_ == expected_in_flight_host);
      },
      manager.get(), &new_delegate, &tracker0, &host_a,
      &nested_host_changed_deferred));

  delegate->set_web_contents_modal_dialog_host(&host_a);
  manager->UpdateDialogHost();

  EXPECT_TRUE(nested_host_changed_deferred);
  EXPECT_EQ(tracker0.host_changed_times_, 3);
  EXPECT_EQ(tracker0.last_host_, &host_b);
  EXPECT_EQ(tracker1.host_changed_times_, 2);
  EXPECT_EQ(tracker1.last_host_, &host_b);
  EXPECT_TRUE(new_delegate.web_contents_blocked());

  delegate->set_web_contents_modal_dialog_host(nullptr);
  manager->SetDelegate(delegate.get());
  test_api->CloseAllDialogs();
}

// Re-entrantly hiding the WebContents inside Show() must defer Hide() until
// Show() unwinds rather than nesting Hide() inside Show().
TEST_F(WebContentsModalDialogManagerTest,
       ShowReentrantHideRunsAfterShowCompletes) {
  NativeManagerTracker tracker;
  const gfx::NativeWindow dialog = MakeFakeDialog();
  auto native_manager =
      std::make_unique<TestNativeWebContentsModalDialogManager>(dialog, manager,
                                                                &tracker);
  bool hide_deferred_during_show = false;
  native_manager->SetShowCallback(base::BindOnce(
      [](WebContentsModalDialogManager::TestApi* api,
         NativeManagerTracker* tracker_ptr, bool* deferred) {
        api->WebContentsVisibilityChanged(content::Visibility::HIDDEN);
        *deferred = (tracker_ptr->state_ == NativeManagerTracker::SHOWN);
      },
      test_api.get(), &tracker, &hide_deferred_during_show));

  manager->ShowDialogWithManager(dialog, std::move(native_manager));

  EXPECT_TRUE(hide_deferred_during_show);
  EXPECT_EQ(tracker.state_, NativeManagerTracker::HIDDEN);

  test_api->CloseAllDialogs();
}

// Re-entrantly destroying the WebContents inside Reconcile() -> HostChanged()
// must synchronously close all queued dialogs before
// ~WebContentsModalDialogManager() runs and unwind safely.
TEST_F(WebContentsModalDialogManagerTest,
       UpdateDialogHostReentrantWebContentsDestroyed) {
  NativeManagerTracker tracker0;
  NativeManagerTracker tracker1;
  const gfx::NativeWindow dialog0 = MakeFakeDialog();
  const gfx::NativeWindow dialog1 = MakeFakeDialog();

  auto* native_manager0 =
      new TestNativeWebContentsModalDialogManager(dialog0, manager, &tracker0);
  auto* native_manager1 =
      new TestNativeWebContentsModalDialogManager(dialog1, manager, &tracker1);
  manager->ShowDialogWithManager(dialog0, base::WrapUnique(native_manager0));
  manager->ShowDialogWithManager(dialog1, base::WrapUnique(native_manager1));

  native_manager0->SetHostChangedCallback(
      base::BindOnce(&WebContentsModalDialogManagerTest::DestroyWebContents,
                     base::Unretained(this)));

  manager->UpdateDialogHost();

  EXPECT_EQ(tracker0.state_, NativeManagerTracker::CLOSED);
  EXPECT_EQ(tracker1.state_, NativeManagerTracker::CLOSED);
  EXPECT_FALSE(delegate->web_contents_blocked());
}

// Re-entrantly calling CloseAllDialogs() inside Reconcile() -> HostChanged()
// must drain all dialogs and unblock the WebContents synchronously before
// CloseAllDialogs() returns.
TEST_F(WebContentsModalDialogManagerTest,
       UpdateDialogHostReentrantCloseAllDialogs) {
  NativeManagerTracker tracker0;
  NativeManagerTracker tracker1;
  const gfx::NativeWindow dialog0 = MakeFakeDialog();
  const gfx::NativeWindow dialog1 = MakeFakeDialog();

  auto* native_manager0 =
      new TestNativeWebContentsModalDialogManager(dialog0, manager, &tracker0);
  auto* native_manager1 =
      new TestNativeWebContentsModalDialogManager(dialog1, manager, &tracker1);
  manager->ShowDialogWithManager(dialog0, base::WrapUnique(native_manager0));
  manager->ShowDialogWithManager(dialog1, base::WrapUnique(native_manager1));

  bool drained_synchronously = false;
  native_manager0->SetHostChangedCallback(base::BindOnce(
      [](WebContentsModalDialogManager* mgr,
         WebContentsModalDialogManager::TestApi* api,
         TestWebContentsModalDialogManagerDelegate* dlg_delegate,
         NativeManagerTracker* t0, NativeManagerTracker* t1, bool* drained) {
        api->CloseAllDialogs();
        *drained = !mgr->IsDialogActive() &&
                   t0->state_ == NativeManagerTracker::CLOSED &&
                   t1->state_ == NativeManagerTracker::CLOSED &&
                   !dlg_delegate->web_contents_blocked();
      },
      manager.get(), test_api.get(), delegate.get(), &tracker0, &tracker1,
      &drained_synchronously));

  manager->UpdateDialogHost();

  EXPECT_TRUE(drained_synchronously);
  EXPECT_FALSE(manager->IsDialogActive());
  EXPECT_EQ(tracker0.state_, NativeManagerTracker::CLOSED);
  EXPECT_EQ(tracker1.state_, NativeManagerTracker::CLOSED);
  EXPECT_FALSE(delegate->web_contents_blocked());
}

// Re-entrantly enqueuing a dialog when CloseAllDialogs() unblocks the
// WebContents must still close that dialog before CloseAllDialogs() returns.
TEST_F(WebContentsModalDialogManagerTest,
       CloseAllDialogsReentrantEnqueueDuringUnblock) {
  class UnblockCallbackDelegate
      : public TestWebContentsModalDialogManagerDelegate {
   public:
    void SetWebContentsBlocked(content::WebContents* web_contents,
                               bool blocked) override {
      TestWebContentsModalDialogManagerDelegate::SetWebContentsBlocked(
          web_contents, blocked);
      if (!blocked && unblock_callback_) {
        std::move(unblock_callback_).Run();
      }
    }

    void SetUnblockCallback(base::OnceClosure callback) {
      unblock_callback_ = std::move(callback);
    }

   private:
    base::OnceClosure unblock_callback_;
  };

  UnblockCallbackDelegate callback_delegate;
  manager->SetDelegate(&callback_delegate);

  NativeManagerTracker tracker0;
  NativeManagerTracker tracker1;
  const gfx::NativeWindow dialog0 = MakeFakeDialog();
  const gfx::NativeWindow dialog1 = MakeFakeDialog();

  manager->ShowDialogWithManager(
      dialog0, std::make_unique<TestNativeWebContentsModalDialogManager>(
                   dialog0, manager, &tracker0));
  ASSERT_TRUE(callback_delegate.web_contents_blocked());

  callback_delegate.SetUnblockCallback(base::BindOnce(
      [](WebContentsModalDialogManager* mgr, gfx::NativeWindow next_dialog,
         NativeManagerTracker* next_tracker) {
        mgr->ShowDialogWithManager(
            next_dialog,
            std::make_unique<TestNativeWebContentsModalDialogManager>(
                next_dialog, mgr, next_tracker));
      },
      manager.get(), dialog1, &tracker1));

  test_api->CloseAllDialogs();

  EXPECT_EQ(tracker0.state_, NativeManagerTracker::CLOSED);
  EXPECT_EQ(tracker1.state_, NativeManagerTracker::CLOSED);
  EXPECT_FALSE(tracker1.was_shown());
  EXPECT_FALSE(manager->IsDialogActive());
  EXPECT_FALSE(callback_delegate.web_contents_blocked());

  manager->SetDelegate(delegate.get());
}

}  // namespace web_modal

// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/permissions/android/bluetooth_chooser_android.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/android/jni_string.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/mock_callback.h"
#include "components/permissions/android/bluetooth_chooser_android_delegate.h"
#include "components/permissions/constants.h"
#include "components/security_state/core/security_state.h"
#include "content/public/browser/bluetooth_chooser.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/android/window_android.h"
#include "url/gurl.h"

namespace permissions {

namespace {

using BluetoothChooserAndroidTest = content::RenderViewHostTestHarness;
using testing::_;

class FakeBluetoothChooserAndroidDelegate
    : public BluetoothChooserAndroidDelegate {
  base::android::ScopedJavaLocalRef<jobject> GetJavaObject() override {
    return base::android::ScopedJavaLocalRef<jobject>();
  }
  security_state::SecurityLevel GetSecurityLevel(
      content::WebContents* web_contents) override {
    return security_state::NONE;
  }
};

class TestWebContentsDelegate : public content::WebContentsDelegate {
 public:
  explicit TestWebContentsDelegate(base::RepeatingClosure on_open_url)
      : on_open_url_(std::move(on_open_url)) {}

  content::WebContents* OpenURLFromTab(
      content::WebContents* source,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback) override {
    opened_urls_.push_back(params.url);
    if (on_open_url_) {
      on_open_url_.Run();
    }
    return nullptr;
  }

  const std::vector<GURL>& opened_urls() const { return opened_urls_; }

 private:
  base::RepeatingClosure on_open_url_;
  std::vector<GURL> opened_urls_;
};

struct HelpLinkTestCase {
  void (*show_link)(BluetoothChooserAndroid&);
  content::BluetoothChooserEvent expected_event;
};

constexpr HelpLinkTestCase kHelpLinkTestCases[] = {
    {[](BluetoothChooserAndroid& chooser) {
       chooser.ShowBluetoothOverviewLink();
     },
     content::BluetoothChooserEvent::SHOW_OVERVIEW_HELP},
    {[](BluetoothChooserAndroid& chooser) {
       chooser.ShowBluetoothAdapterOffLink();
     },
     content::BluetoothChooserEvent::SHOW_ADAPTER_OFF_HELP},
    {[](BluetoothChooserAndroid& chooser) {
       chooser.ShowNeedLocationPermissionLink();
     },
     content::BluetoothChooserEvent::SHOW_NEED_LOCATION_HELP},
};

TEST_F(BluetoothChooserAndroidTest, FrameTree) {
  NavigateAndCommit(GURL("https://main-frame.com"));
  content::RenderFrameHost* subframe =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://sub-frame.com"),
          content::RenderFrameHostTester::For(main_rfh())
              ->AppendChild("subframe"));

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  base::MockCallback<BluetoothChooserAndroid::CreateJavaDialogCallback>
      mock_callback;
  EXPECT_CALL(mock_callback, Run(/*env=*/_, /*window_android=*/_,
                                 std::u16string(u"https://main-frame.com"),
                                 /*security_level=*/_, /*delegate=*/_,
                                 /*native_bluetooth_chooser_dialog_ptr=*/_));

  BluetoothChooserAndroid::CreateForTesting(
      subframe,
      base::BindLambdaForTesting([](content::BluetoothChooserEvent evt,
                                    const std::string& opt_device_id) {}),
      std::make_unique<FakeBluetoothChooserAndroidDelegate>(),
      mock_callback.Get());
}

TEST_F(BluetoothChooserAndroidTest, ShowHelpLinksNotifyEventHandler) {
  NavigateAndCommit(GURL("https://main-frame.com"));
  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  TestWebContentsDelegate delegate(base::DoNothing());
  web_contents()->SetDelegate(&delegate);
  base::ScopedClosureRunner clear_delegate(base::BindLambdaForTesting(
      [&]() { web_contents()->SetDelegate(nullptr); }));

  for (const auto& test_case : kHelpLinkTestCases) {
    base::MockCallback<BluetoothChooserAndroid::CreateJavaDialogCallback>
        create_dialog_callback;
    EXPECT_CALL(create_dialog_callback, Run(_, _, _, _, _, _));

    base::MockCallback<content::BluetoothChooser::EventHandler> event_handler;
    EXPECT_CALL(event_handler, Run(test_case.expected_event, ""));

    std::unique_ptr<BluetoothChooserAndroid> chooser =
        BluetoothChooserAndroid::CreateForTesting(
            main_rfh(), event_handler.Get(),
            std::make_unique<FakeBluetoothChooserAndroidDelegate>(),
            create_dialog_callback.Get());
    ASSERT_TRUE(chooser);
    test_case.show_link(*chooser);
  }

  EXPECT_EQ(delegate.opened_urls(),
            std::vector<GURL>({GURL(kChooserBluetoothOverviewURL),
                               GURL(kChooserBluetoothOverviewURL),
                               GURL(kChooserBluetoothOverviewURL)}));
}

TEST_F(BluetoothChooserAndroidTest, ShowHelpLinksDestroyedDuringOpenURL) {
  NavigateAndCommit(GURL("https://main-frame.com"));
  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  std::unique_ptr<BluetoothChooserAndroid> chooser;
  TestWebContentsDelegate delegate(
      base::BindLambdaForTesting([&]() { chooser.reset(); }));
  web_contents()->SetDelegate(&delegate);
  base::ScopedClosureRunner clear_delegate(base::BindLambdaForTesting(
      [&]() { web_contents()->SetDelegate(nullptr); }));

  for (const auto& test_case : kHelpLinkTestCases) {
    base::MockCallback<BluetoothChooserAndroid::CreateJavaDialogCallback>
        create_dialog_callback;
    EXPECT_CALL(create_dialog_callback, Run(_, _, _, _, _, _));

    base::MockCallback<content::BluetoothChooser::EventHandler> event_handler;
    EXPECT_CALL(event_handler, Run(_, _)).Times(0);

    chooser = BluetoothChooserAndroid::CreateForTesting(
        main_rfh(), event_handler.Get(),
        std::make_unique<FakeBluetoothChooserAndroidDelegate>(),
        create_dialog_callback.Get());
    ASSERT_TRUE(chooser);
    test_case.show_link(*chooser);
    EXPECT_FALSE(chooser);
  }

  EXPECT_EQ(delegate.opened_urls(),
            std::vector<GURL>({GURL(kChooserBluetoothOverviewURL),
                               GURL(kChooserBluetoothOverviewURL),
                               GURL(kChooserBluetoothOverviewURL)}));
}

TEST_F(BluetoothChooserAndroidTest, NoDialogForHiddenWebContents) {
  NavigateAndCommit(GURL("https://main-frame.com"));

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  web_contents()->WasHidden();

  base::MockCallback<BluetoothChooserAndroid::CreateJavaDialogCallback>
      mock_callback;
  base::MockCallback<BluetoothChooserAndroid::EventHandler> event_handler;
  EXPECT_CALL(mock_callback, Run).Times(0);
  EXPECT_CALL(event_handler, Run).Times(0);

  std::unique_ptr<BluetoothChooserAndroid> chooser =
      BluetoothChooserAndroid::CreateForTesting(
          main_rfh(), event_handler.Get(),
          std::make_unique<FakeBluetoothChooserAndroidDelegate>(),
          mock_callback.Get());
  EXPECT_FALSE(chooser->CanAskForScanningPermission());
  chooser->SetAdapterPresence(
      content::BluetoothChooser::AdapterPresence::POWERED_OFF);
  chooser->ShowDiscoveryState(content::BluetoothChooser::DiscoveryState::IDLE);
  chooser->AddOrUpdateDevice("id", /*should_update_name=*/false, u"device",
                             /*is_gatt_connected=*/false, /*is_paired=*/false,
                             /*signal_strength_level=*/-1);
}

}  // namespace

}  // namespace permissions

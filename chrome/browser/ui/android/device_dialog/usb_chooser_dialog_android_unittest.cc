// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/device_dialog/usb_chooser_dialog_android.h"

#include <memory>
#include <string>
#include <utility>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/mock_callback.h"
#include "base/test/test_future.h"
#include "chrome/browser/usb/usb_chooser_controller.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/test/navigation_simulator.h"
#include "services/device/public/mojom/usb_enumeration_options.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/usb/web_usb_service.mojom.h"
#include "ui/android/window_android.h"
#include "url/gurl.h"

namespace {

using UsbChooserDialogAndroidTest = ChromeRenderViewHostTestHarness;
using testing::_;

class TestWebContentsDelegate : public content::WebContentsDelegate {
 public:
  explicit TestWebContentsDelegate(base::RepeatingClosure on_open_url)
      : on_open_url_(std::move(on_open_url)) {}

  content::WebContents* OpenURLFromTab(
      content::WebContents* source,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback) override {
    EXPECT_TRUE(params.url.is_valid());
    ++open_url_count_;
    if (on_open_url_) {
      on_open_url_.Run();
    }
    return nullptr;
  }

  int open_url_count() const { return open_url_count_; }

 private:
  base::RepeatingClosure on_open_url_;
  int open_url_count_ = 0;
};

TEST_F(UsbChooserDialogAndroidTest, FrameTree) {
  NavigateAndCommit(GURL("https://main-frame.com"));
  content::RenderFrameHost* subframe =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://sub-frame.com"),
          content::RenderFrameHostTester::For(main_rfh())
              ->AppendChild("subframe"));

  auto options = blink::mojom::WebUsbRequestDeviceOptions::New();
  auto controller = std::make_unique<UsbChooserController>(
      main_rfh(), std::move(options),
      base::BindLambdaForTesting(
          [](device::mojom::UsbDeviceInfoPtr usb_device_info) {}));

  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(main_rfh());
  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window.get()->get()->AddChild(web_contents->GetNativeView());

  base::MockCallback<UsbChooserDialogAndroid::CreateJavaDialogCallback>
      mock_callback;
  auto origin_predicate = [&](const std::u16string& java_string) {
    return java_string == u"https://main-frame.com";
  };
  EXPECT_CALL(mock_callback, Run(/*env=*/_, /*window_android=*/_,
                                 testing::Truly(origin_predicate),
                                 /*security_level=*/_, /*profile=*/_,
                                 /*native_usb_chooser_dialog_ptr=*/_));
  UsbChooserDialogAndroid::CreateForTesting(subframe, std::move(controller),
                                            base::BindLambdaForTesting([]() {}),
                                            mock_callback.Get());
}

TEST_F(UsbChooserDialogAndroidTest, LoadUsbHelpPageCancelsDialog) {
  NavigateAndCommit(GURL("https://main-frame.com"));

  TestWebContentsDelegate delegate(base::DoNothing());
  web_contents()->SetDelegate(&delegate);
  base::ScopedClosureRunner clear_delegate(base::BindLambdaForTesting(
      [&]() { web_contents()->SetDelegate(nullptr); }));

  blink::mojom::WebUsbRequestDeviceOptionsPtr options =
      blink::mojom::WebUsbRequestDeviceOptions::New();
  auto controller = std::make_unique<UsbChooserController>(
      main_rfh(), std::move(options),
      base::BindLambdaForTesting(
          [](device::mojom::UsbDeviceInfoPtr usb_device_info) {}));

  base::MockOnceClosure on_close;
  auto dialog = std::make_unique<UsbChooserDialogAndroid>(std::move(controller),
                                                          on_close.Get());
  EXPECT_CALL(on_close, Run()).WillOnce([&]() { dialog.reset(); });

  dialog->LoadUsbHelpPage(/*env=*/nullptr);
  EXPECT_EQ(delegate.open_url_count(), 1);
  EXPECT_FALSE(dialog);
}

TEST_F(UsbChooserDialogAndroidTest, LoadUsbHelpPageDestroyedDuringOpenURL) {
  NavigateAndCommit(GURL("https://main-frame.com"));

  base::MockOnceClosure on_close;
  EXPECT_CALL(on_close, Run()).Times(0);

  std::unique_ptr<UsbChooserDialogAndroid> dialog;
  TestWebContentsDelegate delegate(
      base::BindLambdaForTesting([&]() { dialog.reset(); }));
  web_contents()->SetDelegate(&delegate);
  base::ScopedClosureRunner clear_delegate(base::BindLambdaForTesting(
      [&]() { web_contents()->SetDelegate(nullptr); }));

  blink::mojom::WebUsbRequestDeviceOptionsPtr options =
      blink::mojom::WebUsbRequestDeviceOptions::New();
  auto controller = std::make_unique<UsbChooserController>(
      main_rfh(), std::move(options),
      base::BindLambdaForTesting(
          [](device::mojom::UsbDeviceInfoPtr usb_device_info) {}));

  dialog = std::make_unique<UsbChooserDialogAndroid>(std::move(controller),
                                                     on_close.Get());
  dialog->LoadUsbHelpPage(/*env=*/nullptr);
  EXPECT_EQ(delegate.open_url_count(), 1);
  EXPECT_FALSE(dialog);
}

TEST_F(UsbChooserDialogAndroidTest, NoDialogForHiddenWebContents) {
  NavigateAndCommit(GURL("https://main-frame.com"));

  auto options = blink::mojom::WebUsbRequestDeviceOptions::New();
  base::test::TestFuture<device::mojom::UsbDeviceInfoPtr> device_future;
  auto controller = std::make_unique<UsbChooserController>(
      main_rfh(), std::move(options), device_future.GetCallback());

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  web_contents()->WasHidden();

  base::MockCallback<UsbChooserDialogAndroid::CreateJavaDialogCallback>
      mock_callback;
  base::MockCallback<base::OnceClosure> on_close;
  EXPECT_CALL(mock_callback, Run).Times(0);
  EXPECT_CALL(on_close, Run).Times(0);
  EXPECT_FALSE(UsbChooserDialogAndroid::CreateForTesting(
      main_rfh(), std::move(controller), on_close.Get(), mock_callback.Get()));
  EXPECT_FALSE(device_future.Get());
}

}  // namespace

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_screenshare_controller.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "chrome/browser/media/webrtc/fake_desktop_media_list.h"
#include "chrome/browser/media/webrtc/fake_desktop_media_picker_factory.h"
#include "chrome/browser/ui/webui/new_tab_page/composebox/variations/composebox_fieldtrial.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "content/public/browser/desktop_capture.h"
#include "content/public/browser/desktop_media_id.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/desktop_capture_test_utils.h"
#include "media/base/media_switches.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capturer.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/rect.h"

#if BUILDFLAG(IS_MAC)
#include "base/functional/callback.h"
#include "base/mac/mac_util.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/cached_screen_session_store.h"
#include "chrome/test/base/testing_profile.h"
#include "components/contextual_search/pref_names.h"
#include "components/prefs/pref_service.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/display/display.h"
#include "ui/display/display_list.h"
#include "ui/display/screen.h"
#include "ui/display/test/test_screen.h"
#endif

namespace {

class FakeDesktopCapturer : public webrtc::DesktopCapturer {
 public:
  explicit FakeDesktopCapturer(
      webrtc::DesktopSize size = webrtc::DesktopSize(100, 100),
      Result result = Result::SUCCESS)
      : size_(size), result_(result) {}
  ~FakeDesktopCapturer() override = default;

  void Start(Callback* callback) override { callback_ = callback; }

  void CaptureFrame() override {
    if (result_ != Result::SUCCESS) {
      callback_->OnCaptureResult(result_, nullptr);
      return;
    }
    auto frame = std::make_unique<webrtc::BasicDesktopFrame>(size_);
    frame->SetFrameDataToBlack();
    callback_->OnCaptureResult(Result::SUCCESS, std::move(frame));
  }

  bool GetSourceList(SourceList* sources) override { return true; }
  bool SelectSource(SourceId id) override {
    last_selected_source_id_ = id;
    return true;
  }

  std::optional<SourceId> last_selected_source_id() const {
    return last_selected_source_id_;
  }

 private:
  webrtc::DesktopSize size_;
  Result result_;
  std::optional<SourceId> last_selected_source_id_;
  raw_ptr<Callback> callback_ = nullptr;
};

class MockScreenshareHost
    : public ContextualSearchboxScreenshareController::Host {
 public:
  MOCK_METHOD(void,
              UploadScreenshot,
              (std::string,
               std::string,
               mojo_base::BigBuffer,
               std::optional<lens::ImageEncodingOptions>,
               AddFileContextCallback),
              (override));
  MOCK_METHOD(void,
              AddFileContextToPage,
              (const base::UnguessableToken&,
               searchbox::mojom::SelectedFileInfoPtr),
              (override));
  MOCK_METHOD(void, OnScreenshotMenuClosed, (), (override));
};

class MockScreenshareDelegate
    : public ContextualSearchboxScreenshareController::Delegate {
 public:
  MOCK_METHOD(void,
              ShowScreenshotMenu,
              (const gfx::Rect&,
               base::WeakPtr<ContextualSearchboxScreenshareController>),
              (override));
  MOCK_METHOD(void, OnScreensharePickerOpened, (), (override));
  MOCK_METHOD(void, OnScreensharePickerClosed, (), (override));
  MOCK_METHOD(void,
              ShowRegionSelectOverlay,
              (const SkBitmap&,
               const RegionCaptureSource&,
               RegionSelectedCallback),
              (override));
  MOCK_METHOD(void,
              ShowRegionSelectOverlayForDisplays,
              (const RegionSelectDisplaysParams&, RegionSelectDisplaysCallback),
              (override));
};

class ControlledDesktopMediaPicker : public DesktopMediaPicker {
 public:
  ControlledDesktopMediaPicker(
      base::RepeatingClosure* on_destroying_ptr,
      DesktopMediaPicker::DoneCallback* done_callback_ptr)
      : on_destroying_ptr_(on_destroying_ptr),
        done_callback_ptr_(done_callback_ptr) {}
  ~ControlledDesktopMediaPicker() override = default;

  void Show(const Params& params,
            std::vector<std::unique_ptr<DesktopMediaList>> source_lists,
            DoneCallback done_callback) override {
    if (on_destroying_ptr_) {
      *on_destroying_ptr_ = params.on_picker_destroying;
    }
    if (done_callback_ptr_) {
      *done_callback_ptr_ = std::move(done_callback);
    }
  }

 private:
  raw_ptr<base::RepeatingClosure> on_destroying_ptr_;
  raw_ptr<DesktopMediaPicker::DoneCallback> done_callback_ptr_;
};

class ControlledDesktopMediaPickerFactory : public DesktopMediaPickerFactory {
 public:
  ControlledDesktopMediaPickerFactory(
      base::RepeatingClosure* on_destroying_ptr,
      DesktopMediaPicker::DoneCallback* done_callback_ptr)
      : on_destroying_ptr_(on_destroying_ptr),
        done_callback_ptr_(done_callback_ptr) {}

  std::unique_ptr<DesktopMediaPicker> CreatePicker(
      const content::MediaStreamRequest* request) override {
    return std::make_unique<ControlledDesktopMediaPicker>(on_destroying_ptr_,
                                                          done_callback_ptr_);
  }

  std::vector<std::unique_ptr<DesktopMediaList>> CreateMediaList(
      const std::vector<DesktopMediaList::Type>& types,
      content::WebContents* web_contents,
      DesktopMediaList::WebContentsFilter filter) override {
    std::vector<std::unique_ptr<DesktopMediaList>> media_lists;
    for (auto source_type : types) {
      media_lists.emplace_back(new FakeDesktopMediaList(source_type));
    }
    return media_lists;
  }

 private:
  raw_ptr<base::RepeatingClosure> on_destroying_ptr_;
  raw_ptr<DesktopMediaPicker::DoneCallback> done_callback_ptr_;
};

}  // namespace

class ContextualSearchboxScreenshareControllerTest
    : public ChromeRenderViewHostTestHarness {
 public:
  ContextualSearchboxScreenshareControllerTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
#if BUILDFLAG(IS_MAC)
    scoped_feature_list_.InitAndDisableFeature(
        kOmniboxEverywhereNativeScreenPicker);
    default_picker_test_flags_.expect_screens = true;
    default_picker_test_flags_.expect_windows = false;
    default_picker_test_flags_.picker_result =
        content::DesktopMediaID(content::DesktopMediaID::TYPE_SCREEN, 42);
    default_picker_factory_.SetTestFlags(
        base::span_from_ref(default_picker_test_flags_));
    CreateController(&default_picker_factory_);
#else
    CreateController();
#endif
  }

  void TearDown() override {
    controller_.reset();
#if BUILDFLAG(IS_MAC)
    scoped_feature_list_.Reset();
#endif
    ChromeRenderViewHostTestHarness::TearDown();
  }

  void CreateController(DesktopMediaPickerFactory* picker_factory = nullptr) {
    controller_ = std::make_unique<ContextualSearchboxScreenshareController>(
        web_contents(), &mock_host_, &mock_delegate_, picker_factory);
#if !BUILDFLAG(IS_ANDROID)
    controller_->set_screen_capture_delay_for_testing(base::TimeDelta());
#endif
  }

  MockScreenshareHost& host() { return mock_host_; }
  MockScreenshareDelegate& delegate() { return mock_delegate_; }
  ContextualSearchboxScreenshareController& controller() {
    return *controller_;
  }
#if BUILDFLAG(IS_MAC)
  FakeDesktopMediaPickerFactory& default_picker_factory() {
    return default_picker_factory_;
  }
  FakeDesktopMediaPickerFactory::TestFlags& default_picker_test_flags() {
    return default_picker_test_flags_;
  }
#endif

  void SetupScreenshotUploadConfig() {
    scoped_config_.Get().config.mutable_composebox()->set_max_num_files(5);
    scoped_config_.Get()
        .config.mutable_composebox()
        ->mutable_attachment_upload()
        ->set_max_size_bytes(1024 * 1024);
    scoped_config_.Get()
        .config.mutable_composebox()
        ->mutable_image_upload()
        ->set_mime_types_allowed("image/png");
    scoped_config_.Get()
        .config.mutable_composebox()
        ->mutable_image_upload()
        ->set_downscale_max_image_size(1024 * 1024);
    scoped_config_.Get()
        .config.mutable_composebox()
        ->mutable_image_upload()
        ->set_downscale_max_image_height(1024);
    scoped_config_.Get()
        .config.mutable_composebox()
        ->mutable_image_upload()
        ->set_downscale_max_image_width(2048);
  }

 private:
  testing::NiceMock<MockScreenshareHost> mock_host_;
  testing::NiceMock<MockScreenshareDelegate> mock_delegate_;
  std::unique_ptr<ContextualSearchboxScreenshareController> controller_;
  ntp_composebox::ScopedFeatureConfigForTesting scoped_config_;
#if BUILDFLAG(IS_MAC)
  base::test::ScopedFeatureList scoped_feature_list_;
  FakeDesktopMediaPickerFactory default_picker_factory_;
  FakeDesktopMediaPickerFactory::TestFlags default_picker_test_flags_;
#endif
};

TEST_F(ContextualSearchboxScreenshareControllerTest,
       ShowScreenshotMenu_ForwardsToDelegate) {
  EXPECT_CALL(delegate(),
              ShowScreenshotMenu(gfx::Rect(1, 2, 3, 4), testing::_));

  controller().ShowScreenshotMenu(gfx::Rect(1, 2, 3, 4));
}

TEST_F(ContextualSearchboxScreenshareControllerTest,
       ShowScreenshotMenu_NoDelegate_NotifiesClosed) {
  controller().set_delegate(nullptr);
  EXPECT_CALL(host(), OnScreenshotMenuClosed());

  controller().ShowScreenshotMenu(gfx::Rect(1, 2, 3, 4));
}

TEST(ContextualSearchboxScreenshareControllerDelegateTest,
     ShowRegionSelectOverlayForDisplays_CancelsByDefault) {
  ContextualSearchboxScreenshareController::Delegate delegate;

  base::test::TestFuture<const ContextualSearchboxScreenshareController::
                             Delegate::RegionSelectDisplaysResult&>
      future;
  delegate.ShowRegionSelectOverlayForDisplays({}, future.GetCallback());

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get().outcome,
            ContextualSearchboxScreenshareController::Delegate::
                RegionSelectDisplaysResult::Outcome::kCancelled);
  EXPECT_TRUE(future.Get().bitmap.empty());
}

TEST_F(ContextualSearchboxScreenshareControllerTest, StartScreenshare_Success) {
  SetupScreenshotUploadConfig();

  EXPECT_CALL(delegate(), OnScreensharePickerOpened());
  EXPECT_CALL(delegate(), OnScreensharePickerClosed());

  FakeDesktopMediaPickerFactory picker_factory;
  CreateController(&picker_factory);
  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>(webrtc::DesktopSize(4000, 2000)));

  FakeDesktopMediaPickerFactory::TestFlags test_flags;
  test_flags.expect_screens = true;
  test_flags.expect_windows = true;
  test_flags.picker_result =
      content::DesktopMediaID(content::DesktopMediaID::TYPE_WINDOW, 42);
  picker_factory.SetTestFlags(base::span_from_ref(test_flags));

  base::UnguessableToken expected_token = base::UnguessableToken::Create();
  EXPECT_CALL(host(), UploadScreenshot)
      .WillOnce([&](std::string file_name, std::string mime_type,
                    mojo_base::BigBuffer file_bytes,
                    std::optional<lens::ImageEncodingOptions> image_options,
                    MockScreenshareHost::AddFileContextCallback callback) {
        EXPECT_EQ(file_name, "Screenshot.png");
        EXPECT_EQ(mime_type, "image/png");
        EXPECT_TRUE(image_options.has_value());

        // Verify oversized image downscaling constraint (<= 2048px, aspect
        // ratio preserved 2048x1024).
        SkBitmap main_bitmap = gfx::PNGCodec::Decode(file_bytes);
        EXPECT_FALSE(main_bitmap.isNull());
        EXPECT_EQ(main_bitmap.width(), 2048);
        EXPECT_EQ(main_bitmap.height(), 1024);

        std::move(callback).Run(expected_token);
      });

  EXPECT_CALL(host(), AddFileContextToPage(expected_token, testing::_))
      .WillOnce([&](const base::UnguessableToken& token,
                    searchbox::mojom::SelectedFileInfoPtr file_info) {
        EXPECT_EQ(file_info->file_name, "Screenshot.png");
        EXPECT_EQ(file_info->mime_type, "image/png");
        EXPECT_TRUE(file_info->image_data_url.has_value());
        if (file_info->image_data_url.has_value()) {
          EXPECT_TRUE(base::StartsWith(*file_info->image_data_url,
                                       "data:image/png;base64,"));

          // Verify thumbnail dimensions constraint (<= 120px, aspect ratio
          // preserved 120x60).
          std::string base64_payload = file_info->image_data_url->substr(
              std::string_view("data:image/png;base64,").length());
          std::optional<std::vector<uint8_t>> thumb_bytes =
              base::Base64Decode(base64_payload);
          EXPECT_TRUE(thumb_bytes.has_value());
          if (thumb_bytes) {
            SkBitmap thumb_bitmap = gfx::PNGCodec::Decode(*thumb_bytes);
            EXPECT_FALSE(thumb_bitmap.isNull());
            EXPECT_EQ(thumb_bitmap.width(), 120);
            EXPECT_EQ(thumb_bitmap.height(), 60);
          }
        }
      });

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().StartScreenshare(/*prefer_entire_screen=*/false,
                                future.GetCallback());

  EXPECT_TRUE(future.Get().has_value());
  EXPECT_EQ(*future.Get(), expected_token);
}

TEST_F(ContextualSearchboxScreenshareControllerTest,
       StartScreenshare_SmallImageNotResized) {
  SetupScreenshotUploadConfig();

  FakeDesktopMediaPickerFactory picker_factory;
  CreateController(&picker_factory);
  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>(webrtc::DesktopSize(50, 30)));

  FakeDesktopMediaPickerFactory::TestFlags test_flags;
  test_flags.expect_screens = true;
  test_flags.expect_windows = true;
  test_flags.picker_result =
      content::DesktopMediaID(content::DesktopMediaID::TYPE_WINDOW, 42);
  picker_factory.SetTestFlags(base::span_from_ref(test_flags));

  base::UnguessableToken expected_token = base::UnguessableToken::Create();
  EXPECT_CALL(host(), UploadScreenshot)
      .WillOnce([&](std::string file_name, std::string mime_type,
                    mojo_base::BigBuffer file_bytes,
                    std::optional<lens::ImageEncodingOptions> image_options,
                    MockScreenshareHost::AddFileContextCallback callback) {
        SkBitmap main_bitmap = gfx::PNGCodec::Decode(file_bytes);
        EXPECT_FALSE(main_bitmap.isNull());
        EXPECT_EQ(main_bitmap.width(), 50);
        EXPECT_EQ(main_bitmap.height(), 30);
        std::move(callback).Run(expected_token);
      });

  EXPECT_CALL(host(), AddFileContextToPage(expected_token, testing::_))
      .WillOnce([&](const base::UnguessableToken& token,
                    searchbox::mojom::SelectedFileInfoPtr file_info) {
        EXPECT_TRUE(file_info->image_data_url.has_value());
        if (file_info->image_data_url.has_value()) {
          std::string base64_payload = file_info->image_data_url->substr(
              std::string_view("data:image/png;base64,").length());
          std::optional<std::vector<uint8_t>> thumb_bytes =
              base::Base64Decode(base64_payload);
          EXPECT_TRUE(thumb_bytes.has_value());
          if (thumb_bytes) {
            SkBitmap thumb_bitmap = gfx::PNGCodec::Decode(*thumb_bytes);
            EXPECT_FALSE(thumb_bitmap.isNull());
            EXPECT_EQ(thumb_bitmap.width(), 50);
            EXPECT_EQ(thumb_bitmap.height(), 30);
          }
        }
      });

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().StartScreenshare(/*prefer_entire_screen=*/false,
                                future.GetCallback());

  EXPECT_TRUE(future.Get().has_value());
  EXPECT_EQ(*future.Get(), expected_token);
}

TEST_F(ContextualSearchboxScreenshareControllerTest,
       StartScreenshare_Cancelled) {
  EXPECT_CALL(delegate(), OnScreensharePickerOpened());
  EXPECT_CALL(delegate(), OnScreensharePickerClosed());

  FakeDesktopMediaPickerFactory picker_factory;
  CreateController(&picker_factory);

  FakeDesktopMediaPickerFactory::TestFlags test_flags;
  test_flags.expect_screens = true;
  test_flags.expect_windows = true;
  test_flags.picker_result = content::DesktopMediaID();
  picker_factory.SetTestFlags(base::span_from_ref(test_flags));

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().StartScreenshare(/*prefer_entire_screen=*/true,
                                future.GetCallback());

  EXPECT_FALSE(future.Get().has_value());
}

TEST_F(ContextualSearchboxScreenshareControllerTest,
       StartScreenshare_ResultBeforeDialogDestroyed) {
  SetupScreenshotUploadConfig();

  EXPECT_CALL(delegate(), OnScreensharePickerOpened());
  EXPECT_CALL(delegate(), OnScreensharePickerClosed());

  base::RepeatingClosure on_destroying;
  DesktopMediaPicker::DoneCallback done_callback;
  ControlledDesktopMediaPickerFactory picker_factory(&on_destroying,
                                                     &done_callback);
  CreateController(&picker_factory);

  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>(webrtc::DesktopSize(100, 100)));

  base::UnguessableToken expected_token = base::UnguessableToken::Create();
  EXPECT_CALL(host(), UploadScreenshot)
      .WillOnce([&](std::string file_name, std::string mime_type,
                    mojo_base::BigBuffer file_bytes,
                    std::optional<lens::ImageEncodingOptions> image_options,
                    MockScreenshareHost::AddFileContextCallback callback) {
        std::move(callback).Run(expected_token);
      });
  EXPECT_CALL(host(), AddFileContextToPage(expected_token, testing::_));

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().StartScreenshare(/*prefer_entire_screen=*/false,
                                future.GetCallback());

  ASSERT_TRUE(done_callback);
  ASSERT_TRUE(on_destroying);

  // 1. Selection result arrives while dialog is still closing/destroying.
  std::move(done_callback)
      .Run(content::DesktopMediaID(content::DesktopMediaID::TYPE_WINDOW, 42));

  // Screenshot capture should not have resolved yet.
  EXPECT_FALSE(future.IsReady());

  // 2. Dialog widget completes destruction.
  on_destroying.Run();

  EXPECT_TRUE(future.Get().has_value());
  EXPECT_EQ(*future.Get(), expected_token);
}

TEST_F(ContextualSearchboxScreenshareControllerTest,
       StartScreenshare_DialogDestroyedBeforeResult) {
  SetupScreenshotUploadConfig();

  EXPECT_CALL(delegate(), OnScreensharePickerOpened());
  EXPECT_CALL(delegate(), OnScreensharePickerClosed());

  base::RepeatingClosure on_destroying;
  DesktopMediaPicker::DoneCallback done_callback;
  ControlledDesktopMediaPickerFactory picker_factory(&on_destroying,
                                                     &done_callback);
  CreateController(&picker_factory);

  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>(webrtc::DesktopSize(100, 100)));

  base::UnguessableToken expected_token = base::UnguessableToken::Create();
  EXPECT_CALL(host(), UploadScreenshot)
      .WillOnce([&](std::string file_name, std::string mime_type,
                    mojo_base::BigBuffer file_bytes,
                    std::optional<lens::ImageEncodingOptions> image_options,
                    MockScreenshareHost::AddFileContextCallback callback) {
        std::move(callback).Run(expected_token);
      });
  EXPECT_CALL(host(), AddFileContextToPage(expected_token, testing::_));

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().StartScreenshare(/*prefer_entire_screen=*/false,
                                future.GetCallback());

  ASSERT_TRUE(done_callback);
  ASSERT_TRUE(on_destroying);

  // 1. Dialog widget destroys first.
  on_destroying.Run();

  EXPECT_FALSE(future.IsReady());

  // 2. Selection result arrives afterwards.
  std::move(done_callback)
      .Run(content::DesktopMediaID(content::DesktopMediaID::TYPE_WINDOW, 42));

  EXPECT_TRUE(future.Get().has_value());
  EXPECT_EQ(*future.Get(), expected_token);
}

TEST_F(ContextualSearchboxScreenshareControllerTest,
       StartScreenshare_DestructionWhilePendingCallback) {
  base::RepeatingClosure on_destroying;
  DesktopMediaPicker::DoneCallback done_callback;
  ControlledDesktopMediaPickerFactory picker_factory(&on_destroying,
                                                     &done_callback);
  CreateController(&picker_factory);

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().StartScreenshare(/*prefer_entire_screen=*/false,
                                future.GetCallback());

  ASSERT_TRUE(done_callback);

  // Selection result arrives, so pending callback is waiting for destruction.
  std::move(done_callback)
      .Run(content::DesktopMediaID(content::DesktopMediaID::TYPE_WINDOW, 42));

  EXPECT_FALSE(future.IsReady());

  // Resetting controller (e.g. tab closed or navigation) should safely resolve
  // the pending Mojo callback with nullopt.
  CreateController(nullptr);

  EXPECT_TRUE(future.IsReady());
  EXPECT_FALSE(future.Get().has_value());
}

TEST_F(ContextualSearchboxScreenshareControllerTest,
       CaptureRegionScreenshot_Success) {
  SetupScreenshotUploadConfig();

  EXPECT_CALL(delegate(), OnScreensharePickerOpened());
  EXPECT_CALL(delegate(), OnScreensharePickerClosed());
  EXPECT_CALL(delegate(), ShowRegionSelectOverlay)
      .WillOnce([](const SkBitmap& screenshot,
                   const ContextualSearchboxScreenshareController::
                       RegionCaptureSource& source,
                   ContextualSearchboxScreenshareController::Delegate::
                       RegionSelectedCallback callback) {
#if BUILDFLAG(IS_MAC)
        EXPECT_EQ(source.type, ContextualSearchboxScreenshareController::
                                   RegionCaptureSource::Type::kSpecificDisplay);
        EXPECT_EQ(source.display_id, 42);
#else
        EXPECT_EQ(source.type, ContextualSearchboxScreenshareController::
                                   RegionCaptureSource::Type::kAllDisplays);
#endif
        std::move(callback).Run(screenshot);
      });

  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>(webrtc::DesktopSize(1000, 800)));

  base::UnguessableToken expected_token = base::UnguessableToken::Create();
  EXPECT_CALL(host(), UploadScreenshot)
      .WillOnce([&](std::string file_name, std::string mime_type,
                    mojo_base::BigBuffer file_bytes,
                    std::optional<lens::ImageEncodingOptions> image_options,
                    MockScreenshareHost::AddFileContextCallback callback) {
        EXPECT_EQ(file_name, "Screenshot.png");
        EXPECT_EQ(mime_type, "image/png");
        EXPECT_TRUE(image_options.has_value());
        std::move(callback).Run(expected_token);
      });

  EXPECT_CALL(host(), AddFileContextToPage(expected_token, testing::_))
      .WillOnce([&](const base::UnguessableToken& token,
                    searchbox::mojom::SelectedFileInfoPtr file_info) {
        EXPECT_EQ(file_info->file_name, "Screenshot.png");
        EXPECT_EQ(file_info->mime_type, "image/png");
        EXPECT_TRUE(file_info->image_data_url.has_value());
      });

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().CaptureRegionScreenshot(future.GetCallback());

  EXPECT_TRUE(future.Get().has_value());
  EXPECT_EQ(*future.Get(), expected_token);
}

TEST_F(ContextualSearchboxScreenshareControllerTest,
       CaptureRegionScreenshot_UserCancelledOverlay) {
  EXPECT_CALL(delegate(), OnScreensharePickerOpened());
  EXPECT_CALL(delegate(), OnScreensharePickerClosed());
  EXPECT_CALL(delegate(), ShowRegionSelectOverlay)
      .WillOnce([](const SkBitmap& screenshot,
                   const ContextualSearchboxScreenshareController::
                       RegionCaptureSource& source,
                   ContextualSearchboxScreenshareController::Delegate::
                       RegionSelectedCallback callback) {
        // Simulates user hitting Escape or closing overlay (empty bitmap).
        std::move(callback).Run(SkBitmap());
      });

  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>(webrtc::DesktopSize(1000, 800)));

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().CaptureRegionScreenshot(future.GetCallback());

  EXPECT_FALSE(future.Get().has_value());
}

TEST_F(ContextualSearchboxScreenshareControllerTest,
       CaptureRegionScreenshot_AlreadyCapturing) {
  SetupScreenshotUploadConfig();

  EXPECT_CALL(delegate(), OnScreensharePickerOpened());
  EXPECT_CALL(delegate(), OnScreensharePickerClosed());
  EXPECT_CALL(delegate(), ShowRegionSelectOverlay)
      .WillOnce([](const SkBitmap& screenshot,
                   const ContextualSearchboxScreenshareController::
                       RegionCaptureSource& source,
                   ContextualSearchboxScreenshareController::Delegate::
                       RegionSelectedCallback callback) {
        std::move(callback).Run(screenshot);
      });

  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>(webrtc::DesktopSize(100, 100)));

  base::UnguessableToken expected_token = base::UnguessableToken::Create();
  EXPECT_CALL(host(), UploadScreenshot)
      .WillOnce([&](std::string file_name, std::string mime_type,
                    mojo_base::BigBuffer file_bytes,
                    std::optional<lens::ImageEncodingOptions> image_options,
                    MockScreenshareHost::AddFileContextCallback callback) {
        std::move(callback).Run(expected_token);
      });
  EXPECT_CALL(host(), AddFileContextToPage(expected_token, testing::_));

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future1;
  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future2;

  controller().CaptureRegionScreenshot(future1.GetCallback());
  controller().CaptureRegionScreenshot(future2.GetCallback());

  EXPECT_FALSE(future2.Get().has_value());
  EXPECT_TRUE(future1.Get().has_value());
  EXPECT_EQ(*future1.Get(), expected_token);
}

TEST_F(ContextualSearchboxScreenshareControllerTest,
       CaptureRegionScreenshot_EmptyBitmap) {
  EXPECT_CALL(delegate(), OnScreensharePickerOpened());
  EXPECT_CALL(delegate(), OnScreensharePickerClosed());

  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>(
          webrtc::DesktopSize(1, 1),
          webrtc::DesktopCapturer::Result::ERROR_PERMANENT));

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().CaptureRegionScreenshot(future.GetCallback());

  EXPECT_FALSE(future.Get().has_value());
}

TEST_F(ContextualSearchboxScreenshareControllerTest,
       CaptureRegionScreenshot_NullDelegateFailsSafely) {
  controller().set_delegate(nullptr);

  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>(webrtc::DesktopSize(1000, 800)));

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().CaptureRegionScreenshot(future.GetCallback());

  EXPECT_FALSE(future.Get().has_value());
}

TEST_F(ContextualSearchboxScreenshareControllerTest, CaptureWindow_Success) {
  SetupScreenshotUploadConfig();
  EXPECT_CALL(delegate(), OnScreensharePickerOpened()).Times(0);
  EXPECT_CALL(delegate(), OnScreensharePickerClosed()).Times(0);

  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>());

  base::UnguessableToken expected_token = base::UnguessableToken::Create();
  EXPECT_CALL(host(), UploadScreenshot)
      .WillOnce([&](std::string file_name, std::string mime_type,
                    mojo_base::BigBuffer file_bytes,
                    std::optional<lens::ImageEncodingOptions> image_options,
                    MockScreenshareHost::AddFileContextCallback callback) {
        std::move(callback).Run(expected_token);
      });
  EXPECT_CALL(host(), AddFileContextToPage(expected_token, testing::_));

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().CaptureWindow(
      content::DesktopMediaID(content::DesktopMediaID::TYPE_WINDOW, 42),
      future.GetCallback());

  EXPECT_EQ(future.Get(), expected_token);
}

TEST_F(ContextualSearchboxScreenshareControllerTest,
       CaptureWindow_FailsWhileCapturing) {
  SetupScreenshotUploadConfig();
  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>());
  const content::DesktopMediaID window(content::DesktopMediaID::TYPE_WINDOW,
                                       42);
  base::UnguessableToken expected_token = base::UnguessableToken::Create();
  EXPECT_CALL(host(), UploadScreenshot)
      .WillOnce([&](std::string file_name, std::string mime_type,
                    mojo_base::BigBuffer file_bytes,
                    std::optional<lens::ImageEncodingOptions> image_options,
                    MockScreenshareHost::AddFileContextCallback callback) {
        std::move(callback).Run(expected_token);
      });

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> first;
  controller().CaptureWindow(window, first.GetCallback());
  base::test::TestFuture<const std::optional<base::UnguessableToken>&> second;
  controller().CaptureWindow(window, second.GetCallback());

  ASSERT_TRUE(second.IsReady());
  EXPECT_FALSE(second.Get().has_value());
  EXPECT_EQ(first.Get(), expected_token);
}

TEST_F(ContextualSearchboxScreenshareControllerTest,
       CaptureWindow_TinyFrameFails) {
  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>(webrtc::DesktopSize(1, 1)));
  EXPECT_CALL(host(), UploadScreenshot).Times(0);
  EXPECT_CALL(delegate(), OnScreensharePickerClosed()).Times(0);

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().CaptureWindow(
      content::DesktopMediaID(content::DesktopMediaID::TYPE_WINDOW, 42),
      future.GetCallback());

  EXPECT_FALSE(future.Get().has_value());
}

#if BUILDFLAG(IS_WIN)
TEST_F(ContextualSearchboxScreenshareControllerTest,
       CaptureRegionScreenshot_NoPickerDelayOnWindows) {
  // Restore production delay behavior (no testing override).
  controller().set_screen_capture_delay_for_testing(std::nullopt);

  const base::TimeTicks start_time = base::TimeTicks::Now();
  bool overlay_shown = false;
  EXPECT_CALL(delegate(), ShowRegionSelectOverlay)
      .WillOnce([&](const SkBitmap& screenshot,
                    const ContextualSearchboxScreenshareController::
                        RegionCaptureSource& source,
                    ContextualSearchboxScreenshareController::Delegate::
                        RegionSelectedCallback callback) {
        overlay_shown = true;
        std::move(callback).Run(SkBitmap());
      });

  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>(webrtc::DesktopSize(1000, 800)));

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().CaptureRegionScreenshot(future.GetCallback());

  EXPECT_FALSE(future.Get().has_value());
  EXPECT_TRUE(overlay_shown);
  // Under TimeSource::MOCK_TIME, `future.Get()` only advances mock time if a
  // delayed task was posted. Verify that no 500ms picker close delay elapsed.
  EXPECT_EQ(base::TimeTicks::Now() - start_time, base::TimeDelta());
}

TEST_F(ContextualSearchboxScreenshareControllerTest,
       CaptureWindow_NoPickerDelayOnWindows) {
  // Restore production delay behavior (no testing override).
  controller().set_screen_capture_delay_for_testing(std::nullopt);
  SetupScreenshotUploadConfig();
  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>());
  EXPECT_CALL(host(), UploadScreenshot)
      .WillOnce([](std::string file_name, std::string mime_type,
                   mojo_base::BigBuffer file_bytes,
                   std::optional<lens::ImageEncodingOptions> image_options,
                   MockScreenshareHost::AddFileContextCallback callback) {
        std::move(callback).Run(base::UnguessableToken::Create());
      });

  const base::TimeTicks start_time = base::TimeTicks::Now();
  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().CaptureWindow(
      content::DesktopMediaID(content::DesktopMediaID::TYPE_WINDOW, 42),
      future.GetCallback());

  EXPECT_TRUE(future.Get().has_value());
  // No picker was shown, so no picker close delay should elapse.
  EXPECT_EQ(base::TimeTicks::Now() - start_time, base::TimeDelta());
}
#endif

TEST(ContextualSearchboxScreenshareControllerStaticTest, UsesNativePicker) {
#if BUILDFLAG(IS_MAC)
  {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures(
        /*enabled_features=*/{media::kUseSCContentSharingPicker,
                              kOmniboxEverywhereNativeScreenPicker},
        /*disabled_features=*/{});
    EXPECT_EQ(ContextualSearchboxScreenshareController::UsesNativePicker(),
              base::mac::MacOSVersion() >= 26'04'00);
  }
  {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures(
        /*enabled_features=*/{media::kUseSCContentSharingPicker},
        /*disabled_features=*/{kOmniboxEverywhereNativeScreenPicker});
    EXPECT_FALSE(ContextualSearchboxScreenshareController::UsesNativePicker());
  }
  {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures(
        /*enabled_features=*/{kOmniboxEverywhereNativeScreenPicker},
        /*disabled_features=*/{media::kUseSCContentSharingPicker});
    EXPECT_FALSE(ContextualSearchboxScreenshareController::UsesNativePicker());
  }
#else
  EXPECT_FALSE(ContextualSearchboxScreenshareController::UsesNativePicker());
#endif  // BUILDFLAG(IS_MAC)
}

#if BUILDFLAG(IS_MAC)
using content::desktop_capture::ScopedNativePickerForTesting;

TEST_F(ContextualSearchboxScreenshareControllerTest,
       StartScreenshare_NativePicker_Success) {
  if (base::mac::MacOSVersion() < 26'04'00) {
    GTEST_SKIP() << "Native picker only enabled on macOS 26.4+";
  }

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{media::kUseSCContentSharingPicker,
                            kOmniboxEverywhereNativeScreenPicker},
      /*disabled_features=*/{});
  SetupScreenshotUploadConfig();

  bool picker_opened_synchronously = false;
  EXPECT_CALL(delegate(), OnScreensharePickerOpened()).WillOnce([&]() {
    picker_opened_synchronously = true;
  });
  EXPECT_CALL(delegate(), OnScreensharePickerClosed());

  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>());
  ScopedNativePickerForTesting scoped_picker(
      ScopedNativePickerForTesting::Action::kSelectSource);

  base::UnguessableToken expected_token = base::UnguessableToken::Create();
  EXPECT_CALL(host(), UploadScreenshot)
      .WillOnce([&](std::string file_name, std::string mime_type,
                    mojo_base::BigBuffer file_bytes,
                    std::optional<lens::ImageEncodingOptions> image_options,
                    MockScreenshareHost::AddFileContextCallback callback) {
        EXPECT_EQ(file_name, "Screenshot.png");
        EXPECT_EQ(mime_type, "image/png");
        EXPECT_TRUE(image_options.has_value());
        std::move(callback).Run(expected_token);
      });

  EXPECT_CALL(host(), AddFileContextToPage(expected_token, testing::_))
      .WillOnce([&](const base::UnguessableToken& token,
                    searchbox::mojom::SelectedFileInfoPtr file_info) {
        EXPECT_EQ(file_info->file_name, "Screenshot.png");
        EXPECT_EQ(file_info->mime_type, "image/png");
        EXPECT_TRUE(file_info->image_data_url.has_value());
        if (file_info->image_data_url.has_value()) {
          EXPECT_TRUE(base::StartsWith(*file_info->image_data_url,
                                       "data:image/png;base64,"));
        }
      });

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().StartScreenshare(/*prefer_entire_screen=*/false,
                                future.GetCallback());
  EXPECT_TRUE(picker_opened_synchronously);
  EXPECT_TRUE(controller().IsScreenshareInProgress());

  EXPECT_TRUE(future.Get().has_value());
  EXPECT_EQ(*future.Get(), expected_token);
}

TEST_F(ContextualSearchboxScreenshareControllerTest,
       StartScreenshare_NativePicker_Cancelled) {
  if (base::mac::MacOSVersion() < 26'04'00) {
    GTEST_SKIP() << "Native picker only enabled on macOS 26.4+";
  }

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{media::kUseSCContentSharingPicker,
                            kOmniboxEverywhereNativeScreenPicker},
      /*disabled_features=*/{});

  EXPECT_CALL(delegate(), OnScreensharePickerOpened());
  EXPECT_CALL(delegate(), OnScreensharePickerClosed());

  ScopedNativePickerForTesting scoped_picker(
      ScopedNativePickerForTesting::Action::kCancel);

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().StartScreenshare(/*prefer_entire_screen=*/false,
                                future.GetCallback());

  EXPECT_FALSE(future.Get().has_value());
}

TEST_F(ContextualSearchboxScreenshareControllerTest,
       StartScreenshare_NativePicker_Error_FallsBackToDefaultPicker) {
  if (base::mac::MacOSVersion() < 26'04'00) {
    GTEST_SKIP() << "Native picker only enabled on macOS 26.4+";
  }

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{media::kUseSCContentSharingPicker,
                            kOmniboxEverywhereNativeScreenPicker},
      /*disabled_features=*/{});
  SetupScreenshotUploadConfig();

  EXPECT_CALL(delegate(), OnScreensharePickerOpened());
  EXPECT_CALL(delegate(), OnScreensharePickerClosed());

  FakeDesktopMediaPickerFactory picker_factory;
  CreateController(&picker_factory);

  FakeDesktopMediaPickerFactory::TestFlags test_flags;
  test_flags.expect_screens = true;
  test_flags.expect_windows = true;
  test_flags.picker_result =
      content::DesktopMediaID(content::DesktopMediaID::TYPE_WINDOW, 42);
  picker_factory.SetTestFlags(base::span_from_ref(test_flags));

  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>());
  ScopedNativePickerForTesting scoped_picker(
      ScopedNativePickerForTesting::Action::kError);

  base::UnguessableToken expected_token = base::UnguessableToken::Create();
  EXPECT_CALL(host(), UploadScreenshot)
      .WillOnce([&](std::string file_name, std::string mime_type,
                    mojo_base::BigBuffer file_bytes,
                    std::optional<lens::ImageEncodingOptions> image_options,
                    MockScreenshareHost::AddFileContextCallback callback) {
        EXPECT_EQ(file_name, "Screenshot.png");
        EXPECT_EQ(mime_type, "image/png");
        EXPECT_TRUE(image_options.has_value());
        std::move(callback).Run(expected_token);
      });

  EXPECT_CALL(host(), AddFileContextToPage(expected_token, testing::_))
      .WillOnce([&](const base::UnguessableToken& token,
                    searchbox::mojom::SelectedFileInfoPtr file_info) {
        EXPECT_EQ(file_info->file_name, "Screenshot.png");
        EXPECT_EQ(file_info->mime_type, "image/png");
        EXPECT_TRUE(file_info->image_data_url.has_value());
        if (file_info->image_data_url.has_value()) {
          EXPECT_TRUE(base::StartsWith(*file_info->image_data_url,
                                       "data:image/png;base64,"));
        }
      });

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().StartScreenshare(/*prefer_entire_screen=*/false,
                                future.GetCallback());

  EXPECT_TRUE(future.Get().has_value());
  EXPECT_EQ(*future.Get(), expected_token);
}

TEST_F(ContextualSearchboxScreenshareControllerTest,
       CancelChromeDefaultPicker_CancelsPickerAndNotifiesClosed) {
  base::RepeatingClosure on_destroying;
  DesktopMediaPicker::DoneCallback done_callback;
  ControlledDesktopMediaPickerFactory picker_factory(&on_destroying,
                                                     &done_callback);
  CreateController(&picker_factory);

  EXPECT_CALL(delegate(), OnScreensharePickerOpened());
  EXPECT_CALL(delegate(), OnScreensharePickerClosed());

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().StartScreenshare(/*prefer_entire_screen=*/false,
                                future.GetCallback());
  EXPECT_TRUE(controller().screenshare_picker_controller_for_testing());
  EXPECT_TRUE(controller().IsScreenshareInProgress());

  EXPECT_TRUE(controller().CancelChromeDefaultPicker());
  EXPECT_FALSE(controller().screenshare_picker_controller_for_testing());
  EXPECT_FALSE(controller().IsScreenshareInProgress());
  EXPECT_FALSE(future.Get().has_value());
}

TEST_F(ContextualSearchboxScreenshareControllerTest,
       CancelChromeDefaultPicker_NoOpWhenNoPickerOpen) {
  CreateController();
  EXPECT_CALL(delegate(), OnScreensharePickerClosed()).Times(0);

  EXPECT_FALSE(controller().IsScreenshareInProgress());
  EXPECT_FALSE(controller().CancelChromeDefaultPicker());
  EXPECT_FALSE(controller().IsScreenshareInProgress());
}

TEST_F(ContextualSearchboxScreenshareControllerTest,
       CaptureRegionScreenshot_NativePicker_Success) {
  if (base::mac::MacOSVersion() < 26'04'00) {
    GTEST_SKIP()
        << "Native picker for region capture only enabled on macOS 26.4+";
  }

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{media::kUseSCContentSharingPicker,
                            kOmniboxEverywhereNativeScreenPicker},
      /*disabled_features=*/{});
  SetupScreenshotUploadConfig();

  EXPECT_CALL(delegate(), OnScreensharePickerOpened());
  EXPECT_CALL(delegate(), OnScreensharePickerClosed());
  EXPECT_CALL(delegate(), ShowRegionSelectOverlay)
      .WillOnce([](const SkBitmap& screenshot,
                   const ContextualSearchboxScreenshareController::
                       RegionCaptureSource& source,
                   ContextualSearchboxScreenshareController::Delegate::
                       RegionSelectedCallback callback) {
        EXPECT_EQ(source.type, ContextualSearchboxScreenshareController::
                                   RegionCaptureSource::Type::kSpecificDisplay);
        EXPECT_EQ(source.display_id, 42);
        std::move(callback).Run(screenshot);
      });

  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>());
  ScopedNativePickerForTesting scoped_picker(
      ScopedNativePickerForTesting::Action::kSelectSource, /*session_id=*/1,
      webrtc::DesktopCapturer::Source{1, "Mock Screen", 42});

  base::UnguessableToken expected_token = base::UnguessableToken::Create();
  EXPECT_CALL(host(), UploadScreenshot)
      .WillOnce([&](std::string file_name, std::string mime_type,
                    mojo_base::BigBuffer file_bytes,
                    std::optional<lens::ImageEncodingOptions> image_options,
                    MockScreenshareHost::AddFileContextCallback callback) {
        EXPECT_EQ(file_name, "Screenshot.png");
        EXPECT_EQ(mime_type, "image/png");
        EXPECT_TRUE(image_options.has_value());
        std::move(callback).Run(expected_token);
      });

  EXPECT_CALL(host(), AddFileContextToPage(expected_token, testing::_))
      .WillOnce([&](const base::UnguessableToken& token,
                    searchbox::mojom::SelectedFileInfoPtr file_info) {
        EXPECT_EQ(file_info->file_name, "Screenshot.png");
        EXPECT_EQ(file_info->mime_type, "image/png");
        EXPECT_TRUE(file_info->image_data_url.has_value());
      });

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().CaptureRegionScreenshot(future.GetCallback());

  EXPECT_TRUE(future.Get().has_value());
  EXPECT_EQ(*future.Get(), expected_token);
}

TEST_F(ContextualSearchboxScreenshareControllerTest,
       CaptureRegionScreenshot_NativePicker_Cancelled) {
  if (base::mac::MacOSVersion() < 26'04'00) {
    GTEST_SKIP()
        << "Native picker for region capture only enabled on macOS 26.4+";
  }

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{media::kUseSCContentSharingPicker,
                            kOmniboxEverywhereNativeScreenPicker},
      /*disabled_features=*/{});

  EXPECT_CALL(delegate(), OnScreensharePickerOpened());
  EXPECT_CALL(delegate(), OnScreensharePickerClosed());

  ScopedNativePickerForTesting scoped_picker(
      ScopedNativePickerForTesting::Action::kCancel);

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().CaptureRegionScreenshot(future.GetCallback());

  EXPECT_FALSE(future.Get().has_value());
}

TEST_F(ContextualSearchboxScreenshareControllerTest,
       CaptureRegionScreenshot_DefaultPicker_Cancelled) {
  EXPECT_CALL(delegate(), OnScreensharePickerOpened());
  EXPECT_CALL(delegate(), OnScreensharePickerClosed());

  default_picker_test_flags().expect_screens = true;
  default_picker_test_flags().expect_windows = false;
  default_picker_test_flags().picker_result = content::DesktopMediaID();
  default_picker_factory().SetTestFlags(
      base::span_from_ref(default_picker_test_flags()));

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().CaptureRegionScreenshot(future.GetCallback());

  EXPECT_FALSE(future.Get().has_value());
}

TEST_F(ContextualSearchboxScreenshareControllerTest,
       StartScreenshare_UseSCContentSharingPickerDisabled_UsesDefaultPicker) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{kOmniboxEverywhereNativeScreenPicker},
      /*disabled_features=*/{media::kUseSCContentSharingPicker});
  SetupScreenshotUploadConfig();

  EXPECT_CALL(delegate(), OnScreensharePickerOpened());
  EXPECT_CALL(delegate(), OnScreensharePickerClosed());

  FakeDesktopMediaPickerFactory picker_factory;
  CreateController(&picker_factory);

  FakeDesktopMediaPickerFactory::TestFlags test_flags;
  test_flags.expect_screens = true;
  test_flags.expect_windows = true;
  test_flags.picker_result =
      content::DesktopMediaID(content::DesktopMediaID::TYPE_WINDOW, 42);
  picker_factory.SetTestFlags(base::span_from_ref(test_flags));

  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>());

  base::UnguessableToken expected_token = base::UnguessableToken::Create();
  EXPECT_CALL(host(), UploadScreenshot)
      .WillOnce([&](std::string file_name, std::string mime_type,
                    mojo_base::BigBuffer file_bytes,
                    std::optional<lens::ImageEncodingOptions> image_options,
                    MockScreenshareHost::AddFileContextCallback callback) {
        EXPECT_EQ(file_name, "Screenshot.png");
        EXPECT_EQ(mime_type, "image/png");
        EXPECT_TRUE(image_options.has_value());
        std::move(callback).Run(expected_token);
      });

  EXPECT_CALL(host(), AddFileContextToPage(expected_token, testing::_))
      .WillOnce([&](const base::UnguessableToken& token,
                    searchbox::mojom::SelectedFileInfoPtr file_info) {
        EXPECT_EQ(file_info->file_name, "Screenshot.png");
        EXPECT_EQ(file_info->mime_type, "image/png");
        EXPECT_TRUE(file_info->image_data_url.has_value());
      });

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().StartScreenshare(/*prefer_entire_screen=*/false,
                                future.GetCallback());

  EXPECT_TRUE(future.Get().has_value());
  EXPECT_EQ(*future.Get(), expected_token);
}

namespace {

using DisplaysParams = ContextualSearchboxScreenshareController::Delegate::
    RegionSelectDisplaysParams;
using DisplaysResult = ContextualSearchboxScreenshareController::Delegate::
    RegionSelectDisplaysResult;
using DisplaysCallback = ContextualSearchboxScreenshareController::Delegate::
    RegionSelectDisplaysCallback;
using RegionCaptureSource =
    ContextualSearchboxScreenshareController::RegionCaptureSource;
using RegionSelectedCallback =
    ContextualSearchboxScreenshareController::Delegate::RegionSelectedCallback;

constexpr content::DesktopMediaID::Id kPickedSessionId = 1;
constexpr content::DesktopMediaID::Id kOtherPickedSessionId = 2;
constexpr int64_t kPickedDisplayId = 42;
constexpr int64_t kOtherPickedDisplayId = 43;

SkBitmap CreateTestBitmap(int width, int height, SkColor color = SK_ColorRED) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(width, height);
  bitmap.eraseColor(color);
  return bitmap;
}

// Returns the id that the controller uses for a screen that was picked in the
// native picker as the session `session_id`.
content::DesktopMediaID NativePickerScreen(
    content::DesktopMediaID::Id session_id) {
  content::DesktopMediaID media_id(content::DesktopMediaID::TYPE_SCREEN,
                                   session_id);
  media_id.id_type = content::DesktopMediaID::IdType::kNativePickerSession;
  return media_id;
}

class ScopedScreenOverride {
 public:
  explicit ScopedScreenOverride(display::Screen* new_screen)
      : old_screen_(display::Screen::SetScreenInstance(nullptr)) {
    display::Screen::SetScreenInstance(new_screen);
  }
  ScopedScreenOverride(const ScopedScreenOverride&) = delete;
  ScopedScreenOverride& operator=(const ScopedScreenOverride&) = delete;
  ~ScopedScreenOverride() {
    display::Screen::SetScreenInstance(nullptr);
    if (old_screen_) {
      display::Screen::SetScreenInstance(old_screen_);
    }
  }

 private:
  raw_ptr<display::Screen> old_screen_;
};

// A retained session that holds one capture callback until `Complete()` is
// called or the returned request handle is destroyed.
class ManualRetainedSession
    : public content::desktop_capture::RetainedNativeScreenCaptureSession {
 public:
  std::unique_ptr<content::desktop_capture::ScreenshotCaptureRequest>
  CaptureScreenshot(
      base::OnceCallback<void(const SkBitmap&)> callback) override {
    pending_callback_ = std::move(callback);
    return std::make_unique<RequestHandle>(weak_factory_.GetWeakPtr());
  }

  bool has_pending_capture() const { return !pending_callback_.is_null(); }

  void Complete(const SkBitmap& bitmap) {
    if (!pending_callback_) {
      ADD_FAILURE() << "Complete() called with no in-flight capture request";
      return;
    }
    std::move(pending_callback_).Run(bitmap);
  }

 private:
  class RequestHandle
      : public content::desktop_capture::ScreenshotCaptureRequest {
   public:
    explicit RequestHandle(base::WeakPtr<ManualRetainedSession> session)
        : session_(std::move(session)) {}
    ~RequestHandle() override {
      if (session_) {
        session_->pending_callback_.Reset();
      }
    }

   private:
    base::WeakPtr<ManualRetainedSession> session_;
  };

  base::OnceCallback<void(const SkBitmap&)> pending_callback_;
  base::WeakPtrFactory<ManualRetainedSession> weak_factory_{this};
};

}  // namespace

// Tests that the session of a screen that the user picks in the native picker
// is retained in the `CachedScreenSessionStore` of the `WebContents` and reused
// by later region captures.
class ContextualSearchboxScreenshareControllerSessionCacheTest
    : public ContextualSearchboxScreenshareControllerTest {
 public:
  void SetUp() override {
    ContextualSearchboxScreenshareControllerTest::SetUp();
    if (base::mac::MacOSVersion() < 26'04'00) {
      GTEST_SKIP() << "Native picker only enabled on macOS 26.4+";
    }
    test_screen_ = std::make_unique<display::test::TestScreen>(
        /*create_display=*/false, /*register_screen=*/false);
    screen_override_ =
        std::make_unique<ScopedScreenOverride>(test_screen_.get());
    SetDisplays(
        {display::Display(kPickedDisplayId, gfx::Rect(0, 0, 800, 600))});
    native_picker_features_.InitWithFeatures(
        /*enabled_features=*/{media::kUseSCContentSharingPicker,
                              kOmniboxEverywhereNativeScreenPicker},
        /*disabled_features=*/{});
    SetupScreenshotUploadConfig();
    CachedScreenSessionStore::CreateForWebContents(web_contents());
    ON_CALL(host(), UploadScreenshot)
        .WillByDefault(
            [this](std::string file_name, std::string mime_type,
                   mojo_base::BigBuffer file_bytes,
                   std::optional<lens::ImageEncodingOptions> image_options,
                   MockScreenshareHost::AddFileContextCallback callback) {
              uploaded_screenshot_ = gfx::PNGCodec::Decode(file_bytes);
              std::move(callback).Run(base::UnguessableToken::Create());
            });
  }

  void TearDown() override {
    native_picker_features_.Reset();
    ContextualSearchboxScreenshareControllerTest::TearDown();
    screen_override_.reset();
    test_screen_.reset();
  }

  void SetDisplays(const std::vector<display::Display>& displays) {
    // `DisplayList::RemoveDisplay()` requires removing the primary display
    // last; since `SetDisplays()` adds index 0 as PRIMARY, removing from the
    // back preserves that invariant.
    display::DisplayList& display_list = test_screen_->display_list();
    while (!display_list.displays().empty()) {
      display_list.RemoveDisplay(display_list.displays().back().id());
    }
    for (size_t i = 0; i < displays.size(); ++i) {
      display_list.AddDisplay(displays[i],
                              i == 0 ? display::DisplayList::Type::PRIMARY
                                     : display::DisplayList::Type::NOT_PRIMARY);
    }
  }

  void SetTwoDisplays() {
    SetDisplays(
        {display::Display(kPickedDisplayId, gfx::Rect(0, 0, 800, 600)),
         display::Display(kOtherPickedDisplayId, gfx::Rect(800, 0, 800, 600))});
  }

  std::optional<base::UnguessableToken> CaptureRegion() {
    base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
    controller().CaptureRegionScreenshot(future.GetCallback());
    return future.Get();
  }

  // Caches `kPickedDisplayId` with a second uncached display connected and
  // expects the per-display overlay to report `kShareDisplayRequested`.
  void ExpectShareDisplayRequestFromOverlay() {
    SetTwoDisplays();
    session_factory_.SetCaptureResult(kPickedSessionId,
                                      CreateTestBitmap(40, 30, SK_ColorGREEN));
    ASSERT_TRUE(PickScreen(controller(), kPickedSessionId, kPickedDisplayId)
                    .has_value());
    testing::Mock::VerifyAndClearExpectations(&delegate());
    EXPECT_CALL(delegate(), OnScreensharePickerOpened()).Times(1);
    EXPECT_CALL(delegate(), OnScreensharePickerClosed()).Times(1);
    EXPECT_CALL(delegate(), ShowRegionSelectOverlayForDisplays)
        .WillOnce([](const DisplaysParams& params, DisplaysCallback callback) {
          ASSERT_EQ(params.screenshots.size(), 1u);
          EXPECT_TRUE(params.screenshots.contains(kPickedDisplayId));
          std::move(callback).Run(
              {.outcome = DisplaysResult::Outcome::kShareDisplayRequested});
        });
  }

  CachedScreenSessionStore* store() {
    return CachedScreenSessionStore::FromWebContents(web_contents());
  }

  // Has the user pick the screen `display_id` in the native picker, as the
  // session `session_id`, for an "Entire screen" request of
  // `screenshare_controller`. Returns what the request completed with.
  std::optional<base::UnguessableToken> PickScreen(
      ContextualSearchboxScreenshareController& screenshare_controller,
      content::DesktopMediaID::Id session_id,
      int64_t display_id) {
    ScopedNativePickerForTesting scoped_picker(
        ScopedNativePickerForTesting::Action::kSelectSource, session_id,
        webrtc::DesktopCapturer::Source{session_id, "Mock Screen", display_id});
    base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
    screenshare_controller.StartScreenshare(/*prefer_entire_screen=*/true,
                                            future.GetCallback());
    return future.Get();
  }

 protected:
  // Makes `RetainNativeScreenCaptureSession()` hand out fake sessions, and
  // records which sessions were retained and released.
  content::desktop_capture::
      ScopedRetainedNativeScreenCaptureSessionFactoryForTesting
          session_factory_;
  // The screenshot that was last uploaded to the host.
  SkBitmap uploaded_screenshot_;

 private:
  std::unique_ptr<display::test::TestScreen> test_screen_;
  std::unique_ptr<ScopedScreenOverride> screen_override_;
  base::test::ScopedFeatureList native_picker_features_;
};

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       PickedScreenIsRetainedAndCapturedThroughSession) {
  session_factory_.SetCaptureResult(kPickedSessionId, CreateTestBitmap(40, 30));

  EXPECT_TRUE(
      PickScreen(controller(), kPickedSessionId, kPickedDisplayId).has_value());

  ASSERT_EQ(session_factory_.retain_calls().size(), 1u);
  EXPECT_EQ(session_factory_.retain_calls()[0].source,
            NativePickerScreen(kPickedSessionId));
  EXPECT_THAT(store()->GetCachedDisplayIds(),
              testing::ElementsAre(kPickedDisplayId));
  // The uploaded screenshot is the one that the retained session captured.
  EXPECT_EQ(uploaded_screenshot_.width(), 40);
  EXPECT_EQ(uploaded_screenshot_.height(), 30);
}

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       RegionCaptureRetainsPickedScreen) {
  session_factory_.SetCaptureResult(kPickedSessionId, CreateTestBitmap(40, 30));
  EXPECT_CALL(delegate(), ShowRegionSelectOverlay)
      .WillOnce([](const SkBitmap& screenshot,
                   const ContextualSearchboxScreenshareController::
                       RegionCaptureSource& source,
                   ContextualSearchboxScreenshareController::Delegate::
                       RegionSelectedCallback callback) {
        // The overlay shows the screenshot that the retained session captured.
        EXPECT_EQ(screenshot.width(), 40);
        EXPECT_EQ(screenshot.height(), 30);
        EXPECT_EQ(source.display_id, kPickedDisplayId);
        std::move(callback).Run(screenshot);
      });
  ScopedNativePickerForTesting scoped_picker(
      ScopedNativePickerForTesting::Action::kSelectSource, kPickedSessionId,
      webrtc::DesktopCapturer::Source{kPickedSessionId, "Mock Screen",
                                      kPickedDisplayId});

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().CaptureRegionScreenshot(future.GetCallback());

  EXPECT_TRUE(future.Get().has_value());
  ASSERT_EQ(session_factory_.retain_calls().size(), 1u);
  EXPECT_EQ(session_factory_.retain_calls()[0].source,
            NativePickerScreen(kPickedSessionId));
  EXPECT_THAT(store()->GetCachedDisplayIds(),
              testing::ElementsAre(kPickedDisplayId));
}

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       PickedWindowIsNotRetained) {
  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>());
  // The picked window is on a known display, but only screens are retained.
  ScopedNativePickerForTesting scoped_picker(
      ScopedNativePickerForTesting::Action::kSelectSource, kPickedSessionId,
      webrtc::DesktopCapturer::Source{kPickedSessionId, "Mock Window",
                                      kPickedDisplayId});

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().StartScreenshare(/*prefer_entire_screen=*/false,
                                future.GetCallback());

  EXPECT_TRUE(future.Get().has_value());
  EXPECT_TRUE(session_factory_.retain_calls().empty());
  EXPECT_THAT(store()->GetCachedDisplayIds(), testing::IsEmpty());
}

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       PickingCachedDisplayReplacesItsSession) {
  ASSERT_TRUE(
      PickScreen(controller(), kPickedSessionId, kPickedDisplayId).has_value());
  ASSERT_TRUE(PickScreen(controller(), kOtherPickedSessionId, kPickedDisplayId)
                  .has_value());

  EXPECT_EQ(session_factory_.retain_calls().size(), 2u);
  // Retaining the second session released the first one.
  EXPECT_THAT(session_factory_.released_session_ids(),
              testing::ElementsAre(kPickedSessionId));
  EXPECT_THAT(store()->GetCachedDisplayIds(),
              testing::ElementsAre(kPickedDisplayId));
}

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       UnavailableRetentionCapturesWithoutSession) {
  session_factory_.set_retention_available(false);
  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>(webrtc::DesktopSize(50, 30)));

  EXPECT_TRUE(
      PickScreen(controller(), kPickedSessionId, kPickedDisplayId).has_value());

  // Retaining the session was attempted, but the desktop capturer took the
  // screenshot.
  EXPECT_EQ(session_factory_.retain_calls().size(), 1u);
  EXPECT_THAT(store()->GetCachedDisplayIds(), testing::IsEmpty());
  EXPECT_EQ(uploaded_screenshot_.width(), 50);
  EXPECT_EQ(uploaded_screenshot_.height(), 30);
}

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       MissingStoreCapturesWithoutSession) {
  web_contents()->RemoveUserData(CachedScreenSessionStore::UserDataKey());
  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>(webrtc::DesktopSize(50, 30)));

  EXPECT_TRUE(
      PickScreen(controller(), kPickedSessionId, kPickedDisplayId).has_value());

  EXPECT_TRUE(session_factory_.retain_calls().empty());
  EXPECT_EQ(uploaded_screenshot_.width(), 50);
  EXPECT_EQ(uploaded_screenshot_.height(), 30);
}

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       ControllersOfOneWebContentsShareStore) {
  ASSERT_TRUE(
      PickScreen(controller(), kPickedSessionId, kPickedDisplayId).has_value());

  ContextualSearchboxScreenshareController other_controller(
      web_contents(), &host(), &delegate());
  ASSERT_TRUE(
      PickScreen(other_controller, kOtherPickedSessionId, kPickedDisplayId)
          .has_value());

  // The second controller replaced the session that the first one cached.
  EXPECT_THAT(session_factory_.released_session_ids(),
              testing::ElementsAre(kPickedSessionId));
  EXPECT_THAT(store()->GetCachedDisplayIds(),
              testing::ElementsAre(kPickedDisplayId));
}

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       FailedCaptureEvictsSession) {
  // An empty bitmap stands for a session that can no longer be captured.
  session_factory_.SetCaptureResult(kPickedSessionId, SkBitmap());

  EXPECT_FALSE(
      PickScreen(controller(), kPickedSessionId, kPickedDisplayId).has_value());

  EXPECT_EQ(session_factory_.retain_calls().size(), 1u);
  EXPECT_THAT(session_factory_.released_session_ids(),
              testing::ElementsAre(kPickedSessionId));
  EXPECT_THAT(store()->GetCachedDisplayIds(), testing::IsEmpty());
}

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       RegionCaptureReusesCachedDisplayWithoutOpeningPicker) {
  SetTwoDisplays();
  session_factory_.SetCaptureResult(kPickedSessionId,
                                    CreateTestBitmap(40, 30, SK_ColorGREEN));
  ASSERT_TRUE(
      PickScreen(controller(), kPickedSessionId, kPickedDisplayId).has_value());
  testing::Mock::VerifyAndClearExpectations(&delegate());

  // Cancelling picker proves the cached display is reused without opening it.
  ScopedNativePickerForTesting scoped_picker(
      ScopedNativePickerForTesting::Action::kCancel);

  EXPECT_CALL(delegate(), OnScreensharePickerOpened()).Times(1);
  EXPECT_CALL(delegate(), OnScreensharePickerClosed()).Times(1);
  EXPECT_CALL(delegate(), ShowRegionSelectOverlay).Times(0);
  EXPECT_CALL(delegate(), ShowRegionSelectOverlayForDisplays)
      .WillOnce([](const DisplaysParams& params, DisplaysCallback callback) {
        ASSERT_EQ(params.screenshots.size(), 1u);
        ASSERT_TRUE(params.screenshots.contains(kPickedDisplayId));
        const SkBitmap& bmp = params.screenshots.at(kPickedDisplayId);
        EXPECT_EQ(bmp.width(), 40);
        EXPECT_EQ(bmp.height(), 30);
        EXPECT_EQ(bmp.getColor(0, 0), SK_ColorGREEN);
        std::move(callback).Run(
            {.outcome = DisplaysResult::Outcome::kSelected,
             .bitmap = CreateTestBitmap(20, 15, SK_ColorGREEN)});
      });

  EXPECT_TRUE(CaptureRegion().has_value());
  EXPECT_EQ(session_factory_.retain_calls().size(), 1u);
  EXPECT_EQ(uploaded_screenshot_.width(), 20);
  EXPECT_EQ(uploaded_screenshot_.height(), 15);
}

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       RegionCaptureCapturesMultipleCachedDisplaysSequentially) {
  SetTwoDisplays();
  auto first = std::make_unique<ManualRetainedSession>();
  auto second = std::make_unique<ManualRetainedSession>();
  ManualRetainedSession* first_ptr = first.get();
  ManualRetainedSession* second_ptr = second.get();
  store()->SetSessionForTesting(kPickedDisplayId, std::move(first));
  store()->SetSessionForTesting(kOtherPickedDisplayId, std::move(second));

  testing::MockFunction<void()> checkpoint_after_start;
  testing::MockFunction<void()> checkpoint_after_overlay;
  DisplaysCallback overlay_callback;
  {
    testing::InSequence seq;
    EXPECT_CALL(delegate(), OnScreensharePickerOpened()).Times(1);
    EXPECT_CALL(checkpoint_after_start, Call());
    EXPECT_CALL(delegate(), ShowRegionSelectOverlayForDisplays)
        .WillOnce([&overlay_callback](const DisplaysParams& params,
                                      DisplaysCallback callback) {
          ASSERT_EQ(params.screenshots.size(), 2u);
          EXPECT_EQ(params.screenshots.at(kPickedDisplayId).width(), 40);
          EXPECT_EQ(params.screenshots.at(kOtherPickedDisplayId).width(), 60);
          overlay_callback = std::move(callback);
        });
    EXPECT_CALL(checkpoint_after_overlay, Call());
    EXPECT_CALL(delegate(), OnScreensharePickerClosed()).Times(1);
  }

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().CaptureRegionScreenshot(future.GetCallback());

  checkpoint_after_start.Call();
  EXPECT_TRUE(first_ptr->has_pending_capture());
  EXPECT_FALSE(second_ptr->has_pending_capture());
  EXPECT_FALSE(CaptureRegion().has_value());  // Concurrent request rejected.

  first_ptr->Complete(CreateTestBitmap(40, 30, SK_ColorGREEN));
  EXPECT_FALSE(first_ptr->has_pending_capture());
  EXPECT_TRUE(second_ptr->has_pending_capture());
  EXPECT_FALSE(overlay_callback);

  second_ptr->Complete(CreateTestBitmap(60, 50, SK_ColorBLUE));
  ASSERT_TRUE(overlay_callback);
  checkpoint_after_overlay.Call();
  EXPECT_FALSE(CaptureRegion().has_value());  // Concurrent request rejected.

  std::move(overlay_callback).Run({});
  EXPECT_FALSE(future.Get().has_value());
  EXPECT_FALSE(controller().IsScreenshareInProgress());
}

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       RegionCaptureDestroyingControllerMidCachedCaptureCancelsCleanly) {
  auto session = std::make_unique<ManualRetainedSession>();
  ManualRetainedSession* session_ptr = session.get();
  store()->SetSessionForTesting(kPickedDisplayId, std::move(session));

  EXPECT_CALL(delegate(), OnScreensharePickerOpened()).Times(1);
  EXPECT_CALL(delegate(), OnScreensharePickerClosed()).Times(1);

  base::test::TestFuture<const std::optional<base::UnguessableToken>&> future;
  controller().CaptureRegionScreenshot(future.GetCallback());
  ASSERT_TRUE(session_ptr->has_pending_capture());

  CreateController(nullptr);

  EXPECT_FALSE(session_ptr->has_pending_capture());
  EXPECT_TRUE(future.IsReady());
  EXPECT_FALSE(future.Get().has_value());
}

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       RegionCaptureEvictsDisconnectedDisplaysBeforeCapturing) {
  SetTwoDisplays();
  ASSERT_TRUE(
      PickScreen(controller(), kPickedSessionId, kPickedDisplayId).has_value());
  ASSERT_TRUE(
      PickScreen(controller(), kOtherPickedSessionId, kOtherPickedDisplayId)
          .has_value());

  SetDisplays(
      {display::Display(kOtherPickedDisplayId, gfx::Rect(0, 0, 800, 600))});
  session_factory_.SetCaptureResult(kOtherPickedSessionId,
                                    CreateTestBitmap(60, 50, SK_ColorBLUE));
  EXPECT_CALL(delegate(), ShowRegionSelectOverlayForDisplays)
      .WillOnce([](const DisplaysParams& params, DisplaysCallback callback) {
        EXPECT_EQ(params.screenshots.size(), 1u);
        EXPECT_TRUE(params.screenshots.contains(kOtherPickedDisplayId));
        std::move(callback).Run({});
      });

  EXPECT_FALSE(CaptureRegion().has_value());
  EXPECT_THAT(session_factory_.released_session_ids(),
              testing::ElementsAre(kPickedSessionId));
  EXPECT_THAT(store()->GetCachedDisplayIds(),
              testing::ElementsAre(kOtherPickedDisplayId));
}

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       RegionCaptureWithOnlyDisconnectedDisplayCachedOpensPicker) {
  ASSERT_TRUE(
      PickScreen(controller(), kPickedSessionId, kPickedDisplayId).has_value());
  SetDisplays(
      {display::Display(kOtherPickedDisplayId, gfx::Rect(0, 0, 800, 600))});
  session_factory_.SetCaptureResult(kOtherPickedSessionId,
                                    CreateTestBitmap(50, 40, SK_ColorBLUE));

  EXPECT_CALL(delegate(), ShowRegionSelectOverlayForDisplays).Times(0);
  EXPECT_CALL(delegate(), ShowRegionSelectOverlay)
      .WillOnce([](const SkBitmap& screenshot,
                   const RegionCaptureSource& source,
                   RegionSelectedCallback callback) {
        EXPECT_EQ(source.display_id, kOtherPickedDisplayId);
        std::move(callback).Run(screenshot);
      });
  ScopedNativePickerForTesting scoped_picker(
      ScopedNativePickerForTesting::Action::kSelectSource,
      kOtherPickedSessionId,
      webrtc::DesktopCapturer::Source{kOtherPickedSessionId, "Mock Screen",
                                      kOtherPickedDisplayId});

  EXPECT_TRUE(CaptureRegion().has_value());
  EXPECT_THAT(session_factory_.released_session_ids(),
              testing::ElementsAre(kPickedSessionId));
  EXPECT_THAT(store()->GetCachedDisplayIds(),
              testing::ElementsAre(kOtherPickedDisplayId));
}

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       RegionCaptureFailedDisplaysEvictOnlyFailingEntries) {
  constexpr content::DesktopMediaID::Id kThirdSessionId = 3;
  constexpr int64_t kThirdDisplayId = 44;
  SetDisplays(
      {display::Display(kPickedDisplayId, gfx::Rect(0, 0, 800, 600)),
       display::Display(kOtherPickedDisplayId, gfx::Rect(800, 0, 800, 600)),
       display::Display(kThirdDisplayId, gfx::Rect(1600, 0, 800, 600))});
  ASSERT_TRUE(
      PickScreen(controller(), kPickedSessionId, kPickedDisplayId).has_value());
  ASSERT_TRUE(
      PickScreen(controller(), kOtherPickedSessionId, kOtherPickedDisplayId)
          .has_value());
  ASSERT_TRUE(
      PickScreen(controller(), kThirdSessionId, kThirdDisplayId).has_value());

  session_factory_.SetCaptureResult(kPickedSessionId, SkBitmap());
  session_factory_.SetCaptureStartFails(kOtherPickedSessionId, true);
  session_factory_.SetCaptureResult(kThirdSessionId,
                                    CreateTestBitmap(60, 50, SK_ColorBLUE));
  EXPECT_CALL(delegate(), ShowRegionSelectOverlayForDisplays)
      .WillOnce([kThirdDisplayId](const DisplaysParams& params,
                                  DisplaysCallback callback) {
        ASSERT_EQ(params.screenshots.size(), 1u);
        ASSERT_TRUE(params.screenshots.contains(kThirdDisplayId));
        std::move(callback).Run(
            {.outcome = DisplaysResult::Outcome::kSelected,
             .bitmap = params.screenshots.at(kThirdDisplayId)});
      });

  EXPECT_TRUE(CaptureRegion().has_value());
  EXPECT_THAT(
      session_factory_.released_session_ids(),
      testing::UnorderedElementsAre(kPickedSessionId, kOtherPickedSessionId));
  EXPECT_THAT(store()->GetCachedDisplayIds(),
              testing::ElementsAre(kThirdDisplayId));
}

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       RegionCaptureAllCachedDisplaysFailFallsBackToPicker) {
  SetTwoDisplays();
  ASSERT_TRUE(
      PickScreen(controller(), kPickedSessionId, kPickedDisplayId).has_value());
  ASSERT_TRUE(
      PickScreen(controller(), kOtherPickedSessionId, kOtherPickedDisplayId)
          .has_value());
  testing::Mock::VerifyAndClearExpectations(&delegate());

  // Both cached sessions fail (one with an empty frame, one failing to start).
  session_factory_.SetCaptureResult(kPickedSessionId, SkBitmap());
  session_factory_.SetCaptureStartFails(kOtherPickedSessionId, true);

  constexpr content::DesktopMediaID::Id kReplacementSessionId = 3;
  session_factory_.SetCaptureResult(kReplacementSessionId,
                                    CreateTestBitmap(70, 45, SK_ColorBLUE));
  ScopedNativePickerForTesting scoped_picker(
      ScopedNativePickerForTesting::Action::kSelectSource,
      kReplacementSessionId,
      webrtc::DesktopCapturer::Source{kReplacementSessionId, "Mock Screen",
                                      kPickedDisplayId});

  // Picker-opened and picker-closed notifications stay balanced at one each
  // across the failed cached attempt and the fallback picker flow.
  EXPECT_CALL(delegate(), OnScreensharePickerOpened()).Times(1);
  EXPECT_CALL(delegate(), OnScreensharePickerClosed()).Times(1);
  EXPECT_CALL(delegate(), ShowRegionSelectOverlayForDisplays).Times(0);
  EXPECT_CALL(delegate(), ShowRegionSelectOverlay)
      .WillOnce([](const SkBitmap& screenshot,
                   const RegionCaptureSource& source,
                   RegionSelectedCallback callback) {
        EXPECT_EQ(screenshot.width(), 70);
        EXPECT_EQ(screenshot.height(), 45);
        EXPECT_EQ(source.display_id, kPickedDisplayId);
        std::move(callback).Run(screenshot);
      });

  EXPECT_TRUE(CaptureRegion().has_value());
  EXPECT_THAT(session_factory_.released_session_ids(),
              testing::ElementsAre(kPickedSessionId, kOtherPickedSessionId));
  ASSERT_EQ(session_factory_.retain_calls().size(), 3u);
  EXPECT_EQ(session_factory_.retain_calls()[2].source,
            NativePickerScreen(kReplacementSessionId));
  EXPECT_THAT(store()->GetCachedDisplayIds(),
              testing::ElementsAre(kPickedDisplayId));
  EXPECT_EQ(uploaded_screenshot_.width(), 70);
  EXPECT_EQ(uploaded_screenshot_.height(), 45);
  EXPECT_FALSE(controller().IsScreenshareInProgress());
}

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       RegionCaptureFallbackPickerCancelledDoesNotRetry) {
  ASSERT_TRUE(
      PickScreen(controller(), kPickedSessionId, kPickedDisplayId).has_value());
  testing::Mock::VerifyAndClearExpectations(&delegate());

  session_factory_.SetCaptureResult(kPickedSessionId, SkBitmap());
  ScopedNativePickerForTesting scoped_picker(
      ScopedNativePickerForTesting::Action::kCancel);

  EXPECT_CALL(delegate(), OnScreensharePickerOpened()).Times(1);
  EXPECT_CALL(delegate(), OnScreensharePickerClosed()).Times(1);
  EXPECT_CALL(delegate(), ShowRegionSelectOverlayForDisplays).Times(0);
  EXPECT_CALL(delegate(), ShowRegionSelectOverlay).Times(0);

  EXPECT_FALSE(CaptureRegion().has_value());
  EXPECT_EQ(session_factory_.retain_calls().size(), 1u);
  EXPECT_THAT(session_factory_.released_session_ids(),
              testing::ElementsAre(kPickedSessionId));
  EXPECT_THAT(store()->GetCachedDisplayIds(), testing::IsEmpty());
  EXPECT_FALSE(controller().IsScreenshareInProgress());
}

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       RegionCaptureFallbackPickerCaptureFailureDoesNotRetryAgain) {
  ASSERT_TRUE(
      PickScreen(controller(), kPickedSessionId, kPickedDisplayId).has_value());
  testing::Mock::VerifyAndClearExpectations(&delegate());

  // Both the cached session and the newly picked fallback session fail to
  // produce a frame; the fallback picker runs only once.
  session_factory_.SetCaptureResult(kPickedSessionId, SkBitmap());
  session_factory_.SetCaptureResult(kOtherPickedSessionId, SkBitmap());
  ScopedNativePickerForTesting scoped_picker(
      ScopedNativePickerForTesting::Action::kSelectSource,
      kOtherPickedSessionId,
      webrtc::DesktopCapturer::Source{kOtherPickedSessionId, "Mock Screen",
                                      kPickedDisplayId});

  EXPECT_CALL(delegate(), OnScreensharePickerOpened()).Times(1);
  EXPECT_CALL(delegate(), OnScreensharePickerClosed()).Times(1);
  EXPECT_CALL(delegate(), ShowRegionSelectOverlayForDisplays).Times(0);
  EXPECT_CALL(delegate(), ShowRegionSelectOverlay).Times(0);

  EXPECT_FALSE(CaptureRegion().has_value());
  EXPECT_EQ(session_factory_.retain_calls().size(), 2u);
  EXPECT_THAT(session_factory_.released_session_ids(),
              testing::ElementsAre(kPickedSessionId, kOtherPickedSessionId));
  EXPECT_THAT(store()->GetCachedDisplayIds(), testing::IsEmpty());
  EXPECT_FALSE(controller().IsScreenshareInProgress());
}

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       RegionCaptureFallbackPickerErrorFallsBackToDefaultPicker) {
  FakeDesktopMediaPickerFactory picker_factory;
  CreateController(&picker_factory);
  FakeDesktopMediaPickerFactory::TestFlags test_flags;
  test_flags.expect_screens = true;
  test_flags.expect_windows = false;
  test_flags.picker_result = content::DesktopMediaID(
      content::DesktopMediaID::TYPE_SCREEN, kPickedDisplayId);
  picker_factory.SetTestFlags(base::span_from_ref(test_flags));

  ASSERT_TRUE(
      PickScreen(controller(), kPickedSessionId, kPickedDisplayId).has_value());
  testing::Mock::VerifyAndClearExpectations(&delegate());

  session_factory_.SetCaptureResult(kPickedSessionId, SkBitmap());
  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>(webrtc::DesktopSize(80, 60)));
  ScopedNativePickerForTesting scoped_picker(
      ScopedNativePickerForTesting::Action::kError);

  EXPECT_CALL(delegate(), OnScreensharePickerOpened()).Times(1);
  EXPECT_CALL(delegate(), OnScreensharePickerClosed()).Times(1);
  EXPECT_CALL(delegate(), ShowRegionSelectOverlayForDisplays).Times(0);
  EXPECT_CALL(delegate(), ShowRegionSelectOverlay)
      .WillOnce([](const SkBitmap& screenshot,
                   const RegionCaptureSource& source,
                   RegionSelectedCallback callback) {
        EXPECT_EQ(source.display_id, kPickedDisplayId);
        std::move(callback).Run(screenshot);
      });

  EXPECT_TRUE(CaptureRegion().has_value());
  EXPECT_EQ(uploaded_screenshot_.width(), 80);
  EXPECT_EQ(uploaded_screenshot_.height(), 60);
  EXPECT_FALSE(controller().IsScreenshareInProgress());
}

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       EntireScreenDoesNotReuseCachedSession) {
  ASSERT_TRUE(
      PickScreen(controller(), kPickedSessionId, kPickedDisplayId).has_value());
  EXPECT_TRUE(PickScreen(controller(), kOtherPickedSessionId, kPickedDisplayId)
                  .has_value());
  EXPECT_EQ(session_factory_.retain_calls().size(), 2u);
  EXPECT_THAT(session_factory_.released_session_ids(),
              testing::ElementsAre(kPickedSessionId));
}

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       ContentSharingPolicyDisabledPreventsRetentionAndEvictsMidSession) {
  auto set_content_sharing = [this](bool enabled) {
    profile()->GetPrefs()->SetInteger(
        contextual_search::kSearchContentSharingSettings,
        static_cast<int>(
            enabled
                ? contextual_search::SearchContentSharingSettingsValue::kEnabled
                : contextual_search::SearchContentSharingSettingsValue::
                      kDisabled));
  };

  // With the policy disabled upfront, picking a screen does not retain a
  // session and falls back to a one-shot capture.
  set_content_sharing(false);
  {
    content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
        std::make_unique<FakeDesktopCapturer>(webrtc::DesktopSize(30, 20)));
    EXPECT_TRUE(PickScreen(controller(), kPickedSessionId, kPickedDisplayId)
                    .has_value());
  }
  EXPECT_TRUE(session_factory_.retain_calls().empty());
  EXPECT_THAT(store()->GetCachedDisplayIds(), testing::IsEmpty());

  // Re-enable the policy and cache a session on `kPickedDisplayId`.
  set_content_sharing(true);
  ASSERT_TRUE(
      PickScreen(controller(), kPickedSessionId, kPickedDisplayId).has_value());
  ASSERT_EQ(session_factory_.retain_calls().size(), 1u);
  ASSERT_THAT(store()->GetCachedDisplayIds(),
              testing::ElementsAre(kPickedDisplayId));

  // Disabling the policy mid-session immediately releases the cached handle, so
  // the next region capture opens the native picker instead of reusing the
  // cache and does not retain the newly picked session either.
  set_content_sharing(false);
  EXPECT_THAT(session_factory_.released_session_ids(),
              testing::ElementsAre(kPickedSessionId));
  EXPECT_THAT(store()->GetCachedDisplayIds(), testing::IsEmpty());

  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>(webrtc::DesktopSize(50, 40)));
  ScopedNativePickerForTesting scoped_picker(
      ScopedNativePickerForTesting::Action::kSelectSource,
      kOtherPickedSessionId,
      webrtc::DesktopCapturer::Source{kOtherPickedSessionId, "Mock Screen",
                                      kPickedDisplayId});
  EXPECT_CALL(delegate(), ShowRegionSelectOverlayForDisplays).Times(0);
  EXPECT_CALL(delegate(), ShowRegionSelectOverlay)
      .WillOnce([](const SkBitmap& screenshot,
                   const RegionCaptureSource& source,
                   RegionSelectedCallback callback) {
        EXPECT_EQ(source.display_id, kPickedDisplayId);
        std::move(callback).Run(screenshot);
      });

  EXPECT_TRUE(CaptureRegion().has_value());
  EXPECT_EQ(session_factory_.retain_calls().size(), 1u);
  EXPECT_THAT(store()->GetCachedDisplayIds(), testing::IsEmpty());
}

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       RegionCaptureShareDisplayRequestOpensPickerAndCachesUncachedDisplay) {
  ASSERT_NO_FATAL_FAILURE(ExpectShareDisplayRequestFromOverlay());

  session_factory_.SetCaptureResult(kOtherPickedSessionId,
                                    CreateTestBitmap(60, 50, SK_ColorBLUE));
  ScopedNativePickerForTesting scoped_picker(
      ScopedNativePickerForTesting::Action::kSelectSource,
      kOtherPickedSessionId,
      webrtc::DesktopCapturer::Source{kOtherPickedSessionId, "Mock Screen",
                                      kOtherPickedDisplayId});
  EXPECT_CALL(delegate(), ShowRegionSelectOverlay)
      .WillOnce([](const SkBitmap& screenshot,
                   const RegionCaptureSource& source,
                   RegionSelectedCallback callback) {
        EXPECT_EQ(source.type, RegionCaptureSource::Type::kSpecificDisplay);
        EXPECT_EQ(source.display_id, kOtherPickedDisplayId);
        EXPECT_EQ(screenshot.width(), 60);
        EXPECT_EQ(screenshot.height(), 50);
        std::move(callback).Run(CreateTestBitmap(25, 20, SK_ColorBLUE));
      });

  EXPECT_TRUE(CaptureRegion().has_value());
  EXPECT_EQ(session_factory_.retain_calls().size(), 2u);
  EXPECT_THAT(
      store()->GetCachedDisplayIds(),
      testing::UnorderedElementsAre(kPickedDisplayId, kOtherPickedDisplayId));
  EXPECT_EQ(uploaded_screenshot_.width(), 25);
  EXPECT_EQ(uploaded_screenshot_.height(), 20);
  EXPECT_FALSE(controller().IsScreenshareInProgress());
}

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       RegionCaptureShareDisplayRequestPickerCancelledResolvesOnce) {
  ASSERT_NO_FATAL_FAILURE(ExpectShareDisplayRequestFromOverlay());

  ScopedNativePickerForTesting scoped_picker(
      ScopedNativePickerForTesting::Action::kCancel);
  EXPECT_CALL(delegate(), ShowRegionSelectOverlay).Times(0);

  EXPECT_FALSE(CaptureRegion().has_value());
  EXPECT_EQ(session_factory_.retain_calls().size(), 1u);
  EXPECT_TRUE(session_factory_.released_session_ids().empty());
  EXPECT_THAT(store()->GetCachedDisplayIds(),
              testing::ElementsAre(kPickedDisplayId));
  EXPECT_FALSE(controller().IsScreenshareInProgress());
}

TEST_F(ContextualSearchboxScreenshareControllerSessionCacheTest,
       RegionCaptureShareDisplayRequestPickerErrorFallsBackToDefaultPicker) {
  FakeDesktopMediaPickerFactory picker_factory;
  CreateController(&picker_factory);
  FakeDesktopMediaPickerFactory::TestFlags test_flags;
  test_flags.expect_screens = true;
  test_flags.expect_windows = false;
  test_flags.picker_result = content::DesktopMediaID(
      content::DesktopMediaID::TYPE_SCREEN, kOtherPickedDisplayId);
  picker_factory.SetTestFlags(base::span_from_ref(test_flags));

  ASSERT_NO_FATAL_FAILURE(ExpectShareDisplayRequestFromOverlay());

  content::desktop_capture::ScopedDesktopCapturerForTesting scoped_capturer(
      std::make_unique<FakeDesktopCapturer>(webrtc::DesktopSize(80, 60)));
  ScopedNativePickerForTesting scoped_picker(
      ScopedNativePickerForTesting::Action::kError);
  EXPECT_CALL(delegate(), ShowRegionSelectOverlay)
      .WillOnce([](const SkBitmap& screenshot,
                   const RegionCaptureSource& source,
                   RegionSelectedCallback callback) {
        EXPECT_EQ(source.display_id, kOtherPickedDisplayId);
        std::move(callback).Run(screenshot);
      });

  EXPECT_TRUE(CaptureRegion().has_value());
  EXPECT_EQ(uploaded_screenshot_.width(), 80);
  EXPECT_EQ(uploaded_screenshot_.height(), 60);
  EXPECT_FALSE(controller().IsScreenshareInProgress());
}
#endif

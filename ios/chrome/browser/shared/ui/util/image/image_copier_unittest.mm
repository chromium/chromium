// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/ui/util/image/image_copier.h"

#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import <memory>
#import <optional>
#import <string>
#import <utility>

#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_write_options.h"
#import "ios/chrome/browser/web/model/image_fetch/image_fetch_tab_helper.h"
#import "ios/web/public/navigation/referrer.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/test/ios/ui_image_test_utils.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {

constexpr char kTestImageUrl[] = "https://www.example.com/test_image.png";
constexpr char kTestFrameId[] = "frame_1";

// Creates valid PNG-encoded image data for testing.
NSData* CreateTestPngData() {
  return UIImagePNGRepresentation(
      ui::test::uiimage_utils::UIImageWithSizeAndSolidColor(
          CGSizeMake(1, 1), UIColor.blackColor));
}

// Fake ImageFetchTabHelper capturing callbacks so tests control timing.
class FakeImageFetchTabHelper : public ImageFetchTabHelper {
 public:
  // Attaches a fake image fetch helper to `web_state`.
  static FakeImageFetchTabHelper* CreateForWebState(web::WebState* web_state) {
    auto helper = std::make_unique<FakeImageFetchTabHelper>(web_state);
    FakeImageFetchTabHelper* helper_ptr = helper.get();
    web_state->SetUserData(UserDataKey(), std::move(helper));
    return helper_ptr;
  }

  explicit FakeImageFetchTabHelper(web::WebState* web_state)
      : ImageFetchTabHelper(web_state) {}
  ~FakeImageFetchTabHelper() override = default;

  void GetImageData(const GURL& url,
                    const web::Referrer& referrer,
                    const std::string& frame_id,
                    const url::Origin& frame_origin,
                    ImageDataCallback callback) override {
    pending_callback_ = callback;
  }

  // Invokes the pending fetch callback with `data`.
  void CompleteFetch(NSData* data) {
    ImageDataCallback callback = pending_callback_;
    pending_callback_ = nil;
    ASSERT_TRUE(callback);
    callback(data);
  }

 private:
  ImageDataCallback pending_callback_ = nil;
};

}  // namespace

// Test fixture for ImageCopier.
class ImageCopierTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    tab_helper_ = FakeImageFetchTabHelper::CreateForWebState(&web_state_);
    pasteboard_service_.emplace(
        /*is_off_the_record=*/false,
        base::BindRepeating(&ImageCopierTest::RecordPasteboardWrite,
                            weak_factory_.GetWeakPtr()));
    image_copier_ =
        [[ImageCopier alloc] initWithPasteboardService:&*pasteboard_service_];
  }

  void TearDown() override {
    [image_copier_ stop];
    image_copier_ = nil;
    tab_helper_ = nullptr;
    PlatformTest::TearDown();
  }

  // Triggers an image copy for `kTestImageUrl`.
  void StartCopy() {
    [image_copier_ copyImageAtURL:GURL(kTestImageUrl)
                         referrer:web::Referrer()
                         webState:&web_state_
                          frameID:kTestFrameId
                      frameOrigin:url::Origin()
               baseViewController:nil];
  }

  web::WebTaskEnvironment task_environment_;
  web::FakeWebState web_state_;
  raw_ptr<FakeImageFetchTabHelper> tab_helper_ = nullptr;
  NSArray<NSDictionary<NSString*, id>*>* recorded_items_;
  std::optional<PasteboardService> pasteboard_service_;
  ImageCopier* image_copier_ = nil;

 private:
  // Records written pasteboard `items` and runs `completion`.
  void RecordPasteboardWrite(NSArray<NSDictionary<NSString*, id>*>* items,
                             PasteboardWriteOptions options,
                             base::OnceClosure completion) {
    recorded_items_ = [items copy];
    std::move(completion).Run();
  }

  base::WeakPtrFactory<ImageCopierTest> weak_factory_{this};
};

// Tests that valid image data is written using its image UTI without the URL.
TEST_F(ImageCopierTest, CopiesValidImageDataWithImageUTI) {
  StartCopy();
  NSData* png_data = CreateTestPngData();
  ASSERT_TRUE(png_data);
  tab_helper_->CompleteFetch(png_data);

  ASSERT_EQ(1u, recorded_items_.count);
  EXPECT_NSEQ(@{UTTypePNG.identifier : png_data}, recorded_items_[0]);
}

// Tests that invalid image data falls back to writing the image URL.
TEST_F(ImageCopierTest, FallsBackToURLWhenImageDataIsInvalid) {
  StartCopy();
  tab_helper_->CompleteFetch(
      [@"not_an_image" dataUsingEncoding:NSUTF8StringEncoding]);

  ASSERT_EQ(1u, recorded_items_.count);
  NSURL* expected_url =
      [NSURL URLWithString:base::SysUTF8ToNSString(kTestImageUrl)];
  EXPECT_NSEQ(@{UTTypeURL.identifier : expected_url}, recorded_items_[0]);
}

// Tests that calling `-stop` cancels in-flight copies.
TEST_F(ImageCopierTest, StopCancelsInFlightCopy) {
  StartCopy();
  [image_copier_ stop];
  tab_helper_->CompleteFetch(CreateTestPngData());
  EXPECT_EQ(0u, recorded_items_.count);
}

// Tests that `PasteboardService::Shutdown()` before completion skips writing.
TEST_F(ImageCopierTest, ShutdownBeforeCompletionDoesNotWrite) {
  StartCopy();
  pasteboard_service_->Shutdown();
  tab_helper_->CompleteFetch(CreateTestPngData());
  EXPECT_EQ(0u, recorded_items_.count);
}

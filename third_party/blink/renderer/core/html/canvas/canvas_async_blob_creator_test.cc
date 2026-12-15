// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/canvas/canvas_async_blob_creator.h"

#include <utility>

#include "base/run_loop.h"
#include "components/ukm/test_ukm_recorder.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/graphics/image_orientation.h"
#include "third_party/blink/renderer/platform/graphics/static_bitmap_image.h"
#include "third_party/blink/renderer/platform/graphics/unaccelerated_static_bitmap_image.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "third_party/skia/include/core/SkRect.h"
#include "third_party/skia/include/core/SkSurface.h"

namespace blink {

typedef CanvasAsyncBlobCreator::IdleTaskStatus IdleTaskStatus;

class MockCanvasAsyncBlobCreator : public CanvasAsyncBlobCreator {
 public:
  MockCanvasAsyncBlobCreator(scoped_refptr<StaticBitmapImage> image,
                             ImageEncodingMimeType mime_type,
                             Document* document,
                             bool fail_encoder_initialization = false)
      : CanvasAsyncBlobCreator(
            image,
            CanvasAsyncBlobCreator::GetImageEncodeOptionsForMimeType(mime_type),
            kHTMLCanvasToBlobCallback,
            nullptr,
            document->GetExecutionContext(),
            nullptr) {
    if (fail_encoder_initialization)
      fail_encoder_initialization_for_test_ = true;
    enforce_idle_encoding_for_test_ = true;
  }
  void Run() { loop_.Run(); }
  CanvasAsyncBlobCreator::IdleTaskStatus GetIdleTaskStatus() {
    return idle_task_status_;
  }

  MOCK_METHOD0(SignalTaskSwitchInStartTimeoutEventForTesting, void());
  MOCK_METHOD0(SignalTaskSwitchInCompleteTimeoutEventForTesting, void());
  MOCK_METHOD(void, CreateNullAndReturnResult, (), (override));

 private:
  base::RunLoop loop_;

 protected:
  void CreateBlobAndReturnResult(Vector<unsigned char> encoded_image) override {
  }
  void SignalAlternativeCodePathFinishedForTesting() override;
  void PostDelayedTaskToCurrentThread(const base::Location&,
                                      base::OnceClosure,
                                      double delay_ms) override;
};

void MockCanvasAsyncBlobCreator::SignalAlternativeCodePathFinishedForTesting() {
  loop_.Quit();
}

void MockCanvasAsyncBlobCreator::PostDelayedTaskToCurrentThread(
    const base::Location& location,
    base::OnceClosure task,
    double delay_ms) {
  // override delay to 0.
  CanvasAsyncBlobCreator::PostDelayedTaskToCurrentThread(location,
                                                         std::move(task),
                                                         /*delay_ms=*/0);
}

//==============================================================================

class MockCanvasAsyncBlobCreatorWithoutStart
    : public MockCanvasAsyncBlobCreator {
 public:
  MockCanvasAsyncBlobCreatorWithoutStart(scoped_refptr<StaticBitmapImage> image,
                                         Document* document)
      : MockCanvasAsyncBlobCreator(image, kMimeTypePng, document) {}

 protected:
  void ScheduleInitiateEncoding(double) override {
    // Deliberately make scheduleInitiateEncoding do nothing so that idle
    // task never starts
  }
};

//==============================================================================

class MockCanvasAsyncBlobCreatorWithoutComplete
    : public MockCanvasAsyncBlobCreator {
 public:
  MockCanvasAsyncBlobCreatorWithoutComplete(
      scoped_refptr<StaticBitmapImage> image,
      Document* document,
      bool fail_encoder_initialization = false)
      : MockCanvasAsyncBlobCreator(image,
                                   kMimeTypePng,
                                   document,
                                   fail_encoder_initialization) {}

 protected:
  void ScheduleInitiateEncoding(double quality) override {
    PostDelayedTaskToCurrentThread(
        FROM_HERE,
        blink::BindOnce(
            &MockCanvasAsyncBlobCreatorWithoutComplete::InitiateEncoding,
            WrapPersistent(this), quality, base::TimeTicks::Max()),
        /*delay_ms=*/0);
  }

  void IdleEncodeRows(base::TimeTicks deadline) override {
    // Deliberately make idleEncodeRows do nothing so that idle task never
    // completes
  }
};

//==============================================================================

class CanvasAsyncBlobCreatorTest : public PageTestBase {
 public:
  void PrepareMockCanvasAsyncBlobCreatorWithoutStart();
  void PrepareMockCanvasAsyncBlobCreatorWithoutComplete();
  void PrepareMockCanvasAsyncBlobCreatorFail();

 protected:
  CanvasAsyncBlobCreatorTest();
  void TestStartTimeoutFailure();
  void TestIdleTaskAfterFailure();
  MockCanvasAsyncBlobCreator* AsyncBlobCreator() {
    return async_blob_creator_.Get();
  }
  sk_sp<SkImage> GetSkiaImage(CanvasAsyncBlobCreator* creator) {
    return creator->skia_image_;
  }
  ukm::UkmRecorder* UkmRecorder() { return &ukm_recorder_; }
  void TearDown() override;

 private:
  Persistent<MockCanvasAsyncBlobCreator> async_blob_creator_;
  ukm::TestUkmRecorder ukm_recorder_;
};

CanvasAsyncBlobCreatorTest::CanvasAsyncBlobCreatorTest() = default;

scoped_refptr<StaticBitmapImage> CreateTransparentImage(int width, int height) {
  sk_sp<SkSurface> surface =
      SkSurfaces::Raster(SkImageInfo::MakeN32Premul(width, height));
  if (!surface)
    return nullptr;
  return UnacceleratedStaticBitmapImage::Create(surface->makeImageSnapshot());
}

void CanvasAsyncBlobCreatorTest::
    PrepareMockCanvasAsyncBlobCreatorWithoutStart() {
  async_blob_creator_ =
      MakeGarbageCollected<MockCanvasAsyncBlobCreatorWithoutStart>(
          CreateTransparentImage(20, 20), &GetDocument());
}

void CanvasAsyncBlobCreatorTest::
    PrepareMockCanvasAsyncBlobCreatorWithoutComplete() {
  async_blob_creator_ =
      MakeGarbageCollected<MockCanvasAsyncBlobCreatorWithoutComplete>(
          CreateTransparentImage(20, 20), &GetDocument());
}

void CanvasAsyncBlobCreatorTest::PrepareMockCanvasAsyncBlobCreatorFail() {
  // We reuse the class MockCanvasAsyncBlobCreatorWithoutComplete because
  // this test case is expected to fail at initialization step before
  // completion.
  async_blob_creator_ =
      MakeGarbageCollected<MockCanvasAsyncBlobCreatorWithoutComplete>(
          CreateTransparentImage(20, 20), &GetDocument(), true);
}

void CanvasAsyncBlobCreatorTest::TestStartTimeoutFailure() {
  PrepareMockCanvasAsyncBlobCreatorWithoutStart();
  AsyncBlobCreator()->fail_encoder_initialization_for_test_ = true;
  EXPECT_CALL(*AsyncBlobCreator(),
              SignalTaskSwitchInStartTimeoutEventForTesting());
  EXPECT_CALL(*AsyncBlobCreator(), CreateNullAndReturnResult())
      .WillOnce([this] { AsyncBlobCreator()->Dispose(); });
  AsyncBlobCreator()->ScheduleAsyncBlobCreation(1.0);
  AsyncBlobCreator()->Run();

  testing::Mock::VerifyAndClearExpectations(AsyncBlobCreator());
  ASSERT_EQ(IdleTaskStatus::kIdleTaskFailed,
            AsyncBlobCreator()->GetIdleTaskStatus());

  // The original idle task may run after the fallback has released its state.
  EXPECT_CALL(*AsyncBlobCreator(), CreateNullAndReturnResult()).Times(0);
  AsyncBlobCreator()->InitiateEncoding(1.0, base::TimeTicks::Max());
  EXPECT_EQ(IdleTaskStatus::kIdleTaskFailed,
            AsyncBlobCreator()->GetIdleTaskStatus());
  testing::Mock::VerifyAndClearExpectations(AsyncBlobCreator());
}

void CanvasAsyncBlobCreatorTest::TestIdleTaskAfterFailure() {
  PrepareMockCanvasAsyncBlobCreatorWithoutComplete();
  // A queued idle task may run after forced encoding has failed.
  AsyncBlobCreator()->idle_task_status_ = IdleTaskStatus::kIdleTaskFailed;
  AsyncBlobCreator()->Dispose();

  EXPECT_CALL(*AsyncBlobCreator(), CreateNullAndReturnResult()).Times(0);
  AsyncBlobCreator()->CanvasAsyncBlobCreator::IdleEncodeRows(
      base::TimeTicks::Max());
  EXPECT_EQ(IdleTaskStatus::kIdleTaskFailed,
            AsyncBlobCreator()->GetIdleTaskStatus());
  testing::Mock::VerifyAndClearExpectations(AsyncBlobCreator());
}

void CanvasAsyncBlobCreatorTest::TearDown() {
  async_blob_creator_ = nullptr;
  PageTestBase::TearDown();
}

//==============================================================================

TEST_F(CanvasAsyncBlobCreatorTest,
       IdleTaskNotStartedWhenStartTimeoutEventHappens) {
  // This test mocks the scenario when idle task is not started when the
  // StartTimeoutEvent is inspecting the idle task status.
  // The whole image encoding process (including initialization)  will then
  // become carried out in the alternative code path instead.
  PrepareMockCanvasAsyncBlobCreatorWithoutStart();
  EXPECT_CALL(*(AsyncBlobCreator()),
              SignalTaskSwitchInStartTimeoutEventForTesting());

  AsyncBlobCreator()->ScheduleAsyncBlobCreation(1.0);
  AsyncBlobCreator()->Run();

  testing::Mock::VerifyAndClearExpectations(AsyncBlobCreator());
  EXPECT_EQ(IdleTaskStatus::kIdleTaskSwitchedToImmediateTask,
            AsyncBlobCreator()->GetIdleTaskStatus());
}

TEST_F(CanvasAsyncBlobCreatorTest,
       IdleTaskNotCompletedWhenCompleteTimeoutEventHappens) {
  // This test mocks the scenario when idle task is not completed when the
  // CompleteTimeoutEvent is inspecting the idle task status.
  // The remaining image encoding process (excluding initialization)  will
  // then become carried out in the alternative code path instead.
  PrepareMockCanvasAsyncBlobCreatorWithoutComplete();
  EXPECT_CALL(*(AsyncBlobCreator()),
              SignalTaskSwitchInCompleteTimeoutEventForTesting());
  AsyncBlobCreator()->ScheduleAsyncBlobCreation(1.0);
  AsyncBlobCreator()->Run();

  testing::Mock::VerifyAndClearExpectations(AsyncBlobCreator());
  EXPECT_EQ(IdleTaskStatus::kIdleTaskSwitchedToImmediateTask,
            AsyncBlobCreator()->GetIdleTaskStatus());
}

TEST_F(CanvasAsyncBlobCreatorTest, IdleTaskFailedWhenStartTimeoutEventHappens) {
  // Initialization fails before the start timeout checks the idle task status.
  PrepareMockCanvasAsyncBlobCreatorFail();
  EXPECT_CALL(*AsyncBlobCreator(), CreateNullAndReturnResult());
  AsyncBlobCreator()->ScheduleAsyncBlobCreation(1.0);
  AsyncBlobCreator()->Run();

  testing::Mock::VerifyAndClearExpectations(AsyncBlobCreator());
  EXPECT_EQ(IdleTaskStatus::kIdleTaskFailed,
            AsyncBlobCreator()->GetIdleTaskStatus());
}

TEST_F(CanvasAsyncBlobCreatorTest,
       EncoderInitializationFailsAfterStartTimeout) {
  TestStartTimeoutFailure();
}

TEST_F(CanvasAsyncBlobCreatorTest, IdleTaskDoesNotResumeAfterFailure) {
  TestIdleTaskAfterFailure();
}

TEST_F(CanvasAsyncBlobCreatorTest, NoConversionForSrgbPremul) {
  scoped_refptr<StaticBitmapImage> image = CreateTransparentImage(20, 20);
  sk_sp<SkImage> original_sk_image =
      image->PaintImageForCurrentFrame().GetSwSkImage();
  auto* async_blob_creator = MakeGarbageCollected<MockCanvasAsyncBlobCreator>(
      image, kMimeTypePng, &GetDocument());
  // The SkImage should not have been reallocated or converted.
  EXPECT_EQ(GetSkiaImage(async_blob_creator), original_sk_image);
}

// Tests that `CanvasAsyncBlobCreator` applies EXIF orientation when given a
// `StaticBitmapImage` with non-default orientation.
TEST_F(CanvasAsyncBlobCreatorTest, RespectsOrientationForNonDefaultImage) {
  SkBitmap bitmap;
  bitmap.allocPixels(SkImageInfo::MakeN32Premul(8, 4));
  bitmap.erase(SK_ColorRED, SkIRect::MakeXYWH(0, 0, 4, 2));
  bitmap.erase(SK_ColorGREEN, SkIRect::MakeXYWH(4, 0, 4, 2));
  bitmap.erase(SK_ColorBLUE, SkIRect::MakeXYWH(0, 2, 4, 2));
  bitmap.erase(SK_ColorYELLOW, SkIRect::MakeXYWH(4, 2, 4, 2));
  bitmap.setImmutable();
  scoped_refptr<StaticBitmapImage> image =
      UnacceleratedStaticBitmapImage::Create(
          SkImages::RasterFromBitmap(bitmap),
          ImageOrientationEnum::kOriginRightTop);

  auto* async_blob_creator = MakeGarbageCollected<MockCanvasAsyncBlobCreator>(
      image, kMimeTypePng, &GetDocument());
  sk_sp<SkImage> encoded_source = GetSkiaImage(async_blob_creator);
  ASSERT_TRUE(encoded_source);
  EXPECT_EQ(encoded_source->width(), 4);
  EXPECT_EQ(encoded_source->height(), 8);

  SkPixmap pixmap;
  ASSERT_TRUE(encoded_source->peekPixels(&pixmap));
  EXPECT_EQ(pixmap.getColor(0, 0), SK_ColorBLUE);
  EXPECT_EQ(pixmap.getColor(3, 0), SK_ColorRED);
  EXPECT_EQ(pixmap.getColor(0, 7), SK_ColorYELLOW);
  EXPECT_EQ(pixmap.getColor(3, 7), SK_ColorGREEN);
}

}  // namespace blink

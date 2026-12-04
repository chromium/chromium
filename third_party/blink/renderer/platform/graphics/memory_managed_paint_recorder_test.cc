// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/graphics/memory_managed_paint_recorder.h"

#include <array>
#include <initializer_list>
#include <utility>

#include "base/memory/scoped_refptr.h"
#include "cc/paint/display_item_list.h"
#include "cc/paint/element_id.h"
#include "cc/paint/paint_filter.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_image.h"
#include "cc/paint/paint_op.h"
#include "cc/paint/paint_op_buffer.h"
#include "cc/paint/paint_shader.h"
#include "cc/paint/record_paint_canvas.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkBlendMode.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkRect.h"
#include "third_party/skia/include/core/SkTileMode.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

namespace blink {
namespace {

constexpr int kImageSize = 10;
constexpr size_t kImageBytes = kImageSize * kImageSize * 4;

cc::PaintImage MakeTestImage() {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(kImageSize, kImageSize);
  return cc::PaintImage::CreateFromBitmap(bitmap);
}

cc::PaintRecord RecordWithFlags(const cc::PaintFlags& flags) {
  cc::RecordPaintCanvas canvas;
  canvas.drawRect(SkRect::MakeWH(kImageSize, kImageSize), flags);
  return canvas.ReleaseAsRecord();
}

void ExpectTracksImages(cc::PaintRecord record,
                        std::initializer_list<cc::PaintImage> images) {
  MemoryManagedPaintCanvas canvas(gfx::Size(100, 100));
  canvas.drawPicture(std::move(record));
  EXPECT_EQ(canvas.ImageBytesUsed(), images.size() * kImageBytes);
  for (const auto& image : images) {
    EXPECT_TRUE(canvas.IsCachingImage(image.GetContentIdForFrame(0u)));
  }
}

}  // namespace

TEST(MemoryManagedPaintRecorderTest,
     ReleaseMainRecordingReleasesAllReleasableOps) {
  MemoryManagedPaintRecorder recorder(gfx::Size(10, 10), nullptr);

  EXPECT_FALSE(recorder.HasRecordedDrawOps());
  EXPECT_FALSE(recorder.HasReleasableDrawOps());

  recorder.getRecordingCanvas().drawRect({0, 0, 10, 10}, cc::PaintFlags());
  EXPECT_TRUE(recorder.HasRecordedDrawOps());
  EXPECT_TRUE(recorder.HasReleasableDrawOps());

  // `ReleaseMainRecording` releases all ops, leaving the canvas clean.
  recorder.ReleaseMainRecording();
  EXPECT_FALSE(recorder.HasRecordedDrawOps());
  EXPECT_FALSE(recorder.HasReleasableDrawOps());
}

TEST(MemoryManagedPaintRecorderTest,
     ReleaseMainRecordingReleasesAllOpsOutsideLayers) {
  MemoryManagedPaintRecorder recorder(gfx::Size(10, 10), nullptr);

  EXPECT_FALSE(recorder.HasRecordedDrawOps());
  EXPECT_FALSE(recorder.HasReleasableDrawOps());
  EXPECT_FALSE(recorder.HasSideRecording());

  // Side canvases (used for canvas 2d layers) cannot be flushed until closed.
  // Open one and validate that releasing the main canvas only flushes that main
  // recording, not the side one.
  recorder.getRecordingCanvas().drawRect({0, 0, 10, 10}, cc::PaintFlags());
  recorder.BeginSideRecording();
  recorder.getRecordingCanvas().saveLayerAlphaf(0.5f);
  recorder.getRecordingCanvas().drawRect({0, 0, 10, 10}, cc::PaintFlags());
  EXPECT_TRUE(recorder.HasRecordedDrawOps());
  EXPECT_TRUE(recorder.HasReleasableDrawOps());
  EXPECT_TRUE(recorder.HasSideRecording());

  recorder.ReleaseMainRecording();
  EXPECT_TRUE(recorder.HasRecordedDrawOps());
  EXPECT_FALSE(recorder.HasReleasableDrawOps());
  EXPECT_TRUE(recorder.HasSideRecording());

  recorder.getRecordingCanvas().restore();
  EXPECT_TRUE(recorder.HasRecordedDrawOps());
  EXPECT_FALSE(recorder.HasReleasableDrawOps());
  EXPECT_TRUE(recorder.HasSideRecording());

  recorder.EndSideRecording();
  EXPECT_TRUE(recorder.HasRecordedDrawOps());
  EXPECT_TRUE(recorder.HasReleasableDrawOps());
  EXPECT_FALSE(recorder.HasSideRecording());

  recorder.ReleaseMainRecording();
  EXPECT_FALSE(recorder.HasRecordedDrawOps());
  EXPECT_FALSE(recorder.HasReleasableDrawOps());
  EXPECT_FALSE(recorder.HasSideRecording());
}

TEST(MemoryManagedPaintRecorderTest, ReleaseExcessCapacityKeepsRecording) {
  MemoryManagedPaintRecorder recorder(gfx::Size(10, 10), nullptr);
  recorder.ReleaseExcessCapacity();

  recorder.getRecordingCanvas().drawRect({0, 0, 10, 10}, cc::PaintFlags());
  recorder.ReleaseExcessCapacity();
  EXPECT_EQ(recorder.TotalOpCount(), 1u);

  recorder.ReleaseMainRecording();
  recorder.ReleaseExcessCapacity();
  EXPECT_FALSE(recorder.HasRecordedDrawOps());

  recorder.getRecordingCanvas().drawRect({0, 0, 10, 10}, cc::PaintFlags());
  EXPECT_EQ(recorder.ReleaseMainRecording().size(), 1u);
}

TEST(MemoryManagedPaintRecorderTest, DrawPictureTracksDrawImage) {
  MemoryManagedPaintCanvas canvas(gfx::Size(100, 100));
  cc::PaintImage image = MakeTestImage();

  cc::RecordPaintCanvas sub_canvas;
  sub_canvas.drawImage(image, 0, 0);
  canvas.drawPicture(sub_canvas.ReleaseAsRecord(), /*local_ctm=*/true);
  EXPECT_EQ(canvas.ImageBytesUsed(), kImageBytes);
  EXPECT_TRUE(canvas.IsCachingImage(image.GetContentIdForFrame(0u)));

  canvas.ReleaseAsRecord();
  EXPECT_EQ(canvas.ImageBytesUsed(), 0u);
  EXPECT_FALSE(canvas.IsCachingImage(image.GetContentIdForFrame(0u)));
}

TEST(MemoryManagedPaintRecorderTest, DrawPictureDeduplicatesRepeatedImage) {
  cc::PaintImage image = MakeTestImage();
  cc::RecordPaintCanvas sub_canvas;
  sub_canvas.drawImage(image, 0, 0);
  sub_canvas.drawImage(image, 10, 10);
  ExpectTracksImages(sub_canvas.ReleaseAsRecord(), {image});
}

TEST(MemoryManagedPaintRecorderTest, DrawPictureTracksDrawImageRect) {
  cc::PaintImage image = MakeTestImage();
  const SkRect rect = SkRect::MakeWH(kImageSize, kImageSize);
  cc::RecordPaintCanvas sub_canvas;
  sub_canvas.drawImageRect(image, rect, rect, SkSamplingOptions(), nullptr,
                           SkCanvas::kStrict_SrcRectConstraint);
  ExpectTracksImages(sub_canvas.ReleaseAsRecord(), {image});
}

TEST(MemoryManagedPaintRecorderTest, DrawPictureTracksNestedRecord) {
  cc::PaintImage image = MakeTestImage();
  cc::RecordPaintCanvas nested_canvas;
  nested_canvas.drawImage(image, 0, 0);
  cc::RecordPaintCanvas sub_canvas;
  sub_canvas.drawPicture(nested_canvas.ReleaseAsRecord());
  ExpectTracksImages(sub_canvas.ReleaseAsRecord(), {image});
}

TEST(MemoryManagedPaintRecorderTest, DrawPictureTracksImageShader) {
  cc::PaintImage image = MakeTestImage();
  cc::PaintFlags flags;
  flags.setShader(cc::PaintShader::MakeImage(image, SkTileMode::kClamp,
                                             SkTileMode::kClamp, nullptr));
  ExpectTracksImages(RecordWithFlags(flags), {image});
}

TEST(MemoryManagedPaintRecorderTest, DrawPictureTracksPaintRecordShader) {
  cc::PaintImage image = MakeTestImage();
  cc::RecordPaintCanvas shader_canvas;
  shader_canvas.drawImage(image, 0, 0);
  cc::PaintFlags flags;
  flags.setShader(cc::PaintShader::MakePaintRecord(
      shader_canvas.ReleaseAsRecord(), SkRect::MakeWH(10, 10),
      SkTileMode::kClamp, SkTileMode::kClamp, nullptr));
  ExpectTracksImages(RecordWithFlags(flags), {image});
}

TEST(MemoryManagedPaintRecorderTest, DrawPictureTracksImagePaintFilter) {
  cc::PaintImage image = MakeTestImage();
  const SkRect rect = SkRect::MakeWH(kImageSize, kImageSize);
  cc::PaintFlags flags;
  flags.setImageFilter(sk_make_sp<cc::ImagePaintFilter>(
      image, rect, rect, cc::PaintFlags::FilterQuality::kLow));
  ExpectTracksImages(RecordWithFlags(flags), {image});
}

TEST(MemoryManagedPaintRecorderTest, DrawPictureTracksRecordPaintFilter) {
  cc::PaintImage image = MakeTestImage();
  const SkRect rect = SkRect::MakeWH(kImageSize, kImageSize);
  cc::RecordPaintCanvas filter_canvas;
  filter_canvas.drawImage(image, 0, 0);
  cc::PaintFlags flags;
  flags.setImageFilter(
      sk_make_sp<cc::RecordPaintFilter>(filter_canvas.ReleaseAsRecord(), rect));
  ExpectTracksImages(RecordWithFlags(flags), {image});
}

TEST(MemoryManagedPaintRecorderTest, DrawPictureTracksShaderPaintFilter) {
  cc::PaintImage image = MakeTestImage();
  cc::PaintFlags flags;
  flags.setImageFilter(sk_make_sp<cc::ShaderPaintFilter>(
      cc::PaintShader::MakeImage(image, SkTileMode::kClamp, SkTileMode::kClamp,
                                 nullptr),
      1.0f, cc::PaintFlags::FilterQuality::kLow,
      cc::ShaderPaintFilter::Dither::kNo));
  ExpectTracksImages(RecordWithFlags(flags), {image});
}

TEST(MemoryManagedPaintRecorderTest, DrawPictureTracksNestedPaintFilters) {
  cc::PaintImage image1 = MakeTestImage();
  cc::PaintImage image2 = MakeTestImage();
  cc::PaintImage image3 = MakeTestImage();
  const SkRect rect = SkRect::MakeWH(kImageSize, kImageSize);
  auto make_image_filter = [&](const cc::PaintImage& img) {
    return sk_make_sp<cc::ImagePaintFilter>(
        img, rect, rect, cc::PaintFlags::FilterQuality::kLow);
  };
  auto blurred = sk_make_sp<cc::BlurPaintFilter>(2.0f, 2.0f, SkTileMode::kClamp,
                                                 make_image_filter(image1));
  auto blended = sk_make_sp<cc::XfermodePaintFilter>(
      SkBlendMode::kSrcOver, std::move(blurred), make_image_filter(image2));
  const std::array<sk_sp<cc::PaintFilter>, 2> inputs = {
      std::move(blended), make_image_filter(image3)};
  cc::PaintFlags flags;
  flags.setImageFilter(sk_make_sp<cc::MergePaintFilter>(inputs));
  ExpectTracksImages(RecordWithFlags(flags), {image1, image2, image3});
}

TEST(MemoryManagedPaintRecorderTest, DrawPictureTracksSaveLayerFilters) {
  cc::PaintImage filter_image = MakeTestImage();
  cc::PaintImage backdrop_image = MakeTestImage();
  const SkRect rect = SkRect::MakeWH(kImageSize, kImageSize);
  const std::array<sk_sp<cc::PaintFilter>, 1> filters = {
      sk_make_sp<cc::ImagePaintFilter>(filter_image, rect, rect,
                                       cc::PaintFlags::FilterQuality::kLow)};
  cc::PaintOpBuffer buffer;
  buffer.push<cc::SaveLayerFiltersOp>(
      filters,
      sk_make_sp<cc::ImagePaintFilter>(backdrop_image, rect, rect,
                                       cc::PaintFlags::FilterQuality::kLow),
      cc::PaintFlags());
  buffer.push<cc::RestoreOp>();
  ExpectTracksImages(buffer.ReleaseAsRecord(), {filter_image, backdrop_image});
}

TEST(MemoryManagedPaintRecorderTest, DrawPictureTracksDrawScrollingContents) {
  cc::PaintImage image = MakeTestImage();
  auto list = base::MakeRefCounted<cc::DisplayItemList>();
  list->StartPaint();
  list->push<cc::DrawImageOp>(image, 0.f, 0.f);
  list->EndPaintOfUnpaired(gfx::Rect(0, 0, kImageSize, kImageSize));
  list->Finalize();
  cc::PaintOpBuffer buffer;
  buffer.push<cc::DrawScrollingContentsOp>(cc::ElementId(1), std::move(list));
  ExpectTracksImages(buffer.ReleaseAsRecord(), {image});
}

}  // namespace blink

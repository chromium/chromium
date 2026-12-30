// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/x/x11_shm_image_pool.h"

#include <sys/ipc.h>
#include <sys/shm.h>
#include <unistd.h>

#include "base/functional/callback_helpers.h"
#include "base/test/test_future.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "third_party/skia/include/core/SkPaint.h"
#include "third_party/skia/include/core/SkRect.h"
#include "ui/base/x/x11_software_bitmap_presenter.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/gfx/x/connection.h"
#include "ui/gfx/x/xproto.h"

namespace ui {

namespace {

SkColor ExpectedClearedColor(const SkImageInfo& info) {
  return info.isOpaque() ? SK_ColorBLACK : SK_ColorTRANSPARENT;
}

SkColor ReadPixel(SkCanvas* canvas, int x, int y) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(1, 1);
  EXPECT_TRUE(canvas->readPixels(bitmap, x, y));
  return bitmap.getColor(0, 0);
}

struct ScopedWindow {
  x11::Window id;
  ~ScopedWindow() {
    auto* conn = x11::Connection::Get();
    conn->DestroyWindow({id});
    conn->Sync();
    conn->DispatchAll();
  }
};

}  // namespace

// Shared memory segments must not be accessible to other users.
TEST(XShmImagePoolTest, SegmentsAreOwnerOnly) {
  x11::Connection* connection = x11::Connection::Get();
  const x11::Screen& screen = connection->default_screen();
  XShmImagePool pool(connection, screen.root, screen.root_visual,
                     screen.root_depth, /*max_frames_pending=*/2,
                     /*enable_multibuffering=*/true);
  if (!pool.Resize(gfx::Size(64, 64))) {
    GTEST_SKIP() << "MIT-SHM is unavailable";
  }

  struct shm_info info;
  const int max_index =
      shmctl(0, SHM_INFO, reinterpret_cast<struct shmid_ds*>(&info));
  ASSERT_GE(max_index, 0);
  const pid_t pid = getpid();
  int segments = 0;
  for (int i = 0; i <= max_index; ++i) {
    struct shmid_ds ds;
    if (shmctl(i, SHM_STAT, &ds) < 0 || ds.shm_cpid != pid) {
      continue;
    }
    ++segments;
    EXPECT_EQ(0u, ds.shm_perm.mode & 077u);
  }
  EXPECT_GE(segments, 2);
}

// Each frame handed out for painting must match what was last painted, even
// across disjoint partial updates and direct CurrentBitmap() access.
TEST(XShmImagePoolTest, CurrentFrameMatchesLastPaintedFrame) {
  x11::Connection* connection = x11::Connection::Get();
  const x11::Screen& screen = connection->default_screen();
  XShmImagePool pool(connection, screen.root, screen.root_visual,
                     screen.root_depth, /*max_frames_pending=*/2,
                     /*enable_multibuffering=*/true);
  constexpr gfx::Size kSize(64, 64);
  if (!pool.Resize(kSize)) {
    GTEST_SKIP() << "MIT-SHM is unavailable";
  }

  pool.CurrentCanvas()->clear(SK_ColorRED);
  pool.DidPaint(gfx::Rect(kSize));
  pool.SwapBuffers(base::DoNothing());

  // Accessing CurrentBitmap() directly must synchronize frame 0's contents.
  SkBitmap& bitmap1 = pool.CurrentBitmap();
  EXPECT_EQ(SK_ColorRED, bitmap1.getColor(0, 0));
  EXPECT_EQ(SK_ColorRED, bitmap1.getColor(63, 63));
  bitmap1.erase(SK_ColorBLUE, SkIRect::MakeXYWH(0, 0, 8, 8));
  pool.DidPaint(gfx::Rect(0, 0, 8, 8));
  bitmap1.erase(SK_ColorYELLOW, SkIRect::MakeXYWH(48, 48, 8, 8));
  pool.DidPaint(gfx::Rect(48, 48, 8, 8));
  pool.SwapBuffers(base::DoNothing());

  // Frame 0 picks up both disjoint updates while keeping the rest red.
  pool.CurrentCanvas();
  EXPECT_EQ(SK_ColorBLUE, pool.CurrentBitmap().getColor(4, 4));
  EXPECT_EQ(SK_ColorRED, pool.CurrentBitmap().getColor(24, 24));
  EXPECT_EQ(SK_ColorYELLOW, pool.CurrentBitmap().getColor(52, 52));
  pool.SwapBuffers(base::DoNothing());

  // Frame 1 after an unpainted swap keeps its contents intact.
  pool.CurrentCanvas();
  EXPECT_EQ(SK_ColorBLUE, pool.CurrentBitmap().getColor(4, 4));
  EXPECT_EQ(SK_ColorRED, pool.CurrentBitmap().getColor(24, 24));
  EXPECT_EQ(SK_ColorYELLOW, pool.CurrentBitmap().getColor(52, 52));
}

// In-place resizes lazily clear reused shared memory and propagate the cleared
// area to peer frames alongside partial paints.
TEST(XShmImagePoolTest, ResizeClearsReusedFramesLazily) {
  x11::Connection* connection = x11::Connection::Get();
  const x11::Screen& screen = connection->default_screen();
  XShmImagePool pool(connection, screen.root, screen.root_visual,
                     screen.root_depth, /*max_frames_pending=*/2,
                     /*enable_multibuffering=*/true);
  if (!pool.Resize(gfx::Size(64, 64))) {
    GTEST_SKIP() << "MIT-SHM is unavailable";
  }
  const void* const frame0_pixels = pool.CurrentBitmap().getPixels();
  for (int i = 0; i < 2; ++i) {
    pool.CurrentCanvas()->clear(SK_ColorRED);
    pool.DidPaint(gfx::Rect(0, 0, 64, 64));
    pool.SwapBuffers(base::DoNothing());
  }

  ASSERT_TRUE(pool.Resize(gfx::Size(60, 60)));
  SkBitmap& resized0 = pool.CurrentBitmap();
  ASSERT_EQ(frame0_pixels, resized0.getPixels());
  const SkColor cleared = ExpectedClearedColor(resized0.info());
  EXPECT_EQ(cleared, resized0.getColor(10, 10));
  EXPECT_EQ(cleared, resized0.getColor(50, 50));

  resized0.erase(SK_ColorGREEN, SkIRect::MakeXYWH(0, 0, 30, 60));
  pool.DidPaint(gfx::Rect(0, 0, 30, 60));
  pool.SwapBuffers(base::DoNothing());

  SkBitmap& resized1 = pool.CurrentBitmap();
  EXPECT_EQ(SK_ColorGREEN, resized1.getColor(10, 10));
  EXPECT_EQ(cleared, resized1.getColor(50, 50));
}

// End-to-end check that X11SoftwareBitmapPresenter keeps multibuffered SHM
// frames synchronized across partial swaps and in-place resizes.
TEST(XShmImagePoolTest, PresenterSynchronizesMultibufferedFrames) {
  x11::Connection* connection = x11::Connection::Get();
  const x11::Screen& screen = connection->default_screen();
  XShmImagePool probe(connection, screen.root, screen.root_visual,
                      screen.root_depth, /*max_frames_pending=*/1,
                      /*enable_multibuffering=*/false);
  if (!probe.Resize(gfx::Size(64, 64))) {
    GTEST_SKIP() << "MIT-SHM is unavailable";
  }
  x11::Window window = connection->GenerateId<x11::Window>();
  connection->CreateWindow({
      .depth = connection->default_root_depth().depth,
      .wid = window,
      .parent = connection->default_root(),
      .width = 64,
      .height = 64,
      .c_class = x11::WindowClass::InputOutput,
      .visual = connection->default_root_visual().visual_id,
      .override_redirect = x11::Bool32(true),
  });
  connection->Sync();
  ScopedWindow scoped_window{window};

  auto present_and_swap = [&](X11SoftwareBitmapPresenter& presenter,
                              const gfx::Rect& damage,
                              const gfx::Size& expected_size) {
    presenter.EndPaint(damage);
    base::test::TestFuture<const gfx::Size&> swap_ack;
    presenter.OnSwapBuffers(swap_ack.GetCallback());
    if (!swap_ack.IsReady()) {
      connection->Sync();
      connection->DispatchAll();
    }
    ASSERT_TRUE(swap_ack.IsReady());
    EXPECT_EQ(expected_size, swap_ack.Get());
  };

  X11SoftwareBitmapPresenter presenter(
      *connection, static_cast<gfx::AcceleratedWidget>(window),
      /*enable_multibuffering=*/true);
  constexpr gfx::Size kSize(64, 64);
  presenter.Resize(kSize);

  SkCanvas* canvas0 = presenter.GetSkCanvas();
  ASSERT_TRUE(canvas0);
  canvas0->clear(SK_ColorRED);
  ASSERT_NO_FATAL_FAILURE(present_and_swap(presenter, gfx::Rect(kSize), kSize));

  SkCanvas* canvas1 = presenter.GetSkCanvas();
  ASSERT_TRUE(canvas1);
  ASSERT_NE(canvas0, canvas1);
  EXPECT_EQ(SK_ColorRED, ReadPixel(canvas1, 48, 32));
  SkPaint paint;
  paint.setColor(SK_ColorBLUE);
  canvas1->drawIRect(SkIRect::MakeXYWH(0, 0, 32, 64), paint);
  ASSERT_NO_FATAL_FAILURE(
      present_and_swap(presenter, gfx::Rect(0, 0, 32, 64), kSize));

  SkCanvas* recycled0 = presenter.GetSkCanvas();
  ASSERT_EQ(canvas0, recycled0);
  EXPECT_EQ(SK_ColorBLUE, ReadPixel(recycled0, 16, 32));
  EXPECT_EQ(SK_ColorRED, ReadPixel(recycled0, 48, 32));

  presenter.Resize(gfx::Size(60, 60));
  SkCanvas* resized = presenter.GetSkCanvas();
  ASSERT_TRUE(resized);
  EXPECT_EQ(ExpectedClearedColor(resized->imageInfo()),
            ReadPixel(resized, 16, 32));
}

}  // namespace ui

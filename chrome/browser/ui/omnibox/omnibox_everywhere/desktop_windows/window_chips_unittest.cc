// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_everywhere/desktop_windows/window_chips.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/mock_callback.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "base/unguessable_token.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/desktop_windows/desktop_window_service.h"
#include "content/public/browser/desktop_media_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace omnibox_everywhere {

namespace {

using ::base::test::ErrorIs;
using ::base::test::RunOnceCallback;
using ::base::test::ValueIs;
using ::testing::_;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::StrictMock;
using AddChipError = WindowChips::AddChipError;
using Chip = WindowChips::Chip;

constexpr WindowId kTestWindowId(42);

WindowInfo MakeWindow(uint64_t id,
                      std::optional<std::u16string> title,
                      bool is_chrome = false) {
  WindowInfo window;
  window.id = WindowId(id);
  window.title = std::move(title);
  window.is_chrome = is_chrome;
  return window;
}

content::DesktopMediaID MediaIdFor(WindowId id) {
  return content::DesktopMediaID(content::DesktopMediaID::TYPE_WINDOW,
                                 id.value());
}

class MockDesktopWindowService : public DesktopWindowService {
 public:
  MOCK_METHOD(void, GetSnapshot, (SnapshotCallback callback), (override));
  MOCK_METHOD(void,
              GetCurrentWindow,
              (WindowId id, CurrentWindowCallback callback),
              (override));
};

class WindowChipsTest : public testing::Test {
 protected:
  // Feeds `windows` as the next snapshot from `service_` and returns the
  // resulting chips.
  std::vector<Chip> GetChips(std::vector<WindowInfo> windows) {
    EXPECT_CALL(service_, GetSnapshot(_))
        .WillOnce([windows = std::move(windows)](
                      DesktopWindowService::SnapshotCallback callback) mutable {
          DesktopWindowSnapshot snapshot;
          snapshot.windows = std::move(windows);
          std::move(callback).Run(std::move(snapshot));
        });

    base::test::TestFuture<std::vector<Chip>> future;
    chips_.GetChips(future.GetCallback());
    return future.Take();
  }

  base::test::TaskEnvironment task_environment_;
  StrictMock<MockDesktopWindowService> service_;
  WindowChips chips_{service_};
};

// Only non-Chrome windows with a non-empty title become chips.
TEST_F(WindowChipsTest, SkipsChromeAndUntitledWindows) {
  std::vector<Chip> chips = GetChips({
      MakeWindow(1, u"Notes"),
      MakeWindow(2, u"Chrome", /*is_chrome=*/true),
      MakeWindow(3, std::nullopt),
      MakeWindow(4, u""),
      MakeWindow(5, u"Mail"),
  });

  ASSERT_THAT(chips, ElementsAre(Field(&Chip::title, u"Notes"),
                                 Field(&Chip::title, u"Mail")));
  EXPECT_EQ(chips_.GetWindowId(chips[0].id), WindowId(1));
  EXPECT_EQ(chips_.GetWindowId(chips[1].id), WindowId(5));
}

// Each refresh advances chip ids so a stale click can't map to a different
// window after the list changes.
TEST_F(WindowChipsTest, StaleChipIdsStopWorking) {
  std::vector<Chip> old_chips = GetChips({
      MakeWindow(1, u"Notes"),
      MakeWindow(2, u"Mail"),
  });
  std::vector<Chip> new_chips = GetChips({
      MakeWindow(2, u"Mail"),
      MakeWindow(1, u"Notes"),
  });
  ASSERT_EQ(old_chips.size(), 2u);
  ASSERT_EQ(new_chips.size(), 2u);

  for (const Chip& old_chip : old_chips) {
    EXPECT_FALSE(chips_.GetWindowId(old_chip.id));
    for (const Chip& new_chip : new_chips) {
      EXPECT_NE(old_chip.id, new_chip.id);
    }
  }
  EXPECT_EQ(chips_.GetWindowId(new_chips[0].id), WindowId(2));
  EXPECT_EQ(chips_.GetWindowId(new_chips[1].id), WindowId(1));
}

TEST_F(WindowChipsTest, UnknownChipId) {
  EXPECT_FALSE(chips_.GetWindowId(0));

  std::vector<Chip> chips = GetChips({MakeWindow(1, u"Notes")});
  ASSERT_EQ(chips.size(), 1u);
  EXPECT_FALSE(chips_.GetWindowId(chips[0].id + 1));
}

// Re-checks the window before capturing and forwards its media id and result.
TEST_F(WindowChipsTest, CapturesWindow) {
  const base::UnguessableToken token = base::UnguessableToken::Create();
  EXPECT_CALL(service_, GetCurrentWindow(kTestWindowId, _))
      .WillOnce(RunOnceCallback<1>(
          CurrentWindow{.media_id = MediaIdFor(kTestWindowId)}));

  StrictMock<base::MockCallback<WindowChips::CaptureCallback>> capture;
  EXPECT_CALL(capture, Run(MediaIdFor(kTestWindowId), _))
      .WillOnce(RunOnceCallback<1>(token));

  StrictMock<base::MockCallback<WindowChips::ResultCallback>> done;
  EXPECT_CALL(done, Run(ValueIs(token)));

  chips_.AddChipContext(kTestWindowId, capture.Get(), done.Get());
}

// Closed or hidden windows fail without invoking the capture callback and
// report the matching unavailable error.
TEST_F(WindowChipsTest, UnavailableWindowAttachesNothing) {
  static constexpr std::pair<WindowUnavailable, AddChipError> kCases[] = {
      {WindowUnavailable::kClosed, AddChipError::kWindowClosed},
      {WindowUnavailable::kNotVisible, AddChipError::kWindowNotVisible},
  };
  for (auto [reason, expected_error] : kCases) {
    SCOPED_TRACE(static_cast<int>(reason));
    EXPECT_CALL(service_, GetCurrentWindow(kTestWindowId, _))
        .WillOnce(RunOnceCallback<1>(base::unexpected(reason)));

    StrictMock<base::MockCallback<WindowChips::CaptureCallback>> capture;
    EXPECT_CALL(capture, Run).Times(0);

    StrictMock<base::MockCallback<WindowChips::ResultCallback>> done;
    EXPECT_CALL(done, Run(ErrorIs(expected_error)));

    chips_.AddChipContext(kTestWindowId, capture.Get(), done.Get());
  }
}

// A capture that finishes with no token reports `kCaptureFailed`.
TEST_F(WindowChipsTest, CaptureFailureReportsError) {
  EXPECT_CALL(service_, GetCurrentWindow(kTestWindowId, _))
      .WillOnce(RunOnceCallback<1>(
          CurrentWindow{.media_id = MediaIdFor(kTestWindowId)}));

  StrictMock<base::MockCallback<WindowChips::CaptureCallback>> capture;
  EXPECT_CALL(capture, Run(MediaIdFor(kTestWindowId), _))
      .WillOnce(RunOnceCallback<1>(std::nullopt));

  StrictMock<base::MockCallback<WindowChips::ResultCallback>> done;
  EXPECT_CALL(done, Run(ErrorIs(AddChipError::kCaptureFailed)));

  chips_.AddChipContext(kTestWindowId, capture.Get(), done.Get());
}

// A capture that already started still runs `done` even if `WindowChips` is
// destroyed before capture finishes (e.g. page reload).
TEST_F(WindowChipsTest, DestructionMidCaptureStillRunsDone) {
  EXPECT_CALL(service_, GetCurrentWindow(kTestWindowId, _))
      .WillOnce(RunOnceCallback<1>(
          CurrentWindow{.media_id = MediaIdFor(kTestWindowId)}));

  WindowChips::CaptureDoneCallback capture_done;
  StrictMock<base::MockCallback<WindowChips::CaptureCallback>> capture;
  EXPECT_CALL(capture, Run(MediaIdFor(kTestWindowId), _))
      .WillOnce([&](const content::DesktopMediaID&,
                    WindowChips::CaptureDoneCallback cb) {
        capture_done = std::move(cb);
      });

  const base::UnguessableToken token = base::UnguessableToken::Create();
  StrictMock<base::MockCallback<WindowChips::ResultCallback>> done;
  EXPECT_CALL(done, Run(ValueIs(token)));

  auto chips = std::make_unique<WindowChips>(service_);
  chips->AddChipContext(kTestWindowId, capture.Get(), done.Get());
  ASSERT_FALSE(capture_done.is_null());

  chips.reset();
  std::move(capture_done).Run(token);
}

// Dropping the capture callback (e.g. caller decided not to capture) does
// not invoke `done`.
TEST_F(WindowChipsTest, DroppedCaptureCallbackDoesNotRunDone) {
  EXPECT_CALL(service_, GetCurrentWindow(kTestWindowId, _))
      .WillOnce(RunOnceCallback<1>(
          CurrentWindow{.media_id = MediaIdFor(kTestWindowId)}));

  StrictMock<base::MockCallback<WindowChips::CaptureCallback>> capture;
  EXPECT_CALL(capture, Run(MediaIdFor(kTestWindowId), _))
      .WillOnce([](const content::DesktopMediaID&,
                   WindowChips::CaptureDoneCallback /*done*/) {});

  StrictMock<base::MockCallback<WindowChips::ResultCallback>> done;
  EXPECT_CALL(done, Run).Times(0);

  chips_.AddChipContext(kTestWindowId, capture.Get(), done.Get());
}

}  // namespace

}  // namespace omnibox_everywhere

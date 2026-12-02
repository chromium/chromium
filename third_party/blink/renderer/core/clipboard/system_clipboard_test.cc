// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/clipboard/system_clipboard.h"

#include <memory>

#include "base/synchronization/waitable_event.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/thread_restrictions.h"
#include "build/build_config.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/renderer/core/clipboard/data_object_item.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/platform_event_controller.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/scheduler/public/non_main_thread.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/web_test_support.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "ui/base/clipboard/clipboard_constants.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/size.h"

namespace blink {

namespace {

mojom::blink::ClipboardFilesPtr CreateFiles(int count) {
  Vector<mojom::blink::DataTransferFilePtr> vec;
  for (int i = 0; i < count; ++i) {
    vec.emplace_back(mojom::blink::DataTransferFile::New(
        base::FilePath(FILE_PATH_LITERAL("path")),
        base::FilePath(FILE_PATH_LITERAL("name")),
        mojo::PendingRemote<
            mojom::blink::FileSystemAccessDataTransferToken>()));
  }

  return mojom::blink::ClipboardFiles::New(std::move(vec), "file_system_id");
}

// Mock event controller to verify change notifications
class MockPlatformEventController
    : public GarbageCollected<MockPlatformEventController>,
      public PlatformEventController {
 public:
  explicit MockPlatformEventController(LocalDOMWindow& window)
      : PlatformEventController(window) {}

  MOCK_METHOD(void, DidUpdateData, (), (override));
  MOCK_METHOD(void, RegisterWithDispatcher, (), (override));
  MOCK_METHOD(void, UnregisterWithDispatcher, (), (override));
  MOCK_METHOD(bool, HasLastData, (), (override));

  void Trace(Visitor* visitor) const override {
    PlatformEventController::Trace(visitor);
  }
};

}  // namespace

class SystemClipboardTest : public testing::Test {
 public:
  SystemClipboardTest() {
    page_holder_ = std::make_unique<DummyPageHolder>(gfx::Size(1, 1));
    clipboard_provider_ =
        std::make_unique<PageTestBase::MockClipboardHostProvider>(
            page_holder_.get()->GetFrame().GetBrowserInterfaceBroker());
    controller_ = MakeGarbageCollected<MockPlatformEventController>(
        *page_holder_->GetFrame().DomWindow());
  }

 protected:
  MockClipboardHost* mock_clipboard_host() {
    return clipboard_provider_->clipboard_host();
  }
  mojom::blink::ClipboardHost* clipboard_host() {
    return clipboard_provider_->clipboard_host();
  }
  SystemClipboard& system_clipboard() {
    return *(page_holder_.get()->GetFrame().GetSystemClipboard());
  }
  void reset_remote_and_validate_buffer() {
    // Reset mojo remote to unbound.
    system_clipboard().clipboard_.reset();
    EXPECT_FALSE(system_clipboard().clipboard_.is_bound());
    // Check if the buffer is valid to make sure the read APIs return null
    // string because of unbound mojo remote and not because of invalid buffer.
    EXPECT_TRUE(
        system_clipboard().IsValidBufferType(system_clipboard().buffer_));
  }
#if BUILDFLAG(IS_OZONE) && !BUILDFLAG(IS_CHROMEOS)
  void SetSelectionBufferAvailable(bool available) {
    system_clipboard().is_selection_buffer_available_ = available;
  }
#endif

  void RunUntilIdle() { test::RunPendingTasks(); }

  MockPlatformEventController* controller() { return controller_.Get(); }

  LocalDOMWindow* dom_window() { return page_holder_->GetFrame().DomWindow(); }

  // Helper to register controller, process events, and return a cleanup guard
  class ScopedControllerRegistration {
   public:
    ScopedControllerRegistration(SystemClipboard* clipboard,
                                 MockPlatformEventController* controller,
                                 LocalDOMWindow* window)
        : clipboard_(clipboard), controller_(controller) {
      clipboard_->AddController(controller, window);
      test::RunPendingTasks();
    }

    ~ScopedControllerRegistration() {
      if (clipboard_ && controller_) {
        clipboard_->RemoveController(controller_);
        test::RunPendingTasks();
      }
    }

   private:
    WeakPersistent<SystemClipboard> clipboard_;
    WeakPersistent<MockPlatformEventController> controller_;
  };

  // Helper to trigger clipboard change notification and wait for processing
  void TriggerClipboardChangeAndWait() {
    mock_clipboard_host()->OnClipboardDataChangedForTesting();
    RunUntilIdle();
  }

 private:
  test::TaskEnvironment task_environment;
  Persistent<MockPlatformEventController> controller_;

  std::unique_ptr<DummyPageHolder> page_holder_;
  std::unique_ptr<PageTestBase::MockClipboardHostProvider> clipboard_provider_;
};

TEST_F(SystemClipboardTest, Text) {
  // Clipboard starts empty.
  EXPECT_EQ(system_clipboard().ReadPlainText(), "");

  // Setting text in the host is visible in system.
  clipboard_host()->WriteText("first");
  EXPECT_EQ(system_clipboard().ReadPlainText(), "first");

  // Inside a snapshot scope, the first read from the system clipboard
  // remembers the result, even if the underlying clipboard host changes.
  {
    ScopedSystemClipboardSnapshot snapshot(system_clipboard());

    clipboard_host()->WriteText("second");
    EXPECT_EQ(system_clipboard().ReadPlainText(), "second");

    clipboard_host()->WriteText("third");
    EXPECT_EQ(system_clipboard().ReadPlainText(), "second");
  }

  // Now that the snapshot is out of scope, reads from the system clipboard
  // reflect the state of the clipboard host.
  EXPECT_EQ(system_clipboard().ReadPlainText(), "third");
}

TEST_F(SystemClipboardTest, Html) {
  KURL url;
  unsigned fragment_start;
  unsigned fragment_end;

  // Clipboard starts empty.
  EXPECT_EQ(system_clipboard().ReadHTML(url, fragment_start, fragment_end), "");

  // Setting text in the host is visible in system.
  clipboard_host()->WriteHtml("first", KURL("http://first.com"));
  EXPECT_EQ(system_clipboard().ReadHTML(url, fragment_start, fragment_end),
            "first");
  EXPECT_EQ(url, KURL("http://first.com"));

  // Inside a snapshot scope, the first read from the system clipboard
  // remembers the result, even if the underlying clipboard host changes.
  {
    ScopedSystemClipboardSnapshot snapshot(system_clipboard());

    clipboard_host()->WriteHtml("second", KURL("http://second.com"));
    EXPECT_EQ(system_clipboard().ReadHTML(url, fragment_start, fragment_end),
              "second");
    EXPECT_EQ(url, KURL("http://second.com"));

    clipboard_host()->WriteHtml("third", KURL("http://third.com"));
    EXPECT_EQ(system_clipboard().ReadHTML(url, fragment_start, fragment_end),
              "second");
    EXPECT_EQ(url, KURL("http://second.com"));
  }

  // Now that the snapshot is out of scope, reads from the system clipboard
  // reflect the state of the clipboard host.
  EXPECT_EQ(system_clipboard().ReadHTML(url, fragment_start, fragment_end),
            "third");
  EXPECT_EQ(url, KURL("http://third.com"));
}

TEST_F(SystemClipboardTest, ReadHtml_SameFragmentArgs) {
  KURL url;
  unsigned fragment_start;
  unsigned fragment_end;
  const String kHtmlText = "first";

  // Setting text in the host is visible in system.
  clipboard_host()->WriteHtml(kHtmlText, KURL("http://first.com"));

  EXPECT_EQ(system_clipboard().ReadHTML(url, fragment_start, fragment_end),
            kHtmlText);
  EXPECT_EQ(fragment_start, 0u);
  EXPECT_EQ(fragment_end, kHtmlText.length());

  ScopedSystemClipboardSnapshot snapshot(system_clipboard());

  // Inside a snapshot scope, the first read from the system clipboard
  // remembers the result.  Specify the same variable for start and end
  // to make sure this does not mess up the values stored in the
  // snapshot.
  unsigned ignore;
  EXPECT_EQ(system_clipboard().ReadHTML(url, ignore, ignore), kHtmlText);

  // Now perform a ReadHTML() with different variable for start and end.
  // This will read from the snapshot and should return expected values.
  unsigned fragment_start2;
  unsigned fragment_end2;
  EXPECT_EQ(system_clipboard().ReadHTML(url, fragment_start2, fragment_end2),
            kHtmlText);
  EXPECT_EQ(fragment_start2, 0u);
  EXPECT_EQ(fragment_end2, kHtmlText.length());
}

TEST_F(SystemClipboardTest, Rtf) {
  // Clipboard starts empty.
  EXPECT_EQ(system_clipboard().ReadRTF(), "");

  // Setting text in the host is visible in system.
  mock_clipboard_host()->WriteRtfForTesting("first");
  EXPECT_EQ(system_clipboard().ReadRTF(), "first");

  // Inside a snapshot scope, the first read from the system clipboard
  // remembers the result, even if the underlying clipboard host changes.
  {
    ScopedSystemClipboardSnapshot snapshot(system_clipboard());

    mock_clipboard_host()->WriteRtfForTesting("second");
    EXPECT_EQ(system_clipboard().ReadRTF(), "second");

    mock_clipboard_host()->WriteRtfForTesting("third");
    EXPECT_EQ(system_clipboard().ReadRTF(), "second");
  }

  // Now that the snapshot is out of scope, reads from the system clipboard
  // reflect the state of the clipboard host.
  EXPECT_EQ(system_clipboard().ReadRTF(), "third");
}

TEST_F(SystemClipboardTest, Png) {
  auto buf = mojom::blink::ClipboardBuffer::kStandard;

  // Clipboard starts empty.
  mojo_base::BigBuffer png = system_clipboard().ReadPng(buf);
  EXPECT_EQ(png.size(), 0u);

  // Create test bitmaps to put into the clipboard.
  SkBitmap bitmap1;
  SkBitmap bitmap2;
  SkBitmap bitmap3;
  ASSERT_TRUE(bitmap1.tryAllocPixelsFlags(
      SkImageInfo::Make(4, 3, kN32_SkColorType, kOpaque_SkAlphaType), 0));
  ASSERT_TRUE(bitmap2.tryAllocPixelsFlags(
      SkImageInfo::Make(40, 30, kN32_SkColorType, kOpaque_SkAlphaType), 0));
  ASSERT_TRUE(bitmap3.tryAllocPixelsFlags(
      SkImageInfo::Make(400, 300, kN32_SkColorType, kOpaque_SkAlphaType), 0));

  // Setting image in the host is visible in system.
  clipboard_host()->WriteImage(bitmap1);
  clipboard_host()->CommitWrite();

  png = system_clipboard().ReadPng(buf);
  SkBitmap bitmap = gfx::PNGCodec::Decode(png);
  ASSERT_FALSE(bitmap.isNull());
  EXPECT_EQ(bitmap.width(), 4);
  EXPECT_EQ(bitmap.height(), 3);

  // Inside a snapshot scope, the first read from the system clipboard
  // remembers the result, even if the underlying clipboard host changes.
  {
    ScopedSystemClipboardSnapshot snapshot(system_clipboard());

    clipboard_host()->WriteImage(bitmap2);
    clipboard_host()->CommitWrite();
    png = system_clipboard().ReadPng(buf);
    bitmap = gfx::PNGCodec::Decode(png);
    ASSERT_FALSE(bitmap.isNull());
    EXPECT_EQ(bitmap.width(), 40);
    EXPECT_EQ(bitmap.height(), 30);

    clipboard_host()->WriteImage(bitmap3);
    clipboard_host()->CommitWrite();
    png = system_clipboard().ReadPng(buf);
    bitmap = gfx::PNGCodec::Decode(png);
    ASSERT_FALSE(bitmap.isNull());
    EXPECT_EQ(bitmap.width(), 40);
    EXPECT_EQ(bitmap.height(), 30);
  }

  // Now that the snapshot is out of scope, reads from the system clipboard
  // reflect the state of the clipboard host.
  png = system_clipboard().ReadPng(buf);
  bitmap = gfx::PNGCodec::Decode(png);
  ASSERT_FALSE(bitmap.isNull());
  EXPECT_EQ(bitmap.width(), 400);
  EXPECT_EQ(bitmap.height(), 300);
}

TEST_F(SystemClipboardTest, Files) {
  // Clipboard starts empty.
  auto files = system_clipboard().ReadFiles();
  EXPECT_EQ(files->files.size(), 0u);

  // Setting file in the host is visible in system.
  mock_clipboard_host()->WriteFilesForTesting(CreateFiles(1));
  EXPECT_EQ(system_clipboard().ReadFiles()->files.size(), 1u);

  // Inside a snapshot scope, the first read from the system clipboard
  // remembers the result, even if the underlying clipboard host changes.
  {
    ScopedSystemClipboardSnapshot snapshot(system_clipboard());

    mock_clipboard_host()->WriteFilesForTesting(CreateFiles(2));
    EXPECT_EQ(system_clipboard().ReadFiles()->files.size(), 2u);

    mock_clipboard_host()->WriteFilesForTesting(CreateFiles(3));
    EXPECT_EQ(system_clipboard().ReadFiles()->files.size(), 2u);
  }

  // Now that the snapshot is out of scope, reads from the system clipboard
  // reflect the state of the clipboard host.
  EXPECT_EQ(system_clipboard().ReadFiles()->files.size(), 3u);
}

TEST_F(SystemClipboardTest, CustomData) {
  // Clipboard starts empty.
  EXPECT_EQ(system_clipboard().ReadDataTransferCustomData("a"), "");

  // Setting text in the host is visible in system.
  clipboard_host()->WriteDataTransferCustomData({{"a", "first"}});
  EXPECT_EQ(system_clipboard().ReadDataTransferCustomData("a"), "first");

  // Inside a snapshot scope, the first read from the system clipboard
  // remembers the result, even if the underlying clipboard host changes.
  {
    ScopedSystemClipboardSnapshot snapshot(system_clipboard());

    clipboard_host()->WriteDataTransferCustomData({{"a", "second"}});
    EXPECT_EQ(system_clipboard().ReadDataTransferCustomData("a"), "second");

    clipboard_host()->WriteDataTransferCustomData(
        {{"a", "third"}, {"b", "fourth"}});
    EXPECT_EQ(system_clipboard().ReadDataTransferCustomData("a"), "second");
    EXPECT_EQ(system_clipboard().ReadDataTransferCustomData("b"), "fourth");
  }

  // Now that the snapshot is out of scope, reads from the system clipboard
  // reflect the state of the clipboard host.
  EXPECT_EQ(system_clipboard().ReadDataTransferCustomData("a"), "third");
}

TEST_F(SystemClipboardTest, SnapshotNesting) {
  // Clipboard starts empty.
  EXPECT_EQ(system_clipboard().ReadPlainText(), "");

  // Setting text in the host is visible in system.
  clipboard_host()->WriteText("first");
  EXPECT_EQ(system_clipboard().ReadPlainText(), "first");

  // Inside a snapshot scope, the first read from the system clipboard
  // remembers the result, even if the underlying clipboard host changes.
  {
    ScopedSystemClipboardSnapshot snapshot(system_clipboard());

    clipboard_host()->WriteText("second");
    EXPECT_EQ(system_clipboard().ReadPlainText(), "second");

    clipboard_host()->WriteText("third");
    EXPECT_EQ(system_clipboard().ReadPlainText(), "second");

    // Nest another snapshot.  Things should remain stable.
    {
      ScopedSystemClipboardSnapshot snapshot2(system_clipboard());

      clipboard_host()->WriteText("fourth");
      EXPECT_EQ(system_clipboard().ReadPlainText(), "second");
    }

    // When second snapshot closes, the original one should still be be in
    // effect.
    clipboard_host()->WriteText("fifth");
    EXPECT_EQ(system_clipboard().ReadPlainText(), "second");
  }

  // Now that the snapshot is out of scope, reads from the system clipboard
  // reflect the final state of the clipboard host.
  EXPECT_EQ(system_clipboard().ReadPlainText(), "fifth");
}

TEST_F(SystemClipboardTest, ReadTextWithUnboundClipboardHost) {
  // Clipboard starts empty.
  EXPECT_EQ(system_clipboard().ReadPlainText(), "");

  // Setting text in the host is visible in system clipboard.
  clipboard_host()->WriteText("first");
  EXPECT_EQ(system_clipboard().ReadPlainText(), "first");

  reset_remote_and_validate_buffer();

  // Now the Reads should return null string.
  EXPECT_EQ(system_clipboard().ReadPlainText(), String());
  // Writes will fail since the mojo remote is unbound.
  clipboard_host()->WriteText("second");
  EXPECT_EQ(system_clipboard().ReadPlainText(), String());
}

TEST_F(SystemClipboardTest, ReadHtmlWithUnboundClipboardHost) {
  KURL url;
  unsigned fragment_start;
  unsigned fragment_end;

  // Clipboard starts empty.
  EXPECT_EQ(system_clipboard().ReadHTML(url, fragment_start, fragment_end), "");

  // Setting text in the host is visible in system clipboard.
  clipboard_host()->WriteHtml("first", KURL("http://first.com"));
  EXPECT_EQ(system_clipboard().ReadHTML(url, fragment_start, fragment_end),
            "first");
  EXPECT_EQ(url, KURL("http://first.com"));

  reset_remote_and_validate_buffer();

  // Now the Reads should return null string.
  EXPECT_EQ(system_clipboard().ReadHTML(url, fragment_start, fragment_end),
            String());
  // Writes will fail since the mojo remote is unbound.
  clipboard_host()->WriteHtml("first", KURL("http://first.com"));
  EXPECT_EQ(system_clipboard().ReadHTML(url, fragment_start, fragment_end),
            String());
  EXPECT_EQ(url, KURL(String()));
}

TEST_F(SystemClipboardTest, ReadRtfWithUnboundClipboardHost) {
  // Clipboard starts empty.
  EXPECT_EQ(system_clipboard().ReadRTF(), "");

  // Setting text in the host is visible in system clipboard.
  mock_clipboard_host()->WriteRtfForTesting("first");
  EXPECT_EQ(system_clipboard().ReadRTF(), "first");

  reset_remote_and_validate_buffer();

  // Now the Reads should return null string.
  EXPECT_EQ(system_clipboard().ReadRTF(), String());
  // Writes will fail since the mojo remote is unbound.
  mock_clipboard_host()->WriteRtfForTesting("second");
  EXPECT_EQ(system_clipboard().ReadRTF(), String());
}

TEST_F(SystemClipboardTest, ReadPngWithUnboundClipboardHost) {
  auto buf = mojom::blink::ClipboardBuffer::kStandard;

  // Clipboard starts empty.
  mojo_base::BigBuffer png = system_clipboard().ReadPng(buf);
  EXPECT_EQ(png.size(), 0u);

  // Create test bitmaps to put into the clipboard.
  SkBitmap bitmapIn;
  ASSERT_TRUE(bitmapIn.tryAllocPixelsFlags(
      SkImageInfo::Make(4, 3, kN32_SkColorType, kOpaque_SkAlphaType), 0));

  // Setting image in the host is visible in system clipboard.
  clipboard_host()->WriteImage(bitmapIn);
  clipboard_host()->CommitWrite();

  png = system_clipboard().ReadPng(buf);
  SkBitmap bitmapOut = gfx::PNGCodec::Decode(png);
  ASSERT_FALSE(bitmapOut.isNull());
  EXPECT_EQ(bitmapOut.width(), 4);
  EXPECT_EQ(bitmapOut.height(), 3);

  reset_remote_and_validate_buffer();

  // Now the Reads should return zero sized png.
  png = system_clipboard().ReadPng(buf);
  EXPECT_EQ(png.size(), 0u);

  // Setting image in the host will fail since the mojo remote is unbound.
  clipboard_host()->WriteImage(bitmapIn);
  clipboard_host()->CommitWrite();
  png = system_clipboard().ReadPng(buf);
  EXPECT_EQ(png.size(), 0u);
}

TEST_F(SystemClipboardTest, ReadFilesWithUnboundClipboardHost) {
  // Clipboard starts empty.
  auto files = system_clipboard().ReadFiles();
  EXPECT_EQ(files->files.size(), 0u);

  // Setting file in the host is visible in system clipboard.
  mock_clipboard_host()->WriteFilesForTesting(CreateFiles(1));
  EXPECT_EQ(system_clipboard().ReadFiles()->files.size(), 1u);

  reset_remote_and_validate_buffer();

  // Now the Reads should return null pointer to files.
  EXPECT_TRUE(system_clipboard().ReadFiles().is_null());
  // Writes will fail since the mojo remote is unbound.
  mock_clipboard_host()->WriteFilesForTesting(CreateFiles(1));
  EXPECT_TRUE(system_clipboard().ReadFiles().is_null());
}

TEST_F(SystemClipboardTest, IsFormatAvailableWithUnboundClipboardHost) {
  // Clipboard starts empty.
  EXPECT_FALSE(system_clipboard().IsFormatAvailable(
      blink::mojom::ClipboardFormat::kPlaintext));

  // Setting text in the host is visible in system clipboard.
  clipboard_host()->WriteText("first");
  EXPECT_TRUE(system_clipboard().IsFormatAvailable(
      blink::mojom::ClipboardFormat::kPlaintext));

  reset_remote_and_validate_buffer();

  // Now the Reads should return false.
  EXPECT_FALSE(system_clipboard().IsFormatAvailable(
      blink::mojom::ClipboardFormat::kPlaintext));
  // Writes will fail since the mojo remote is unbound.
  clipboard_host()->WriteText("second");
  EXPECT_FALSE(system_clipboard().IsFormatAvailable(
      blink::mojom::ClipboardFormat::kPlaintext));
}

TEST_F(SystemClipboardTest, ReadAvailableTypesWithUnboundClipboardHost) {
  // Clipboard starts empty.
  EXPECT_EQ(system_clipboard().ReadAvailableTypes().size(), 0u);

  // Setting text in the host is visible in system clipboard.
  clipboard_host()->WriteText("first");
  EXPECT_EQ(system_clipboard().ReadAvailableTypes().size(), 1u);

  reset_remote_and_validate_buffer();

  // Now the Reads should return no available types.
  EXPECT_EQ(system_clipboard().ReadAvailableTypes().size(), 0u);
  // Writes will fail since the mojo remote is unbound.
  clipboard_host()->WriteText("second");
  EXPECT_EQ(system_clipboard().ReadAvailableTypes().size(), 0u);
}

TEST_F(SystemClipboardTest, SequenceNumberWithUnboundClipboardHost) {
  // Clipboard starts empty.
  auto sequence_number = system_clipboard().SequenceNumber();
  // Setting text in the host is visible in system clipboard.
  clipboard_host()->WriteText("first");
  clipboard_host()->CommitWrite();
  auto sequence_number_after_write = system_clipboard().SequenceNumber();
  EXPECT_NE(sequence_number, sequence_number_after_write);

  reset_remote_and_validate_buffer();

  // After clipboard reset, sequenceNumber will be random.
  auto sequence_number_after_reset = system_clipboard().SequenceNumber();
  EXPECT_NE(sequence_number_after_write, sequence_number_after_reset);
}

TEST_F(SystemClipboardTest, ClipboardChangeNotification) {
  auto* mock_controller = controller();

  // EXPECT: Controller should receive exactly one update notification
  EXPECT_CALL(*mock_controller, DidUpdateData()).Times(1);

  // WHEN: Controller is registered and clipboard data changes
  {
    ScopedControllerRegistration registration(&system_clipboard(),
                                              mock_controller, dom_window());
    TriggerClipboardChangeAndWait();
  }
  // Controller automatically unregistered when scope ends
}

TEST_F(SystemClipboardTest, ClipboardChangeNotification_MultipleRegistrations) {
  auto* mock_controller = controller();

  // EXPECT: Controller should receive notifications after each registration
  EXPECT_CALL(*mock_controller, DidUpdateData()).Times(2);

  // WHEN: First registration cycle
  {
    ScopedControllerRegistration registration(&system_clipboard(),
                                              mock_controller, dom_window());
    TriggerClipboardChangeAndWait();
  }

  // AND WHEN: Second registration cycle
  {
    ScopedControllerRegistration registration(&system_clipboard(),
                                              mock_controller, dom_window());
    TriggerClipboardChangeAndWait();
  }
}

TEST_F(SystemClipboardTest, ScopedSnapshotReadWriteBehavior) {
  // Clipboard starts empty.
  EXPECT_EQ(system_clipboard().ReadPlainText(), "");

  // Inside a snapshot scope, the first read from the system clipboard
  // remembers the result, even if the underlying clipboard host changes.
  {
    // Create a snapshot to cache clipboard reads.
    ScopedSystemClipboardSnapshot snapshot(system_clipboard());

    // Write "first" to the clipboard and read it.
    // This value should be cached in the snapshot.
    clipboard_host()->WriteText("first");
    EXPECT_EQ(system_clipboard().ReadPlainText(), "first");

    // Write "second" to the clipboard.
    // The snapshot should still return the cached value ("first").
    clipboard_host()->WriteText("second");
    EXPECT_EQ(system_clipboard().ReadPlainText(), "first");

    // Write "third" to the clipboard using the system clipboard directly.
    // This bypasses the snapshot and updates the clipboard state.
    system_clipboard().WritePlainText("third");
    // Ensure all pending tasks (e.g., clipboard writes) are processed before
    // the next read. This is necessary because clipboard operations involve
    // asynchronous tasks.
    RunUntilIdle();
    EXPECT_EQ(system_clipboard().ReadPlainText(), "third");

    // Modify the clipboard host to write "mocked".
    // The snapshot should still return the cached value ("third").
    clipboard_host()->WriteText("mocked");
    EXPECT_EQ(system_clipboard().ReadPlainText(), "third");
  }

  // Now that the snapshot is out of scope, reads from the system clipboard
  // reflect the state of the clipboard host.
  EXPECT_EQ(system_clipboard().ReadPlainText(), "mocked");
}

#if BUILDFLAG(IS_MAC)
TEST_F(SystemClipboardTest, GetPlatformPermissionStateCallback) {
  // Test callback is called with the permission state
  bool callback_called = false;
  mojom::blink::PlatformClipboardPermissionState received_state;

  mock_clipboard_host()->SetPlatformPermissionStateForTesting(
      mojom::blink::PlatformClipboardPermissionState::kAllow);
  system_clipboard().GetPlatformPermissionState(BindOnce(
      [](bool* called, mojom::blink::PlatformClipboardPermissionState* state,
         mojom::blink::PlatformClipboardPermissionState result) {
        *called = true;
        *state = result;
      },
      Unretained(&callback_called), Unretained(&received_state)));

  test::RunPendingTasks();

  EXPECT_TRUE(callback_called);
  EXPECT_EQ(received_state,
            mojom::blink::PlatformClipboardPermissionState::kAllow);
}
#endif  // BUILDFLAG(IS_MAC)

// Regression test for crbug.com/501920294
TEST_F(SystemClipboardTest, DataObjectItemGetAsFileSequenceNumberValidation) {
  // 1. Initial clipboard state: "image 1"
  SkBitmap bitmap1;
  ASSERT_TRUE(bitmap1.tryAllocPixelsFlags(
      SkImageInfo::Make(4, 3, kN32_SkColorType, kOpaque_SkAlphaType), 0));
  clipboard_host()->WriteImage(bitmap1);
  clipboard_host()->CommitWrite();

  auto sequence_number1 = system_clipboard().SequenceNumber();

  // 2. Create DataObjectItem from this clipboard state.
  DataObjectItem* item = DataObjectItem::CreateFromClipboard(
      &system_clipboard(), ui::kMimeTypePng, sequence_number1);

  // 3. Update clipboard state: "image 2".
  // This increments the sequence number on the clipboard host.
  SkBitmap bitmap2;
  ASSERT_TRUE(bitmap2.tryAllocPixelsFlags(
      SkImageInfo::Make(40, 30, kN32_SkColorType, kOpaque_SkAlphaType), 0));
  clipboard_host()->WriteImage(bitmap2);
  clipboard_host()->CommitWrite();

  auto sequence_number2 = system_clipboard().SequenceNumber();
  ASSERT_NE(sequence_number1, sequence_number2);

  // 4. Try to read from the OLD DataObjectItem.
  // This must return nullptr because the sequence number has changed,
  // preventing a TOCTOU vulnerability.
  File* file = item->GetAsFile();
  EXPECT_EQ(file, nullptr);
}

TEST_F(SystemClipboardTest, DataObjectItemGetAsStringSequenceNumberValidation) {
  // 1. Initial clipboard state: "text 1"
  clipboard_host()->WriteText("text 1");
  clipboard_host()->CommitWrite();

  auto sequence_number1 = system_clipboard().SequenceNumber();

  // 2. Create DataObjectItem from this clipboard state.
  DataObjectItem* item = DataObjectItem::CreateFromClipboard(
      &system_clipboard(), ui::kMimeTypePlainText, sequence_number1);

  // 3. Update clipboard state: "text 2".
  clipboard_host()->WriteText("text 2");
  clipboard_host()->CommitWrite();

  auto sequence_number2 = system_clipboard().SequenceNumber();
  ASSERT_NE(sequence_number1, sequence_number2);

  // 4. Try to read from the OLD DataObjectItem.
  // It should return an empty string because the sequence number has changed.
  String data = item->GetAsString();
  EXPECT_TRUE(data.empty());
}

TEST_F(SystemClipboardTest, SelectionMode) {
  EXPECT_FALSE(system_clipboard().IsSelectionMode());
  system_clipboard().SetSelectionMode(true);
#if BUILDFLAG(IS_OZONE) && !BUILDFLAG(IS_CHROMEOS)
  EXPECT_TRUE(system_clipboard().IsSelectionMode());
#else
  EXPECT_FALSE(system_clipboard().IsSelectionMode());
#endif
  system_clipboard().SetSelectionMode(false);
  EXPECT_FALSE(system_clipboard().IsSelectionMode());
}

#if BUILDFLAG(IS_OZONE) && !BUILDFLAG(IS_CHROMEOS)
TEST_F(SystemClipboardTest, CrossBufferSnapshotIsolation) {
  SetSelectionBufferAvailable(true);

  // Populate standard clipboard text.
  clipboard_host()->WriteText("standard_text");
  clipboard_host()->CommitWrite();

  // Enter snapshot scope.
  ScopedSystemClipboardSnapshot snapshot(system_clipboard());

  // 1. Read plain text from kStandard.
  // This should call MockClipboardHost::ReadText.
  int initial_calls = mock_clipboard_host()->ReadTextCallCountForTesting();
  EXPECT_EQ(system_clipboard().ReadPlainText(
                mojom::blink::ClipboardBuffer::kStandard),
            "standard_text");
  EXPECT_EQ(mock_clipboard_host()->ReadTextCallCountForTesting(),
            initial_calls + 1);

  // 2. Read plain text from kStandard again.
  // This must hit the cache and not call MockClipboardHost::ReadText.
  EXPECT_EQ(system_clipboard().ReadPlainText(
                mojom::blink::ClipboardBuffer::kStandard),
            "standard_text");
  EXPECT_EQ(mock_clipboard_host()->ReadTextCallCountForTesting(),
            initial_calls + 1);

  // 3. Read plain text from kSelection.
  // Because they are in different buffers, the cache must not hit across
  // buffers. This should call MockClipboardHost::ReadText.
  EXPECT_EQ(system_clipboard().ReadPlainText(
                mojom::blink::ClipboardBuffer::kSelection),
            "standard_text");
  EXPECT_EQ(mock_clipboard_host()->ReadTextCallCountForTesting(),
            initial_calls + 2);
}

TEST_F(SystemClipboardTest, DataObjectItemGetAsFileRespectsSelectionMode) {
  ScopedClipboardPasteImageRespectBufferForTest scoped_feature(true);
  dom_window()->GetFrame()->GetSettings()->SetSelectionClipboardBufferAvailable(
      true);

  // 1. Initial clipboard state: Write an image.
  SkBitmap bitmap;
  ASSERT_TRUE(bitmap.tryAllocPixelsFlags(
      SkImageInfo::Make(4, 3, kN32_SkColorType, kOpaque_SkAlphaType), 0));
  clipboard_host()->WriteImage(bitmap);
  clipboard_host()->CommitWrite();

  auto sequence_number = system_clipboard().SequenceNumber();

  // 2. Create DataObjectItem from this clipboard state.
  DataObjectItem* item = DataObjectItem::CreateFromClipboard(
      &system_clipboard(), ui::kMimeTypePng, sequence_number);

  // 3. Enable selection mode.
  system_clipboard().SetSelectionMode(true);

  // 4. Retrieve the file from the item.
  File* file = item->GetAsFile();
  EXPECT_NE(file, nullptr);

  // 5. Verify that the PNG read was made against the kSelection buffer.
  EXPECT_EQ(mock_clipboard_host()->LastReadPngBuffer(),
            mojom::blink::ClipboardBuffer::kSelection);

  // 6. Disable selection mode and retrieve the file again (forcing sequence
  // number to match for simplicity of the test, though in real life
  // SequenceNumber updates; but since we don't commit a new write, it stays
  // the same).
  system_clipboard().SetSelectionMode(false);
  file = item->GetAsFile();
  EXPECT_NE(file, nullptr);

  // 7. Verify that the PNG read was made against the kStandard buffer.
  EXPECT_EQ(mock_clipboard_host()->LastReadPngBuffer(),
            mojom::blink::ClipboardBuffer::kStandard);
}
#endif

TEST_F(SystemClipboardTest, CommitWriteFlushesPipeInWebTestMode) {
  // Run MockClipboardHost on a separate thread to match multi-process IPC
  // (where the receiver thread is not inside a same-thread SyncHandleWatcher).
  std::unique_ptr<NonMainThread> host_thread = NonMainThread::CreateThread(
      ThreadCreationParams(ThreadType::kTestThread)
          .SetThreadNameForTest("ClipboardHostThread"));
  scoped_refptr<base::SingleThreadTaskRunner> host_task_runner =
      host_thread->GetTaskRunner();

  std::unique_ptr<MockClipboardHost> cross_thread_host;
  {
    base::WaitableEvent host_created;
    PostCrossThreadTask(*host_task_runner, FROM_HERE,
                        CrossThreadBindOnce(
                            [](std::unique_ptr<MockClipboardHost>* out_host,
                               base::WaitableEvent* done) {
                              *out_host = std::make_unique<MockClipboardHost>();
                              done->Signal();
                            },
                            CrossThreadUnretained(&cross_thread_host),
                            CrossThreadUnretained(&host_created)));
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
    host_created.Wait();
  }

  auto bind_to_host_thread = blink::BindRepeating(
      [](scoped_refptr<base::SingleThreadTaskRunner> task_runner,
         MockClipboardHost* host, mojo::ScopedMessagePipeHandle handle) {
        PostCrossThreadTask(
            *task_runner, FROM_HERE,
            CrossThreadBindOnce(
                [](MockClipboardHost* host,
                   mojo::ScopedMessagePipeHandle handle) {
                  host->Bind(mojo::PendingReceiver<mojom::blink::ClipboardHost>(
                      std::move(handle)));
                },
                CrossThreadUnretained(host), std::move(handle)));
      },
      host_task_runner, blink::Unretained(cross_thread_host.get()));

  auto first_page = std::make_unique<DummyPageHolder>(gfx::Size(1, 1));
  auto second_page = std::make_unique<DummyPageHolder>(gfx::Size(1, 1));
  const BrowserInterfaceBrokerProxy& first_broker =
      first_page->GetFrame().GetBrowserInterfaceBroker();
  const BrowserInterfaceBrokerProxy& second_broker =
      second_page->GetFrame().GetBrowserInterfaceBroker();
  first_broker.SetBinderForTesting(mojom::blink::ClipboardHost::Name_, {});
  second_broker.SetBinderForTesting(mojom::blink::ClipboardHost::Name_, {});
  ASSERT_TRUE(first_broker.SetBinderForTesting(
      mojom::blink::ClipboardHost::Name_, bind_to_host_thread));
  second_broker.SetBinderForTesting(mojom::blink::ClipboardHost::Name_,
                                    bind_to_host_thread);

  SystemClipboard& first_clipboard =
      *(first_page->GetFrame().GetSystemClipboard());
  SystemClipboard& second_clipboard =
      *(second_page->GetFrame().GetSystemClipboard());
  std::ignore = first_clipboard.SequenceNumber();
  const absl::uint128 initial_sequence_number =
      second_clipboard.SequenceNumber();

  base::WaitableEvent unblock_host;
  {
    // Block the host thread to verify that outside web test mode, CommitWrite()
    // returns asynchronously without waiting on the pipe.
    PostCrossThreadTask(
        *host_task_runner, FROM_HERE,
        CrossThreadBindOnce(
            [](base::WaitableEvent* unblock) {
              base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
              unblock->Wait();
            },
            CrossThreadUnretained(&unblock_host)));

    ScopedWebTestMode web_test_mode(false);
    first_clipboard.WritePlainText("non-web-test text");
    first_clipboard.CommitWrite();
    unblock_host.Signal();
  }
  // Flush the first write by performing a sync read on first_clipboard.
  const absl::uint128 after_first_write = first_clipboard.SequenceNumber();
  EXPECT_NE(after_first_write, initial_sequence_number);

  // Delay the host thread slightly before processing the second write; in web
  // test mode, CommitWrite() must still block until the write is committed so
  // second_clipboard immediately sees the new text and sequence number.
  first_clipboard.WritePlainText("cross-frame text");
  first_clipboard.CommitWrite();

  EXPECT_NE(second_clipboard.SequenceNumber(), after_first_write);
  EXPECT_EQ(second_clipboard.ReadPlainText(), "cross-frame text");

  first_broker.SetBinderForTesting(mojom::blink::ClipboardHost::Name_, {});
  second_broker.SetBinderForTesting(mojom::blink::ClipboardHost::Name_, {});
  first_page.reset();
  second_page.reset();
  {
    base::WaitableEvent host_destroyed;
    PostCrossThreadTask(*host_task_runner, FROM_HERE,
                        CrossThreadBindOnce(
                            [](std::unique_ptr<MockClipboardHost>* host,
                               base::WaitableEvent* done) {
                              host->reset();
                              done->Signal();
                            },
                            CrossThreadUnretained(&cross_thread_host),
                            CrossThreadUnretained(&host_destroyed)));
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
    host_destroyed.Wait();
  }
}

}  // namespace blink

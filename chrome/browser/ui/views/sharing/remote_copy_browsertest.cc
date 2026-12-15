// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "chrome/browser/notifications/notification_display_service_tester.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sharing/shared_clipboard/remote_copy_message_handler.h"
#include "chrome/browser/sharing/sharing_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/sharing_message/sharing_constants.h"
#include "components/sharing_message/sharing_fcm_handler.h"
#include "components/sharing_message/sharing_service.h"
#include "content/public/test/browser_test.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_constants.h"
#include "ui/base/clipboard/clipboard_monitor.h"
#include "ui/base/clipboard/clipboard_observer.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"
#include "ui/base/clipboard/test/test_clipboard.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/message_center/public/cpp/notification.h"

#if BUILDFLAG(IS_CHROMEOS)
#include <array>

#include "ash/wm/window_pin_util.h"
#include "base/check.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_view_util.h"
#include "base/task/single_thread_task_runner.h"
#include "content/public/browser/storage_partition.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/aura/window.h"
#include "ui/base/base_window.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace {
const char kDeviceName[] = "test device name";
const char16_t kDeviceName16[] = u"test device name";
const char kText[] = "test text";

class ClipboardObserver : public ui::ClipboardObserver {
 public:
  explicit ClipboardObserver(base::RepeatingClosure callback)
      : callback_(callback) {}

  ClipboardObserver(const ClipboardObserver&) = delete;
  ClipboardObserver& operator=(const ClipboardObserver&) = delete;

  void OnClipboardDataChanged() override { callback_.Run(); }

 private:
  base::RepeatingClosure callback_;
};

#if BUILDFLAG(IS_CHROMEOS)
class ScopedFailOnClipboardWriteObserver : public ui::ClipboardObserver {
 public:
  ScopedFailOnClipboardWriteObserver() {
    observation_.Observe(ui::ClipboardMonitor::GetInstance());
  }
  ScopedFailOnClipboardWriteObserver(
      const ScopedFailOnClipboardWriteObserver&) = delete;
  ScopedFailOnClipboardWriteObserver& operator=(
      const ScopedFailOnClipboardWriteObserver&) = delete;
  ~ScopedFailOnClipboardWriteObserver() override = default;

  // ui::ClipboardObserver:
  void OnClipboardDataChanged() override {
    ADD_FAILURE() << "Unexpected clipboard write";
  }

 private:
  base::ScopedObservation<ui::ClipboardMonitor, ui::ClipboardObserver>
      observation_{this};
};

base::ScopedClosureRunner MakeUnpinOnExitRunner(aura::Window* window) {
  return base::ScopedClosureRunner(base::BindOnce(
      [](aura::Window* target) {
        if (ash::IsWindowPinned(target)) {
          ash::UnpinWindow(target);
        }
      },
      window));
}
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace

// Browser tests for the Remote Copy feature.
class RemoteCopyBrowserTest : public InProcessBrowserTest {
 public:
  RemoteCopyBrowserTest() {
    server_ = std::make_unique<net::EmbeddedTestServer>(
        net::EmbeddedTestServer::TYPE_HTTP);
    server_->ServeFilesFromSourceDirectory(GetChromeTestDataDir());
    EXPECT_TRUE(server_->Start());
  }

  ~RemoteCopyBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ui::TestClipboard::CreateForCurrentThread();
    notification_tester_ = std::make_unique<NotificationDisplayServiceTester>(
        browser()->GetProfile());
    sharing_service_ =
        SharingServiceFactory::GetForBrowserContext(browser()->GetProfile());
    remote_copy_handler_ = static_cast<RemoteCopyMessageHandler*>(
        sharing_service_->GetSharingHandlerForTesting(
            components_sharing_message::SharingMessage::kRemoteCopyMessage));
    ASSERT_TRUE(remote_copy_handler_);
    SetAllowedOrigin(server_->base_url());
  }

  void SetAllowedOrigin(const GURL& origin) {
    remote_copy_handler_->SetAllowedOriginForTesting(origin);
  }

#if BUILDFLAG(IS_CHROMEOS)
  bool HasPendingImageLoad() const {
    return remote_copy_handler_ && remote_copy_handler_->url_loader_ != nullptr;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  void TearDownOnMainThread() override {
    remote_copy_handler_ = nullptr;
    notification_tester_.reset();
    ui::Clipboard::DestroyClipboardForCurrentThread();
  }

  gcm::IncomingMessage CreateMessage(const std::string& device_name,
                                     std::optional<std::string> text,
                                     std::optional<GURL> image_url) {
    components_sharing_message::SharingMessage sharing_message;
    sharing_message.set_sender_guid(
        base::Uuid::GenerateRandomV4().AsLowercaseString());
    sharing_message.set_sender_device_name(device_name);
    if (text) {
      sharing_message.mutable_remote_copy_message()->set_text(text.value());
    } else if (image_url) {
      sharing_message.mutable_remote_copy_message()->set_image_url(
          image_url.value().possibly_invalid_spec());
    }

    gcm::IncomingMessage incoming_message;
    std::string serialized_sharing_message;
    sharing_message.SerializeToString(&serialized_sharing_message);
    incoming_message.raw_data = serialized_sharing_message;
    return incoming_message;
  }

  void SendTextMessage(const std::string& device_name,
                       const std::string& text) {
    sharing_service_->GetFCMHandlerForTesting()->OnMessage(
        kSharingFCMAppID,
        CreateMessage(device_name, text, /*image_url=*/std::nullopt));
  }

  void SendImageMessage(const std::string& device_name, const GURL& image_url) {
    base::RunLoop run_loop;
    ClipboardObserver observer(run_loop.QuitClosure());
    ui::ClipboardMonitor::GetInstance()->AddObserver(&observer);
    sharing_service_->GetFCMHandlerForTesting()->OnMessage(
        kSharingFCMAppID,
        CreateMessage(device_name, /*text*/ std::nullopt, image_url));
    run_loop.Run();
    ui::ClipboardMonitor::GetInstance()->RemoveObserver(&observer);
  }

  std::vector<std::u16string> GetAvailableClipboardTypes() {
    return ui::clipboard_test_util::ReadAvailableTypes(
        ui::Clipboard::GetForCurrentThread(), ui::ClipboardBuffer::kCopyPaste,
        /* data_dst = */ nullptr);
  }

  std::string ReadClipboardText() {
    return base::UTF16ToUTF8(ui::clipboard_test_util::ReadText(
        ui::Clipboard::GetForCurrentThread(), ui::ClipboardBuffer::kCopyPaste,
        /* data_dst = */ nullptr));
  }

  SkBitmap ReadClipboardImage() {
    std::vector<uint8_t> png_data = ui::clipboard_test_util::ReadPng(
        ui::Clipboard::GetForCurrentThread(), ui::ClipboardBuffer::kCopyPaste,
        /*data_dst=*/nullptr);
    SkBitmap bitmap = gfx::PNGCodec::Decode(png_data);
    CHECK(!bitmap.isNull());
    return bitmap;
  }

  message_center::Notification GetNotification() {
    auto notifications = notification_tester_->GetDisplayedNotificationsForType(
        NotificationHandler::Type::SHARING);
    EXPECT_EQ(notifications.size(), 1u);
    return notifications[0];
  }

#if BUILDFLAG(IS_CHROMEOS)
  void StartImageMessage(const std::string& device_name,
                         const GURL& image_url) {
    sharing_service_->GetFCMHandlerForTesting()->OnMessage(
        kSharingFCMAppID,
        CreateMessage(device_name, /*text=*/std::nullopt, image_url));
  }

  [[nodiscard]] bool DeliverTestPngAndShutdown(
      net::test_server::ControllableHttpResponse* response,
      net::EmbeddedTestServer* server) {
    SkBitmap bitmap;
    bitmap.allocN32Pixels(16, 16);
    bitmap.eraseColor(SK_ColorRED);
    std::optional<std::vector<uint8_t>> png = gfx::PNGCodec::EncodeBGRASkBitmap(
        bitmap, /*discard_transparency=*/false);
    CHECK(png.has_value());
    std::array<std::string, 1> headers = {"Content-Length: " +
                                          base::NumberToString(png->size())};
    response->Send(net::HTTP_OK, "image/png", base::as_string_view(*png),
                   /*cookies=*/{}, headers);
    response->Done();
    if (!server->ShutdownAndWaitUntilComplete()) {
      return false;
    }
    browser()
        ->GetProfile()
        ->GetDefaultStoragePartition()
        ->FlushNetworkInterfaceForTesting();
    FlushMainThreadTasks();
    return true;
  }

  void FlushMainThreadTasks() {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  size_t GetNotificationCount() const {
    return notification_tester_
        ->GetDisplayedNotificationsForType(NotificationHandler::Type::SHARING)
        .size();
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

 protected:
  base::HistogramTester histograms_;
  std::unique_ptr<NotificationDisplayServiceTester> notification_tester_;
  raw_ptr<SharingService, DanglingUntriaged> sharing_service_;
  raw_ptr<RemoteCopyMessageHandler> remote_copy_handler_ = nullptr;
  std::unique_ptr<net::EmbeddedTestServer> server_;
};

IN_PROC_BROWSER_TEST_F(RemoteCopyBrowserTest, Text) {
  // The clipboard is empty.
  ASSERT_TRUE(GetAvailableClipboardTypes().empty());

  // Send a message with text.
  SendTextMessage(kDeviceName, kText);

  // The text is in the clipboard and a notification is shown.
  std::vector<std::u16string> types = GetAvailableClipboardTypes();
  size_t expected_size = 1u;
  ASSERT_EQ(expected_size, types.size());
  ASSERT_EQ(ui::kMimeTypePlainText, base::UTF16ToASCII(types[0]));
  if (expected_size == 2u) {
    ASSERT_EQ(ui::kMimeTypeUtf8PlainText, base::UTF16ToASCII(types[1]));
  }
  ASSERT_EQ(kText, ReadClipboardText());
  message_center::Notification notification = GetNotification();
  ASSERT_EQ(l10n_util::GetStringFUTF16(
                IDS_SHARING_REMOTE_COPY_NOTIFICATION_TITLE_TEXT_CONTENT,
                kDeviceName16),
            notification.title());
  ASSERT_EQ(message_center::NOTIFICATION_TYPE_SIMPLE, notification.type());
}

IN_PROC_BROWSER_TEST_F(RemoteCopyBrowserTest, ImageUrl) {
  // The clipboard is empty.
  ASSERT_TRUE(GetAvailableClipboardTypes().empty());

  // Send a message with an image url.
  SendImageMessage(kDeviceName, server_->GetURL("/image_decoding/droids.jpg"));

  // The image is in the clipboard and a notification is shown.
  std::vector<std::u16string> types = GetAvailableClipboardTypes();
  ASSERT_EQ(1u, types.size());
  ASSERT_EQ(ui::kMimeTypePng, base::UTF16ToASCII(types[0]));
  SkBitmap bitmap = ReadClipboardImage();
  ASSERT_FALSE(bitmap.drawsNothing());
  ASSERT_EQ(2560, bitmap.width());
  ASSERT_EQ(1920, bitmap.height());
  message_center::Notification notification = GetNotification();
  ASSERT_EQ(l10n_util::GetStringFUTF16(
                IDS_SHARING_REMOTE_COPY_NOTIFICATION_TITLE_IMAGE_CONTENT,
                kDeviceName16),
            notification.title());
  ASSERT_EQ(message_center::NOTIFICATION_TYPE_SIMPLE, notification.type());
}

IN_PROC_BROWSER_TEST_F(RemoteCopyBrowserTest, TextThenImageUrl) {
  // The clipboard is empty.
  ASSERT_TRUE(GetAvailableClipboardTypes().empty());

  // Send a message with text.
  SendTextMessage(kDeviceName, kText);

  // The text is in the clipboard.
  std::vector<std::u16string> types = GetAvailableClipboardTypes();
  size_t expected_size = 1u;
  ASSERT_EQ(expected_size, types.size());
  ASSERT_EQ(ui::kMimeTypePlainText, base::UTF16ToASCII(types[0]));
  if (expected_size == 2u) {
    ASSERT_EQ(ui::kMimeTypeUtf8PlainText, base::UTF16ToASCII(types[1]));
  }
  ASSERT_EQ(kText, ReadClipboardText());

  // Send a message with an image url.
  SendImageMessage(kDeviceName, server_->GetURL("/image_decoding/droids.jpg"));

  // The image is in the clipboard and the text has been cleared.
  types = GetAvailableClipboardTypes();
  ASSERT_EQ(1u, types.size());
  ASSERT_EQ(ui::kMimeTypePng, base::UTF16ToASCII(types[0]));
  ASSERT_EQ(std::string(), ReadClipboardText());
}

#if BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(RemoteCopyBrowserTest,
                       CancelsInFlightImageLoadInLockedFullscreen) {
  ASSERT_TRUE(GetAvailableClipboardTypes().empty());

  aura::Window* window = browser()->GetWindow()->GetNativeWindow();
  ASSERT_TRUE(window);
  base::ScopedClosureRunner unpin_on_exit = MakeUnpinOnExitRunner(window);

  // Start an image fetch while unpinned, enter locked fullscreen, and unpin
  // with zero intervening OnMessage calls before delivering the delayed
  // response. This proves entering pinned mode eagerly cancelled the in-flight
  // URLLoader rather than a later OnMessage() or completion guard masking it.
  net::EmbeddedTestServer slow_server(net::EmbeddedTestServer::TYPE_HTTP);
  net::test_server::ControllableHttpResponse slow_response(&slow_server,
                                                           "/pending.png");
  ASSERT_TRUE(slow_server.Start());
  SetAllowedOrigin(slow_server.base_url());

  StartImageMessage(kDeviceName, slow_server.GetURL("/pending.png"));
  slow_response.WaitForRequest();
  EXPECT_TRUE(HasPendingImageLoad());

  ash::PinWindow(window, /*trusted=*/true);
  ASSERT_TRUE(ash::IsWindowPinned(window));
  EXPECT_FALSE(HasPendingImageLoad());

  ash::UnpinWindow(window);
  ASSERT_FALSE(ash::IsWindowPinned(window));
  unpin_on_exit.RunAndReset();

  ScopedFailOnClipboardWriteObserver fail_on_write_observer;
  ASSERT_TRUE(DeliverTestPngAndShutdown(&slow_response, &slow_server));

  EXPECT_TRUE(GetAvailableClipboardTypes().empty());
  EXPECT_EQ(GetNotificationCount(), 0u);
}

IN_PROC_BROWSER_TEST_F(RemoteCopyBrowserTest,
                       BlocksMessagesInLockedFullscreenAndRecoversAfterUnpin) {
  ASSERT_TRUE(GetAvailableClipboardTypes().empty());

  aura::Window* window = browser()->GetWindow()->GetNativeWindow();
  ASSERT_TRUE(window);
  base::ScopedClosureRunner unpin_on_exit = MakeUnpinOnExitRunner(window);

  // Suppress mid-lock text and image messages while trusted-pinned.
  {
    net::EmbeddedTestServer mid_lock_server(net::EmbeddedTestServer::TYPE_HTTP);
    net::test_server::ControllableHttpResponse mid_lock_response(
        &mid_lock_server, "/mid_lock.png");
    ASSERT_TRUE(mid_lock_server.Start());
    SetAllowedOrigin(mid_lock_server.base_url());

    ash::PinWindow(window, /*trusted=*/true);
    ASSERT_TRUE(ash::IsWindowPinned(window));

    {
      ScopedFailOnClipboardWriteObserver fail_on_write_observer;

      SendTextMessage(kDeviceName, kText);
      EXPECT_TRUE(GetAvailableClipboardTypes().empty());
      EXPECT_EQ(GetNotificationCount(), 0u);

      StartImageMessage(kDeviceName, mid_lock_server.GetURL("/mid_lock.png"));
      EXPECT_FALSE(HasPendingImageLoad());
      browser()
          ->GetProfile()
          ->GetDefaultStoragePartition()
          ->FlushNetworkInterfaceForTesting();
      ASSERT_TRUE(mid_lock_server.ShutdownAndWaitUntilComplete());
      FlushMainThreadTasks();

      EXPECT_FALSE(mid_lock_response.has_received_request());
      EXPECT_TRUE(GetAvailableClipboardTypes().empty());
      EXPECT_EQ(GetNotificationCount(), 0u);
    }

    ash::UnpinWindow(window);
    ASSERT_FALSE(ash::IsWindowPinned(window));
  }

  // Normal text and image delivery resume after exiting locked fullscreen.
  unpin_on_exit.RunAndReset();
  SendTextMessage(kDeviceName, kText);
  EXPECT_EQ(kText, ReadClipboardText());
  EXPECT_EQ(GetNotificationCount(), 1u);

  SetAllowedOrigin(server_->base_url());
  SendImageMessage(kDeviceName, server_->GetURL("/image_decoding/droids.jpg"));
  SkBitmap post_unpin_bitmap = ReadClipboardImage();
  ASSERT_FALSE(post_unpin_bitmap.drawsNothing());
  EXPECT_EQ(2560, post_unpin_bitmap.width());
  EXPECT_EQ(1920, post_unpin_bitmap.height());
  EXPECT_EQ(GetNotificationCount(), 2u);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

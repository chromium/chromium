// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/sharing/shared_clipboard/remote_copy_message_handler.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/strings/string_view_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "chrome/browser/notifications/notification_display_service_tester.h"
#include "chrome/browser/sharing/shared_clipboard/shared_clipboard_test_base.h"
#include "chrome/browser/sharing/sharing_service_factory.h"
#include "chrome/grit/generated_resources.h"
#include "components/sharing_message/mock_sharing_service.h"
#include "components/sharing_message/proto/remote_copy_message.pb.h"
#include "components/sharing_message/proto/sharing_message.pb.h"
#include "content/public/test/url_loader_interceptor.h"
#include "services/data_decoder/public/cpp/test_support/in_process_data_decoder.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/clipboard/clipboard_monitor.h"
#include "ui/base/clipboard/clipboard_observer.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/gfx/skia_util.h"
#include "ui/message_center/public/cpp/notification.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/shell.h"
#include "ash/wm/screen_pinning_controller.h"
#include "ash/wm/window_pin_util.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/test/base/chrome_ash_test_base.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/browser/storage_partition.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "services/data_decoder/public/mojom/image_decoder.mojom.h"
#include "ui/aura/window.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"
#include "ui/gfx/geometry/size.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace {

const char kText[] = "clipboard text";
const char kEmptyDeviceName[] = "";
const char kDeviceNameInMessage[] = "DeviceNameInMessage";
const char16_t kDeviceNameInMessage16[] = u"DeviceNameInMessage";
const char kTestImageUrl[] = "https://foo.com/image.png";

std::string SkBitmapToPNGString(const SkBitmap& bitmap) {
  std::optional<std::vector<uint8_t>> png_data =
      gfx::PNGCodec::EncodeBGRASkBitmap(bitmap,
                                        /*discard_transparency=*/false);
  return std::string(base::as_string_view(png_data.value()));
}

components_sharing_message::SharingMessage CreateRemoteCopyTextMessage(
    const std::string& guid,
    const std::string& device_name,
    const std::string& text) {
  components_sharing_message::SharingMessage message;
  message.set_sender_guid(guid);
  message.set_sender_device_name(device_name);
  message.mutable_remote_copy_message()->set_text(text);
  return message;
}

components_sharing_message::SharingMessage CreateRemoteCopyImageMessage(
    const std::string& image_url) {
  components_sharing_message::SharingMessage message;
  message.set_sender_guid(base::Uuid::GenerateRandomV4().AsLowercaseString());
  message.set_sender_device_name(kDeviceNameInMessage);
  message.mutable_remote_copy_message()->set_image_url(image_url);
  return message;
}

// Intercepts network requests for Remote Copy image URLs, optionally holding
// responses until the test explicitly releases them.
class TestImageServer {
 public:
  TestImageServer()
      : url_loader_interceptor_(
            base::BindRepeating(&TestImageServer::HandleRequest,
                                base::Unretained(this))) {}
  TestImageServer(const TestImageServer&) = delete;
  TestImageServer& operator=(const TestImageServer&) = delete;
  ~TestImageServer() = default;

  void SetImage(const std::string& image_url, const SkBitmap& bitmap) {
    image_url_ = image_url;
    image_ = bitmap;
  }

  void set_hold_response(bool hold_response) { hold_response_ = hold_response; }
  int request_count() const { return request_count_; }

  void WaitForRequest() {
    if (pending_request_.has_value()) {
      return;
    }
    base::RunLoop run_loop;
    on_request_intercepted_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void WaitForClientDisconnect() {
    if (client_disconnected_) {
      return;
    }
    CHECK(pending_request_.has_value());
    if (!pending_request_->params.client.is_connected()) {
      client_disconnected_ = true;
      return;
    }
    base::RunLoop run_loop;
    on_client_disconnected_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void ReleaseResponse() {
    CHECK(pending_request_.has_value());
    PendingRequest request = std::move(*pending_request_);
    pending_request_.reset();
    request.params.client.set_disconnect_handler(base::DoNothing());
    content::URLLoaderInterceptor::WriteResponse(
        std::string(), std::move(request.body), request.params.client.get());
    request.params.client.FlushForTesting();
  }

  void ResetPendingResponse() {
    pending_request_.reset();
    client_disconnected_ = false;
    on_client_disconnected_.Reset();
  }

 private:
  struct PendingRequest {
    content::URLLoaderInterceptor::RequestParams params;
    std::string body;
  };

  void OnClientDisconnected() {
    client_disconnected_ = true;
    if (on_client_disconnected_) {
      std::move(on_client_disconnected_).Run();
    }
  }

  bool HandleRequest(content::URLLoaderInterceptor::RequestParams* params) {
    if (!image_ || params->url_request.url != GURL(image_url_)) {
      return false;
    }

    ++request_count_;
    std::string response_body = SkBitmapToPNGString(*image_);
    if (hold_response_) {
      client_disconnected_ = false;
      pending_request_.emplace(std::move(*params), std::move(response_body));
      pending_request_->params.client.set_disconnect_handler(base::BindOnce(
          &TestImageServer::OnClientDisconnected, base::Unretained(this)));
      if (on_request_intercepted_) {
        std::move(on_request_intercepted_).Run();
      }
      return true;
    }

    content::URLLoaderInterceptor::WriteResponse(
        std::string(), std::move(response_body), params->client.get());
    return true;
  }

  std::string image_url_;
  std::optional<SkBitmap> image_;
  bool hold_response_ = false;
  int request_count_ = 0;
  std::optional<PendingRequest> pending_request_;
  bool client_disconnected_ = false;
  base::OnceClosure on_request_intercepted_;
  base::OnceClosure on_client_disconnected_;
  // Declared last so interception is unregistered before other members are
  // destroyed and starts only after they are initialized.
  content::URLLoaderInterceptor url_loader_interceptor_;
};

class ClipboardObserver : public ui::ClipboardObserver {
 public:
  explicit ClipboardObserver(base::RepeatingClosure callback)
      : callback_(callback) {}
  ClipboardObserver(const ClipboardObserver&) = delete;
  ClipboardObserver& operator=(const ClipboardObserver&) = delete;
  ~ClipboardObserver() override = default;

  // ui::ClipboardObserver:
  void OnClipboardDataChanged() override { callback_.Run(); }

 private:
  base::RepeatingClosure callback_;
};

}  // namespace

class RemoteCopyMessageHandlerTest : public SharedClipboardTestBase {
 public:
  RemoteCopyMessageHandlerTest() = default;
  ~RemoteCopyMessageHandlerTest() override = default;

  void SetUp() override {
    SharedClipboardTestBase::SetUp();
    SharingServiceFactory::GetInstance()->SetTestingFactory(
        &profile_, base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
          return std::make_unique<testing::NiceMock<MockSharingService>>();
        }));
    message_handler_ = std::make_unique<RemoteCopyMessageHandler>(&profile_);
  }

  void TearDown() override {
    message_handler_.reset();
    image_server_.ResetPendingResponse();
    SharedClipboardTestBase::TearDown();
  }

 protected:
  components_sharing_message::SharingMessage CreateMessageWithText(
      const std::string& guid,
      const std::string& device_name,
      const std::string& text) {
    return CreateRemoteCopyTextMessage(guid, device_name, text);
  }

  components_sharing_message::SharingMessage CreateMessageWithImage(
      const std::string& image_url) {
    image_ = gfx::test::CreateBitmap(10, 20, SK_ColorRED);
    image_server_.SetImage(image_url, *image_);
    return CreateRemoteCopyImageMessage(image_url);
  }

  void SetAllowedOrigin(const std::string& origin) {
    message_handler_->SetAllowedOriginForTesting(GURL(origin));
  }

  std::unique_ptr<RemoteCopyMessageHandler> message_handler_;
  base::HistogramTester histograms_;
  TestImageServer image_server_;
  data_decoder::test::InProcessDataDecoder in_process_data_decoder_;
  std::optional<SkBitmap> image_;
};

TEST_F(RemoteCopyMessageHandlerTest, NotificationWithoutDeviceName) {
  message_handler_->OnMessage(
      CreateMessageWithText(base::Uuid::GenerateRandomV4().AsLowercaseString(),
                            kEmptyDeviceName, kText),
      base::DoNothing());
  EXPECT_EQ(GetClipboardText(), kText);
  EXPECT_EQ(
      l10n_util::GetStringUTF16(
          IDS_SHARING_REMOTE_COPY_NOTIFICATION_TITLE_TEXT_CONTENT_UNKNOWN_DEVICE),
      GetNotification().title());
}

TEST_F(RemoteCopyMessageHandlerTest, NotificationWithDeviceName) {
  message_handler_->OnMessage(
      CreateMessageWithText(base::Uuid::GenerateRandomV4().AsLowercaseString(),
                            kDeviceNameInMessage, kText),
      base::DoNothing());
  EXPECT_EQ(GetClipboardText(), kText);
  EXPECT_EQ(l10n_util::GetStringFUTF16(
                IDS_SHARING_REMOTE_COPY_NOTIFICATION_TITLE_TEXT_CONTENT,
                kDeviceNameInMessage16),
            GetNotification().title());
}

TEST_F(RemoteCopyMessageHandlerTest, IsImageSourceAllowed) {
  std::string image_url = "https://foo.com/image.png";
  std::string image_url_with_subdomain = "https://www.foo.com/image.png";

  SetAllowedOrigin("https://foo.com");
  EXPECT_TRUE(message_handler_->IsImageSourceAllowed(GURL(image_url)));
  EXPECT_TRUE(
      message_handler_->IsImageSourceAllowed(GURL(image_url_with_subdomain)));

  SetAllowedOrigin("https://bar.com");
  EXPECT_FALSE(message_handler_->IsImageSourceAllowed(GURL(image_url)));

  SetAllowedOrigin("https://foo.com:80");  // not default port
  EXPECT_FALSE(message_handler_->IsImageSourceAllowed(GURL(image_url)));

  SetAllowedOrigin("https://foo.com:443");  // default port
  EXPECT_TRUE(message_handler_->IsImageSourceAllowed(GURL(image_url)));
}

TEST_F(RemoteCopyMessageHandlerTest, HandleImage) {
  SetAllowedOrigin(kTestImageUrl);
  base::RunLoop run_loop;
  ClipboardObserver observer(run_loop.QuitClosure());
  ui::ClipboardMonitor::GetInstance()->AddObserver(&observer);

  message_handler_->OnMessage(CreateMessageWithImage(kTestImageUrl),
                              base::DoNothing());

  // Let tasks run until the image is decoded, written to the clipboard and the
  // simple notification is shown.
  run_loop.Run();
  ui::ClipboardMonitor::GetInstance()->RemoveObserver(&observer);

  // Expect the image to be in the clipboard now.
  SkBitmap image = GetClipboardImage();
  EXPECT_TRUE(gfx::BitmapsAreEqual(*image_, image));

  // Expect a simple notification.
  auto notification = GetNotification();
  EXPECT_TRUE(notification.image().IsEmpty());
}

#if BUILDFLAG(IS_CHROMEOS)
namespace {

constexpr char kLocalText[] = "local clipboard text";

void WriteLocalClipboardText(const std::string& text) {
  ui::ScopedClipboardWriter(ui::ClipboardBuffer::kCopyPaste)
      .WriteText(base::UTF8ToUTF16(text));
}

std::vector<std::u16string> GetAvailableClipboardTypes() {
  return ui::clipboard_test_util::ReadAvailableTypes(
      ui::Clipboard::GetForCurrentThread(), ui::ClipboardBuffer::kCopyPaste,
      /*data_dst=*/nullptr);
}

std::string ReadClipboardText() {
  return base::UTF16ToUTF8(ui::clipboard_test_util::ReadText(
      ui::Clipboard::GetForCurrentThread(), ui::ClipboardBuffer::kCopyPaste,
      /*data_dst=*/nullptr));
}

SkBitmap ReadClipboardImage() {
  std::vector<uint8_t> png_data = ui::clipboard_test_util::ReadPng(
      ui::Clipboard::GetForCurrentThread(), ui::ClipboardBuffer::kCopyPaste,
      /*data_dst=*/nullptr);
  SkBitmap bitmap = gfx::PNGCodec::Decode(png_data);
  CHECK(!bitmap.isNull());
  return bitmap;
}

size_t GetDisplayedNotificationCount(
    NotificationDisplayServiceTester* notification_tester) {
  return notification_tester
      ->GetDisplayedNotificationsForType(NotificationHandler::Type::SHARING)
      .size();
}

void FlushCurrentSequence() {
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

void FlushNetworkInterface(Profile* profile) {
  content::StoragePartition* storage_partition =
      profile->GetDefaultStoragePartition();
  storage_partition->GetNetworkContext();
  storage_partition->FlushNetworkInterfaceForTesting();
}

class ControllableInProcessDataDecoder
    : public data_decoder::test::InProcessDataDecoder {
 public:
  ControllableInProcessDataDecoder() = default;
  ControllableInProcessDataDecoder(const ControllableInProcessDataDecoder&) =
      delete;
  ControllableInProcessDataDecoder& operator=(
      const ControllableInProcessDataDecoder&) = delete;
  ~ControllableInProcessDataDecoder() override {
    if (pending_decode_callback_) {
      std::move(pending_decode_callback_).Run(SkBitmap());
    }
  }

  void set_hold_decode(bool hold_decode) { hold_decode_ = hold_decode; }

  void WaitForDecodeRequest() {
    if (pending_decode_callback_) {
      return;
    }
    base::RunLoop run_loop;
    on_decode_requested_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void CompletePendingDecode(const SkBitmap& bitmap) {
    CHECK(pending_decode_callback_);
    std::move(pending_decode_callback_).Run(bitmap);
  }

 private:
  class CustomImageDecoder final : public data_decoder::mojom::ImageDecoder {
   public:
    explicit CustomImageDecoder(
        base::WeakPtr<ControllableInProcessDataDecoder> owner)
        : owner_(std::move(owner)) {}
    CustomImageDecoder(const CustomImageDecoder&) = delete;
    CustomImageDecoder& operator=(const CustomImageDecoder&) = delete;
    ~CustomImageDecoder() override = default;

    // data_decoder::mojom::ImageDecoder:
    void DecodeImage(mojo_base::BigBuffer encoded_data,
                     data_decoder::mojom::ImageCodec codec,
                     bool shrink_to_fit,
                     int64_t max_size_in_bytes,
                     const gfx::Size& desired_image_frame_size,
                     DecodeImageCallback callback) override {
      if (owner_) {
        owner_->OnDecodeRequested(std::move(callback));
      } else {
        std::move(callback).Run(SkBitmap());
      }
    }

    void DecodeAnimation(mojo_base::BigBuffer encoded_data,
                         bool shrink_to_fit,
                         int64_t max_size_in_bytes,
                         DecodeAnimationCallback callback) override {
      NOTREACHED();
    }

   private:
    base::WeakPtr<ControllableInProcessDataDecoder> owner_;
  };

  // data_decoder::test::InProcessDataDecoder:
  std::unique_ptr<data_decoder::mojom::ImageDecoder> CreateCustomImageDecoder()
      override {
    if (!hold_decode_) {
      return nullptr;
    }
    return std::make_unique<CustomImageDecoder>(weak_ptr_factory_.GetWeakPtr());
  }

  void OnDecodeRequested(
      data_decoder::mojom::ImageDecoder::DecodeImageCallback callback) {
    pending_decode_callback_ = std::move(callback);
    if (on_decode_requested_) {
      std::move(on_decode_requested_).Run();
    }
  }

  bool hold_decode_ = false;
  data_decoder::mojom::ImageDecoder::DecodeImageCallback
      pending_decode_callback_;
  base::OnceClosure on_decode_requested_;
  base::WeakPtrFactory<ControllableInProcessDataDecoder> weak_ptr_factory_{
      this};
};

}  // namespace

class RemoteCopyMessageHandlerChromeOSTest : public ChromeAshTestBase {
 public:
  RemoteCopyMessageHandlerChromeOSTest() = default;
  RemoteCopyMessageHandlerChromeOSTest(
      const RemoteCopyMessageHandlerChromeOSTest&) = delete;
  RemoteCopyMessageHandlerChromeOSTest& operator=(
      const RemoteCopyMessageHandlerChromeOSTest&) = delete;
  ~RemoteCopyMessageHandlerChromeOSTest() override = default;

  void SetUp() override {
    ChromeAshTestBase::SetUp();
    ui::Clipboard::GetForCurrentThread()->Clear(
        ui::ClipboardBuffer::kCopyPaste);
    profile_ = std::make_unique<TestingProfile>();
    notification_tester_ =
        std::make_unique<NotificationDisplayServiceTester>(profile_.get());
    image_server_ = std::make_unique<TestImageServer>();
    message_handler_ =
        std::make_unique<RemoteCopyMessageHandler>(profile_.get());
  }

  void TearDown() override {
    if (!destroy_shell_before_handler_) {
      message_handler_.reset();
    }
    image_server_->ResetPendingResponse();
    image_server_.reset();
    notification_tester_.reset();
    profile_.reset();
    ui::Clipboard::GetForCurrentThread()->Clear(
        ui::ClipboardBuffer::kCopyPaste);
    ChromeAshTestBase::TearDown();
    if (destroy_shell_before_handler_) {
      EXPECT_FALSE(ash::Shell::HasInstance());
      base::test::TestFuture<
          std::unique_ptr<components_sharing_message::ResponseMessage>>
          done_future;
      message_handler_->OnMessage(
          CreateRemoteCopyTextMessage(
              base::Uuid::GenerateRandomV4().AsLowercaseString(),
              kDeviceNameInMessage, /*text=*/""),
          done_future.GetCallback());
      EXPECT_TRUE(done_future.IsReady());
      EXPECT_EQ(done_future.Take(), nullptr);
      message_handler_.reset();
    }
  }

 protected:
  components_sharing_message::SharingMessage CreateMessageWithImage(
      const std::string& image_url) {
    image_ = gfx::test::CreateBitmap(10, 20, SK_ColorRED);
    image_server_->SetImage(image_url, *image_);
    return CreateRemoteCopyImageMessage(image_url);
  }

  void SetAllowedOrigin(const std::string& origin) {
    message_handler_->SetAllowedOriginForTesting(GURL(origin));
  }

  void ResetMessageHandler(Profile* profile) {
    message_handler_ = std::make_unique<RemoteCopyMessageHandler>(profile);
  }

  void set_destroy_shell_before_handler(bool value) {
    destroy_shell_before_handler_ = value;
  }

  TestingProfile* profile() { return profile_.get(); }
  NotificationDisplayServiceTester* notification_tester() {
    return notification_tester_.get();
  }
  TestImageServer* image_server() { return image_server_.get(); }
  ControllableInProcessDataDecoder& data_decoder() {
    return in_process_data_decoder_;
  }
  RemoteCopyMessageHandler* message_handler() { return message_handler_.get(); }
  const SkBitmap& image() const { return image_.value(); }

 private:
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<NotificationDisplayServiceTester> notification_tester_;
  std::unique_ptr<TestImageServer> image_server_;
  ControllableInProcessDataDecoder in_process_data_decoder_;
  std::unique_ptr<RemoteCopyMessageHandler> message_handler_;
  std::optional<SkBitmap> image_;
  bool destroy_shell_before_handler_ = false;
};

class RemoteCopyMessageHandlerChromeOSKillSwitchTest
    : public RemoteCopyMessageHandlerChromeOSTest {
 public:
  RemoteCopyMessageHandlerChromeOSKillSwitchTest() {
    feature_list_.InitAndDisableFeature(kBlockRemoteCopyInPinnedMode);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(RemoteCopyMessageHandlerChromeOSTest,
       BlocksTextAndImageWhileTrustedPinnedAndRecoversAfterUnpin) {
  SetAllowedOrigin(kTestImageUrl);
  std::unique_ptr<aura::Window> window = CreateWindowWithAppType();
  ash::PinWindow(window.get(), /*trusted=*/true);
  ASSERT_TRUE(ash::Shell::Get()->screen_pinning_controller()->IsPinned());

  WriteLocalClipboardText(kLocalText);

  base::test::TestFuture<
      std::unique_ptr<components_sharing_message::ResponseMessage>>
      text_done;
  message_handler()->OnMessage(
      CreateRemoteCopyTextMessage(
          base::Uuid::GenerateRandomV4().AsLowercaseString(),
          kDeviceNameInMessage, kText),
      text_done.GetCallback());
  ASSERT_TRUE(text_done.Wait());
  EXPECT_EQ(text_done.Take(), nullptr);
  EXPECT_EQ(ReadClipboardText(), kLocalText);
  EXPECT_EQ(GetDisplayedNotificationCount(notification_tester()), 0u);

  base::test::TestFuture<
      std::unique_ptr<components_sharing_message::ResponseMessage>>
      image_done;
  message_handler()->OnMessage(CreateMessageWithImage(kTestImageUrl),
                               image_done.GetCallback());
  FlushNetworkInterface(profile());
  ASSERT_TRUE(image_done.Wait());
  EXPECT_EQ(image_done.Take(), nullptr);
  EXPECT_EQ(image_server()->request_count(), 0);
  EXPECT_EQ(ReadClipboardText(), kLocalText);
  EXPECT_EQ(GetDisplayedNotificationCount(notification_tester()), 0u);

  ash::UnpinWindow(window.get());
  ASSERT_FALSE(ash::Shell::Get()->screen_pinning_controller()->IsPinned());

  message_handler()->OnMessage(
      CreateRemoteCopyTextMessage(
          base::Uuid::GenerateRandomV4().AsLowercaseString(),
          kDeviceNameInMessage, kText),
      base::DoNothing());
  EXPECT_EQ(ReadClipboardText(), kText);
  EXPECT_EQ(GetDisplayedNotificationCount(notification_tester()), 1u);

  base::RunLoop run_loop;
  ClipboardObserver observer(run_loop.QuitClosure());
  ui::ClipboardMonitor::GetInstance()->AddObserver(&observer);
  message_handler()->OnMessage(CreateMessageWithImage(kTestImageUrl),
                               base::DoNothing());
  run_loop.Run();
  ui::ClipboardMonitor::GetInstance()->RemoveObserver(&observer);

  EXPECT_EQ(image_server()->request_count(), 1);
  EXPECT_TRUE(gfx::BitmapsAreEqual(image(), ReadClipboardImage()));
  EXPECT_EQ(GetDisplayedNotificationCount(notification_tester()), 2u);
}

TEST_F(RemoteCopyMessageHandlerChromeOSTest, BlocksWhilePinned) {
  std::unique_ptr<aura::Window> window = CreateWindowWithAppType();
  ash::PinWindow(window.get(), /*trusted=*/false);
  ASSERT_TRUE(ash::Shell::Get()->screen_pinning_controller()->IsPinned());

  WriteLocalClipboardText(kLocalText);
  message_handler()->OnMessage(
      CreateRemoteCopyTextMessage(
          base::Uuid::GenerateRandomV4().AsLowercaseString(),
          kDeviceNameInMessage, kText),
      base::DoNothing());

  EXPECT_EQ(ReadClipboardText(), kLocalText);
  EXPECT_EQ(GetDisplayedNotificationCount(notification_tester()), 0u);

  ash::UnpinWindow(window.get());
}

TEST_F(RemoteCopyMessageHandlerChromeOSTest,
       CancelsInFlightImageDownloadOnPin) {
  SetAllowedOrigin(kTestImageUrl);
  image_server()->set_hold_response(true);

  message_handler()->OnMessage(CreateMessageWithImage(kTestImageUrl),
                               base::DoNothing());
  image_server()->WaitForRequest();
  ASSERT_EQ(image_server()->request_count(), 1);
  ASSERT_TRUE(GetAvailableClipboardTypes().empty());

  std::unique_ptr<aura::Window> window = CreateWindowWithAppType();
  ash::PinWindow(window.get(), /*trusted=*/true);
  ASSERT_TRUE(ash::Shell::Get()->screen_pinning_controller()->IsPinned());
  image_server()->WaitForClientDisconnect();

  // Unpin before releasing the response so the test proves
  // PinnedStateObserver::OnPinnedStateChanged() cancelled the in-flight
  // URLLoader on pin entry rather than OnURLLoadComplete dropping it later.
  ash::UnpinWindow(window.get());
  ASSERT_FALSE(ash::Shell::Get()->screen_pinning_controller()->IsPinned());

  image_server()->ReleaseResponse();

  EXPECT_TRUE(data_decoder().receivers().empty());
  EXPECT_TRUE(GetAvailableClipboardTypes().empty());
  EXPECT_EQ(GetDisplayedNotificationCount(notification_tester()), 0u);
}

TEST_F(RemoteCopyMessageHandlerChromeOSTest, CancelsInFlightImageDecodeOnPin) {
  SetAllowedOrigin(kTestImageUrl);
  data_decoder().set_hold_decode(true);
  ASSERT_TRUE(GetAvailableClipboardTypes().empty());

  message_handler()->OnMessage(CreateMessageWithImage(kTestImageUrl),
                               base::DoNothing());
  data_decoder().WaitForDecodeRequest();

  std::unique_ptr<aura::Window> window = CreateWindowWithAppType();
  ash::PinWindow(window.get(), /*trusted=*/true);
  ASSERT_TRUE(ash::Shell::Get()->screen_pinning_controller()->IsPinned());

  // Unpin before completing the decode so the test verifies
  // ImageDecoder::Cancel() cancelled the in-flight decode on pin entry rather
  // than OnImageDecoded() dropping it while pinned.
  ash::UnpinWindow(window.get());
  ASSERT_FALSE(ash::Shell::Get()->screen_pinning_controller()->IsPinned());

  data_decoder().CompletePendingDecode(
      gfx::test::CreateBitmap(10, 20, SK_ColorRED));
  ASSERT_TRUE(
      base::test::RunUntil([&] { return data_decoder().receivers().empty(); }));
  FlushCurrentSequence();

  EXPECT_TRUE(GetAvailableClipboardTypes().empty());
  EXPECT_EQ(GetDisplayedNotificationCount(notification_tester()), 0u);
}

TEST_F(RemoteCopyMessageHandlerChromeOSTest,
       BlocksImageDecodeCompletionWhilePinned) {
  std::unique_ptr<aura::Window> window = CreateWindowWithAppType();
  ash::PinWindow(window.get(), /*trusted=*/true);
  ASSERT_TRUE(ash::Shell::Get()->screen_pinning_controller()->IsPinned());

  WriteLocalClipboardText(kLocalText);
  message_handler()->OnImageDecoded(
      gfx::test::CreateBitmap(10, 20, SK_ColorRED));

  EXPECT_EQ(ReadClipboardText(), kLocalText);
  EXPECT_EQ(GetDisplayedNotificationCount(notification_tester()), 0u);

  ash::UnpinWindow(window.get());
}

TEST_F(RemoteCopyMessageHandlerChromeOSKillSwitchTest,
       KillSwitchDisablesPinnedModeBlocking) {
  std::unique_ptr<aura::Window> window = CreateWindowWithAppType();
  ash::PinWindow(window.get(), /*trusted=*/true);
  ASSERT_TRUE(ash::Shell::Get()->screen_pinning_controller()->IsPinned());

  message_handler()->OnMessage(
      CreateRemoteCopyTextMessage(
          base::Uuid::GenerateRandomV4().AsLowercaseString(),
          kDeviceNameInMessage, kText),
      base::DoNothing());

  EXPECT_EQ(ReadClipboardText(), kText);
  EXPECT_EQ(GetDisplayedNotificationCount(notification_tester()), 1u);

  ash::UnpinWindow(window.get());
}

TEST_F(RemoteCopyMessageHandlerChromeOSTest,
       SurvivesShellDestroyedBeforeHandler) {
  // Replace with a null-profile handler so `profile_` can be torn down before
  // `ash::Shell` while `message_handler_` intentionally outlives `ash::Shell`.
  ResetMessageHandler(/*profile=*/nullptr);
  set_destroy_shell_before_handler(true);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

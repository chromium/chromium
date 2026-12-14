// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/clipboard_host_impl.h"

#include <algorithm>
#include <memory>
#include <set>
#include <string_view>
#include <utility>

#include "base/containers/fixed_flat_set.h"
#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr_exclusion.h"
#include "base/memory/raw_ref.h"
#include "base/notreached.h"
#include "base/numerics/byte_conversions.h"
#include "base/pickle.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/optional_util.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "content/browser/file_system/browser_file_system_helper.h"
#include "content/browser/file_system_access/file_system_access_manager_impl.h"
#include "content/browser/permissions/permission_controller_impl.h"
#include "content/browser/renderer_host/data_transfer_util.h"
#include "content/browser/renderer_host/render_frame_host_delegate.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/service_worker/service_worker_host.h"
#include "content/browser/service_worker/service_worker_version.h"
#include "content/browser/storage_partition_impl.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/child_process_host.h"
#include "content/public/browser/clipboard_types.h"
#include "content/public/browser/disallow_activation_reason.h"
#include "content/public/browser/document_service.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/user_browser_context.h"
#include "content/public/common/content_client.h"
#include "content/public/common/drop_data.h"
#include "crypto/hmac.h"
#include "mojo/public/cpp/system/platform_handle.h"
#include "skia/ext/skia_utils_base.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/clipboard/clipboard.mojom.h"
#include "third_party/blink/public/mojom/drag/drag.mojom-forward.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_constants.h"
#include "ui/base/clipboard/clipboard_format_type.h"
#include "ui/base/clipboard/clipboard_metadata.h"
#include "ui/base/clipboard/clipboard_monitor.h"
#include "ui/base/clipboard/clipboard_observer.h"
#include "ui/base/clipboard/clipboard_url_info.h"
#include "ui/base/clipboard/custom_data_helper.h"
#include "ui/base/clipboard/file_info.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/data_transfer_policy/data_transfer_endpoint.h"
#include "ui/base/data_transfer_policy/data_transfer_policy_controller.h"
#include "url/gurl.h"

namespace content {

namespace {

class FrameClipboardContext : public ClipboardHostImpl::Context {
 public:
  explicit FrameClipboardContext(RenderFrameHost& render_frame_host)
      : render_frame_host_(
            static_cast<RenderFrameHostImpl&>(render_frame_host)) {}
  ~FrameClipboardContext() override = default;

  bool IsActive() override {
    return !render_frame_host_->IsInactiveAndDisallowActivation(
        DisallowActivationReasonId::kClipboard);
  }
  bool CanObserveChanges() override { return render_frame_host_->IsActive(); }
  bool CanRead() override { return true; }
  bool IsPasteAllowed() override {
    return GetContentClient()->browser()->IsClipboardPasteAllowed(
        &*render_frame_host_);
  }
  bool CanWrite() override { return true; }

  BrowserContext* GetBrowserContext() override {
    return GetUserBrowserContext(*render_frame_host_);
  }
  StoragePartitionImpl* GetStoragePartition() override {
    return static_cast<StoragePartitionImpl*>(
        render_frame_host_->GetProcess()->GetStoragePartition());
  }
  ChildProcessId GetChildProcessId() override {
    return render_frame_host_->GetProcess()->GetID();
  }
  blink::StorageKey GetStorageKey() override {
    return render_frame_host_->GetStorageKey();
  }

  std::optional<ui::DataTransferEndpoint> CreateDataEndpoint() override {
    return content::CreateDataEndpoint(*render_frame_host_);
  }
  ClipboardEndpoint CreateClipboardEndpoint() override {
    return content::CreateClipboardEndpoint(*render_frame_host_);
  }
  void AddSourceDataToClipboardWriter(
      ui::ScopedClipboardWriter& clipboard_writer) override {
    content::AddSourceDataToClipboardWriter(clipboard_writer,
                                            *render_frame_host_);
  }

  std::optional<std::vector<std::u16string>> GetClipboardTypesIfPolicyApplied(
      const ui::ClipboardSequenceNumberToken& seqno) override {
    return render_frame_host_->GetClipboardTypesIfPolicyApplied(seqno);
  }
  void IsClipboardPasteAllowedByPolicy(
      const ClipboardEndpoint& source,
      const ClipboardEndpoint& destination,
      const ui::ClipboardMetadata& metadata,
      ClipboardPasteData clipboard_paste_data,
      ClipboardHostImpl::IsClipboardPasteAllowedCallback callback) override {
    render_frame_host_->IsClipboardPasteAllowedByPolicy(
        source, destination, metadata, std::move(clipboard_paste_data),
        std::move(callback));
  }
  void OnTextCopiedToClipboard(const std::u16string& copied_text) override {
    render_frame_host_->OnTextCopiedToClipboard(copied_text);
  }

#if BUILDFLAG(IS_CHROMEOS)
  bool CanUseFileSystemCustomData() const override {
    return GetContentClient()->browser()->CanUseFileSystemCustomData(
        render_frame_host_->GetLastCommittedOrigin());
  }
#endif

 private:
  // The DocumentService that owns the host dies with the document.
  const raw_ref<RenderFrameHostImpl> render_frame_host_;
};

BrowserContext* BrowserContextForWorker(ServiceWorkerHost& host) {
  RenderProcessHost* process = host.GetProcessHost();
  return process ? process->GetBrowserContext() : nullptr;
}

class ServiceWorkerClipboardContext : public ClipboardHostImpl::Context {
 public:
  explicit ServiceWorkerClipboardContext(ServiceWorkerHost& host)
      : host_(host) {}
  ~ServiceWorkerClipboardContext() override = default;

  bool IsActive() override {
    return host_->GetProcessHost() && host_->version()->running_status() ==
                                          blink::EmbeddedWorkerStatus::kRunning;
  }
  bool CanObserveChanges() override { return false; }
  bool CanRead() override { return false; }
  bool IsPasteAllowed() override { return false; }
  bool CanWrite() override {
    // Asked per call, not cached at bind time: the embedder's answer can change
    // while the worker is still running.
    BrowserContext* browser_context = GetBrowserContext();
    return browser_context &&
           GetContentClient()->browser()->AllowWorkerWriteToClipboard(
               host_->version()->key().origin(), browser_context);
  }

  BrowserContext* GetBrowserContext() override {
    return BrowserContextForWorker(*host_);
  }
  StoragePartitionImpl* GetStoragePartition() override {
    return static_cast<StoragePartitionImpl*>(host_->GetStoragePartition());
  }
  ChildProcessId GetChildProcessId() override {
    return host_->worker_process_id();
  }
  blink::StorageKey GetStorageKey() override { return host_->version()->key(); }

  std::optional<ui::DataTransferEndpoint> CreateDataEndpoint() override {
    // The scope identifies the extension. script_url() is the background
    // script's filename, which policy rules must not depend on. A worker has
    // no transient user activation.
    BrowserContext* browser_context = GetBrowserContext();
    return ui::DataTransferEndpoint(
        host_->version()->scope(),
        ui::DataTransferEndpointOptions{
            .notify_if_restricted = false,
            .off_the_record =
                browser_context && browser_context->IsOffTheRecord(),
        });
  }
  ClipboardEndpoint CreateClipboardEndpoint() override {
    // A worker has no WebContents, so the endpoint carries only the data
    // endpoint and a BrowserContext fetcher.
    return ClipboardEndpoint::ForServiceWorker(
        CreateDataEndpoint(),
        base::BindRepeating(
            [](base::WeakPtr<ServiceWorkerHost> host) -> BrowserContext* {
              return host ? BrowserContextForWorker(*host) : nullptr;
            },
            host_->GetWeakPtr()));
  }
  void AddSourceDataToClipboardWriter(
      ui::ScopedClipboardWriter& clipboard_writer) override {
    clipboard_writer.SetDataSourceURL(host_->version()->scope(),
                                      host_->version()->scope());
  }

  std::optional<std::vector<std::u16string>> GetClipboardTypesIfPolicyApplied(
      const ui::ClipboardSequenceNumberToken&) override {
    return std::nullopt;
  }
  void IsClipboardPasteAllowedByPolicy(
      const ClipboardEndpoint&,
      const ClipboardEndpoint&,
      const ui::ClipboardMetadata&,
      ClipboardPasteData,
      ClipboardHostImpl::IsClipboardPasteAllowedCallback callback) override {
    std::move(callback).Run(std::nullopt);
  }
  void OnTextCopiedToClipboard(const std::u16string&) override {}

#if BUILDFLAG(IS_CHROMEOS)
  bool CanUseFileSystemCustomData() const override { return false; }
#endif

 private:
  // Only a ServiceWorkerHost constructs a worker host, and it owns it.
  const raw_ref<ServiceWorkerHost> host_;
};

// Deletes the ClipboardHostImpl when the connected document is destroyed.
class ClipboardHostDocumentHelper
    : public DocumentService<blink::mojom::ClipboardHost> {
 public:
  ClipboardHostDocumentHelper(
      RenderFrameHost& render_frame_host,
      mojo::PendingReceiver<blink::mojom::ClipboardHost> receiver,
      base::SelfDeletingPassKey key)
      : DocumentService(render_frame_host, std::move(receiver), key),
        impl_(new ClipboardHostImpl(render_frame_host)) {}

  void RegisterClipboardListener(
      mojo::PendingRemote<blink::mojom::ClipboardListener> listener) override {
    impl_->RegisterClipboardListener(std::move(listener));
  }
  void GetSequenceNumber(ui::ClipboardBuffer clipboard_buffer,
                         GetSequenceNumberCallback callback) override {
    impl_->GetSequenceNumber(clipboard_buffer, std::move(callback));
  }
  void IsFormatAvailable(blink::mojom::ClipboardFormat format,
                         ui::ClipboardBuffer clipboard_buffer,
                         IsFormatAvailableCallback callback) override {
    impl_->IsFormatAvailable(format, clipboard_buffer, std::move(callback));
  }
  void ReadAvailableTypes(ui::ClipboardBuffer clipboard_buffer,
                          ReadAvailableTypesCallback callback) override {
    impl_->ReadAvailableTypes(clipboard_buffer, std::move(callback));
  }
  void ReadText(ui::ClipboardBuffer clipboard_buffer,
                ReadTextCallback callback) override {
    impl_->ReadText(clipboard_buffer, std::move(callback));
  }
  void ReadHtml(ui::ClipboardBuffer clipboard_buffer,
                ReadHtmlCallback callback) override {
    impl_->ReadHtml(clipboard_buffer, std::move(callback));
  }
  void ReadSvg(ui::ClipboardBuffer clipboard_buffer,
               ReadSvgCallback callback) override {
    impl_->ReadSvg(clipboard_buffer, std::move(callback));
  }
  void ReadRtf(ui::ClipboardBuffer clipboard_buffer,
               ReadRtfCallback callback) override {
    impl_->ReadRtf(clipboard_buffer, std::move(callback));
  }
  void ReadPng(ui::ClipboardBuffer clipboard_buffer,
               ReadPngCallback callback) override {
    impl_->ReadPng(clipboard_buffer, std::move(callback));
  }
  void ReadFiles(ui::ClipboardBuffer clipboard_buffer,
                 ReadFilesCallback callback) override {
    impl_->ReadFiles(clipboard_buffer, std::move(callback));
  }
  void ReadDataTransferCustomData(
      ui::ClipboardBuffer clipboard_buffer,
      const std::u16string& type,
      ReadDataTransferCustomDataCallback callback) override {
    impl_->ReadDataTransferCustomData(clipboard_buffer, type,
                                      std::move(callback));
  }
  void ReadAvailableCustomAndStandardFormats(
      ReadAvailableCustomAndStandardFormatsCallback callback) override {
    impl_->ReadAvailableCustomAndStandardFormats(std::move(callback));
  }
  void ReadUnsanitizedCustomFormat(
      const std::u16string& format,
      ReadUnsanitizedCustomFormatCallback callback) override {
    impl_->ReadUnsanitizedCustomFormat(format, std::move(callback));
  }
  void WriteUnsanitizedCustomFormat(const std::u16string& format,
                                    mojo_base::BigBuffer data) override {
    impl_->WriteUnsanitizedCustomFormat(format, std::move(data));
  }
  void WriteText(const std::u16string& text) override {
    impl_->WriteText(text);
  }
  void WriteHtml(const std::u16string& markup, const GURL& url) override {
    impl_->WriteHtml(markup, url);
  }
  void WriteSvg(const std::u16string& markup) override {
    impl_->WriteSvg(markup);
  }
  void WriteSmartPasteMarker() override { impl_->WriteSmartPasteMarker(); }
  void WriteDataTransferCustomData(
      const base::flat_map<std::u16string, std::u16string>& data) override {
    impl_->WriteDataTransferCustomData(data);
  }
  void WriteBookmark(const std::string& url,
                     const std::u16string& title) override {
    impl_->WriteBookmark(url, title);
  }
  void WriteImage(const SkBitmap& unsafe_bitmap) override {
    impl_->WriteImage(unsafe_bitmap);
  }
  void CommitWrite() override { impl_->CommitWrite(); }
#if BUILDFLAG(IS_MAC)
  void WriteStringToFindPboard(const std::u16string& text) override {
    impl_->WriteStringToFindPboard(text);
  }
  void GetPlatformPermissionState(
      GetPlatformPermissionStateCallback callback) override {
    impl_->GetPlatformPermissionState(std::move(callback));
  }
#endif

 private:
  ~ClipboardHostDocumentHelper() override = default;

  std::unique_ptr<ClipboardHostImpl> impl_;
};

}  // namespace

ClipboardHostImpl::ClipboardHostImpl(std::unique_ptr<Context> context)
    : context_(std::move(context)) {
  ResetClipboardWriter();
}

ClipboardHostImpl::ClipboardHostImpl(RenderFrameHost& render_frame_host)
    : ClipboardHostImpl(
          std::make_unique<FrameClipboardContext>(render_frame_host)) {}

ClipboardHostImpl::ClipboardHostImpl(ServiceWorkerHost& service_worker_host)
    : ClipboardHostImpl(std::make_unique<ServiceWorkerClipboardContext>(
          service_worker_host)) {}

void ClipboardHostImpl::Create(
    RenderFrameHost* render_frame_host,
    mojo::PendingReceiver<blink::mojom::ClipboardHost> receiver) {
  CHECK(render_frame_host);
  // The object is bound to the lifetime of |render_frame_host| and the mojo
  // connection. See DocumentService for details.
  base::MakeSelfDeleting<ClipboardHostDocumentHelper>(*render_frame_host,
                                                      std::move(receiver));
}

ClipboardHostImpl::~ClipboardHostImpl() {
  clipboard_writer_->Reset();
  if (listening_to_clipboard_) {
    ui::ClipboardMonitor::GetInstance()->RemoveObserver(this);
    listening_to_clipboard_ = false;
  }
}

absl::uint128 ClipboardHostImpl::GetSequenceNumberImpl(
    ui::ClipboardBuffer clipboard_buffer) {
  const ui::ClipboardSequenceNumberToken seqno =
      ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(clipboard_buffer);
  const base::UnguessableToken& salt =
      context_->GetStoragePartition()->GetPartitionUUIDPerStorageKey(
          context_->GetStorageKey());

  // Generate a per-partition sequence number derived from the overall
  // clipboard sequence number, using HMAC-SHA256 with the domain-string
  // "clipboard-change-id-", that is:
  //   HMAC_SHA256(seqno, "clipboard-change-id-"||uuid)
  const std::array result = crypto::hmac::SignSha256(
      seqno.value().AsBytes(), base::as_byte_span(base::StrCat(
                                   {"clipboard-change-id-", salt.ToString()})));

  const base::span result_span(result);
  return absl::MakeUint128(
      base::U64FromLittleEndian(result_span.first<8>()),
      base::U64FromLittleEndian(result_span.subspan<8, 8>()));
}

void ClipboardHostImpl::GetSequenceNumber(ui::ClipboardBuffer clipboard_buffer,
                                          GetSequenceNumberCallback callback) {
  // The number changes whenever the clipboard does, so answering a context
  // that cannot read tells it when a copy happened.
  if (!context_->IsActive() || !context_->CanRead()) {
    std::move(callback).Run(absl::uint128());
    return;
  }
  std::move(callback).Run(GetSequenceNumberImpl(clipboard_buffer));
}

void ClipboardHostImpl::ReadAvailableTypes(
    ui::ClipboardBuffer clipboard_buffer,
    ReadAvailableTypesCallback callback) {
  if (!IsPasteAllowed()) {
    std::move(callback).Run({});
    return;
  }
  auto* clipboard = ui::Clipboard::GetForCurrentThread();
  auto data_endpoint = context_->CreateDataEndpoint();

  // If an enterprise Data Controls rule modified the clipboard, get the last
  // replaced clipboard types instead.
  if (auto policy_types = context_->GetClipboardTypesIfPolicyApplied(
          clipboard->GetSequenceNumber(clipboard_buffer))) {
    std::move(callback).Run(std::move(*policy_types));
    return;
  }

  clipboard->GetAllAvailableFormats(
      clipboard_buffer, data_endpoint,
      base::BindOnce(
          &ClipboardHostImpl::OnGetAllAvailableFormatsForReadAvailableTypes,
          weak_ptr_factory_.GetWeakPtr(), clipboard_buffer, data_endpoint,
          std::move(callback)));
}

void ClipboardHostImpl::OnGetAllAvailableFormatsForReadAvailableTypes(
    ui::ClipboardBuffer clipboard_buffer,
    std::optional<ui::DataTransferEndpoint> data_dst,
    ReadAvailableTypesCallback callback,
    base::flat_set<ui::ClipboardFormatType> formats) {
  // ReadAvailableTypes() returns 'text/uri-list' if either files are
  // provided, or if it was set as a custom web type. If it is set because
  // files are available, do not include other types such as text/plain which
  // contain the full path on some platforms (http://crbug.com/1214108). But
  // do not exclude other types when it is set as a custom web type
  // (http://crbug.com/1241671).
  bool file_type_only =
      formats.contains(ui::ClipboardFormatType::FilenamesType());

#if BUILDFLAG(IS_CHROMEOS)
  // ChromeOS FilesApp must include the custom 'fs/sources', etc data for
  // paste that it put on the clipboard during copy (crbug.com/271078230).
  if (context_->CanUseFileSystemCustomData()) {
    file_type_only = false;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  if (file_type_only) {
    std::move(callback).Run({ui::kMimeTypeUriList16});
    return;
  }

  auto* clipboard = ui::Clipboard::GetForCurrentThread();
  clipboard->ReadAvailableTypes(
      clipboard_buffer, data_dst,
      base::BindOnce(&ClipboardHostImpl::OnReadAvailableTypes,
                     weak_ptr_factory_.GetWeakPtr(), clipboard_buffer,
                     std::move(callback)));
}

void ClipboardHostImpl::OnReadAvailableTypes(
    ui::ClipboardBuffer clipboard_buffer,
    ReadAvailableTypesCallback callback,
    std::vector<std::u16string> types) {
  std::move(callback).Run(std::move(types));
}

void ClipboardHostImpl::IsFormatAvailable(blink::mojom::ClipboardFormat format,
                                          ui::ClipboardBuffer clipboard_buffer,
                                          IsFormatAvailableCallback callback) {
  if (!IsPasteAllowed()) {
    std::move(callback).Run(false);
    return;
  }
  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  auto data_endpoint = context_->CreateDataEndpoint();
  clipboard->GetAllAvailableFormats(
      clipboard_buffer, data_endpoint,
      base::BindOnce(
          [](blink::mojom::ClipboardFormat format,
             IsFormatAvailableCallback callback,
             base::flat_set<ui::ClipboardFormatType> formats) {
            bool result = false;
            switch (format) {
              case blink::mojom::ClipboardFormat::kPlaintext:
                result =
                    formats.contains(ui::ClipboardFormatType::PlainTextType());
#if BUILDFLAG(IS_WIN)
                result |=
                    formats.contains(ui::ClipboardFormatType::PlainTextAType());
#endif
                break;
              case blink::mojom::ClipboardFormat::kHtml:
                result = formats.contains(ui::ClipboardFormatType::HtmlType());
                break;
              case blink::mojom::ClipboardFormat::kSmartPaste:
                result = formats.contains(
                    ui::ClipboardFormatType::WebKitSmartPasteType());
                break;
              case blink::mojom::ClipboardFormat::kBookmark:
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
                result = formats.contains(ui::ClipboardFormatType::UrlType());
#else
                result = false;
#endif
                break;
            }
            std::move(callback).Run(result);
          },
          format, std::move(callback)));
}

void ClipboardHostImpl::ReadText(ui::ClipboardBuffer clipboard_buffer,
                                 ReadTextCallback callback) {
  if (!IsPasteAllowed()) {
    std::move(callback).Run(std::u16string());
    return;
  }

  ExtractText(
      clipboard_buffer, context_->CreateDataEndpoint(),
      base::BindOnce(&ClipboardHostImpl::OnReadText,
                     weak_ptr_factory_.GetWeakPtr(), clipboard_buffer,
                     ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
                         clipboard_buffer),
                     std::move(callback)));
}

void ClipboardHostImpl::OnReadText(ui::ClipboardBuffer clipboard_buffer,
                                   ui::ClipboardSequenceNumberToken seqno,
                                   ReadTextCallback callback,
                                   std::u16string text) {
  ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.text = std::move(text);

  PasteIfPolicyAllowed(
      clipboard_buffer, ui::ClipboardFormatType::PlainTextType(), seqno,
      std::move(clipboard_paste_data),
      base::BindOnce(
          [](ReadTextCallback callback,
             std::optional<ClipboardPasteData> clipboard_paste_data) {
            std::u16string result;
            if (clipboard_paste_data) {
              result = std::move(clipboard_paste_data->text);
            }
            std::move(callback).Run(std::move(result));
          },
          std::move(callback)));
}

void ClipboardHostImpl::ReadHtml(ui::ClipboardBuffer clipboard_buffer,
                                 ReadHtmlCallback callback) {
  if (!IsPasteAllowed()) {
    std::move(callback).Run(std::u16string(), GURL(), 0, 0);
    return;
  }
  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  auto data_dst = context_->CreateDataEndpoint();
  clipboard->ReadHTML(
      clipboard_buffer, data_dst,
      base::BindOnce(&ClipboardHostImpl::OnReadHtml,
                     weak_ptr_factory_.GetWeakPtr(), clipboard_buffer,
                     ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
                         clipboard_buffer),
                     std::move(callback)));
}

void ClipboardHostImpl::OnReadHtml(ui::ClipboardBuffer clipboard_buffer,
                                   ui::ClipboardSequenceNumberToken seqno,
                                   ReadHtmlCallback callback,
                                   std::u16string markup,
                                   GURL src_url,
                                   uint32_t fragment_start,
                                   uint32_t fragment_end) {
  ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.html = std::move(markup);

  PasteIfPolicyAllowed(
      clipboard_buffer, ui::ClipboardFormatType::HtmlType(), seqno,
      std::move(clipboard_paste_data),
      base::BindOnce(
          [](GURL src_url, uint32_t fragment_start, uint32_t fragment_end,
             ReadHtmlCallback callback,
             std::optional<ClipboardPasteData> clipboard_paste_data) {
            std::u16string markup;
            if (clipboard_paste_data) {
              markup = std::move(clipboard_paste_data->html);
            } else {
              // Clear other data when pasting is blocked to not needlessly leak
              // information to the renderer.
              src_url = GURL();
              fragment_start = 0;
              fragment_end = 0;
            }
            std::move(callback).Run(std::move(markup), src_url, fragment_start,
                                    fragment_end);
          },
          std::move(src_url), fragment_start, fragment_end,
          std::move(callback)));
}

void ClipboardHostImpl::ReadSvg(ui::ClipboardBuffer clipboard_buffer,
                                ReadSvgCallback callback) {
  if (!IsPasteAllowed()) {
    std::move(callback).Run(std::u16string());
    return;
  }
  auto data_dst = context_->CreateDataEndpoint();
  ui::Clipboard::GetForCurrentThread()->ReadSvg(
      clipboard_buffer, data_dst,
      base::BindOnce(&ClipboardHostImpl::OnReadSvg,
                     weak_ptr_factory_.GetWeakPtr(), clipboard_buffer,
                     ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
                         clipboard_buffer),
                     std::move(callback)));
}

void ClipboardHostImpl::OnReadSvg(ui::ClipboardBuffer clipboard_buffer,
                                  ui::ClipboardSequenceNumberToken seqno,
                                  ReadSvgCallback callback,
                                  std::u16string svg) {
  ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.svg = std::move(svg);

  PasteIfPolicyAllowed(
      clipboard_buffer, ui::ClipboardFormatType::SvgType(), seqno,
      std::move(clipboard_paste_data),
      base::BindOnce(
          [](ReadSvgCallback callback,
             std::optional<ClipboardPasteData> clipboard_paste_data) {
            std::u16string svg;
            if (clipboard_paste_data) {
              svg = std::move(clipboard_paste_data->svg);
            }
            std::move(callback).Run(std::move(svg));
          },
          std::move(callback)));
}

void ClipboardHostImpl::ReadRtf(ui::ClipboardBuffer clipboard_buffer,
                                ReadRtfCallback callback) {
  if (!IsPasteAllowed()) {
    std::move(callback).Run(std::string());
    return;
  }

  auto data_dst = context_->CreateDataEndpoint();
  ui::Clipboard::GetForCurrentThread()->ReadRTF(
      clipboard_buffer, data_dst,
      base::BindOnce(&ClipboardHostImpl::OnReadRtf,
                     weak_ptr_factory_.GetWeakPtr(), clipboard_buffer,
                     ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
                         clipboard_buffer),
                     std::move(callback)));
}

void ClipboardHostImpl::OnReadRtf(ui::ClipboardBuffer clipboard_buffer,
                                  ui::ClipboardSequenceNumberToken seqno,
                                  ReadRtfCallback callback,
                                  std::string rtf) {
  ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.rtf = std::move(rtf);

  PasteIfPolicyAllowed(
      clipboard_buffer, ui::ClipboardFormatType::RtfType(), seqno,
      std::move(clipboard_paste_data),
      base::BindOnce(
          [](ReadRtfCallback callback,
             std::optional<ClipboardPasteData> clipboard_paste_data) {
            std::string result;
            if (clipboard_paste_data) {
              result = std::move(clipboard_paste_data->rtf);
            }
            std::move(callback).Run(std::move(result));
          },
          std::move(callback)));
}

void ClipboardHostImpl::ReadPng(ui::ClipboardBuffer clipboard_buffer,
                                ReadPngCallback callback) {
  if (!IsPasteAllowed()) {
    std::move(callback).Run(mojo_base::BigBuffer());
    return;
  }
  auto data_dst = context_->CreateDataEndpoint();
  ui::Clipboard::GetForCurrentThread()->ReadPng(
      clipboard_buffer, data_dst,
      base::BindOnce(&ClipboardHostImpl::OnReadPng,
                     weak_ptr_factory_.GetWeakPtr(), clipboard_buffer,
                     ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
                         clipboard_buffer),
                     std::move(callback)));
}

void ClipboardHostImpl::OnReadPng(ui::ClipboardBuffer clipboard_buffer,
                                  ui::ClipboardSequenceNumberToken seqno,
                                  ReadPngCallback callback,
                                  const std::vector<uint8_t>& data) {
  // Pass both image and associated text for content analysis.
  ExtractText(clipboard_buffer, context_->CreateDataEndpoint(),
              base::BindOnce(&ClipboardHostImpl::OnReadPngWithText,
                             weak_ptr_factory_.GetWeakPtr(), clipboard_buffer,
                             seqno, std::move(callback), std::move(data)));
}

void ClipboardHostImpl::OnReadPngWithText(
    ui::ClipboardBuffer clipboard_buffer,
    ui::ClipboardSequenceNumberToken seqno,
    ReadPngCallback callback,
    std::vector<uint8_t> data,
    std::u16string text) {
  // Pass both image and associated text for content analysis.
  ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.text = std::move(text);
  clipboard_paste_data.png = std::move(data);

  PasteIfPolicyAllowed(
      clipboard_buffer, ui::ClipboardFormatType::PngType(), seqno,
      std::move(clipboard_paste_data),
      base::BindOnce(
          [](ReadPngCallback callback,
             std::optional<ClipboardPasteData> clipboard_paste_data) {
            if (!clipboard_paste_data.has_value()) {
              std::move(callback).Run(mojo_base::BigBuffer());
              return;
            }
            std::move(callback).Run(
                mojo_base::BigBuffer(std::move(clipboard_paste_data->png)));
          },
          std::move(callback)));
}

void ClipboardHostImpl::ReadFiles(ui::ClipboardBuffer clipboard_buffer,
                                  ReadFilesCallback callback) {
  // File paste and ChildProcessSecurityPolicy file read grants only apply to
  // the standard copy/paste clipboard. Selection buffers (such as X11 PRIMARY
  // on Linux) only support plain-text paste and must not grant file access.
  if (!IsPasteAllowed() ||
      clipboard_buffer != ui::ClipboardBuffer::kCopyPaste) {
    std::move(callback).Run(blink::mojom::ClipboardFiles::New());
    return;
  }

  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  auto data_dst = context_->CreateDataEndpoint();
  clipboard->ReadFilenames(
      clipboard_buffer, data_dst,
      base::BindOnce(&ClipboardHostImpl::OnReadFiles,
                     weak_ptr_factory_.GetWeakPtr(), clipboard_buffer,
                     ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
                         clipboard_buffer),
                     std::move(callback)));
}

void ClipboardHostImpl::OnReadFiles(ui::ClipboardBuffer clipboard_buffer,
                                    ui::ClipboardSequenceNumberToken seqno,
                                    ReadFilesCallback callback,
                                    std::vector<ui::FileInfo> filenames) {
  // Convert the vector of ui::FileInfo into a vector of base::FilePath so that
  // it can be passed to PerformPasteIfContentAllowed() for analysis.  When
  // the latter is called with ui::ClipboardFormatType::FilenamesType() the
  // data to be analyzed is expected to be a newline-separated list of full
  // paths.
  std::vector<base::FilePath> paths;
  paths.reserve(filenames.size());
  std::ranges::transform(filenames, std::back_inserter(paths),
                         [](const ui::FileInfo& info) { return info.path; });
  ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.file_paths = std::move(paths);

  PasteIfPolicyAllowed(
      clipboard_buffer, ui::ClipboardFormatType::FilenamesType(), seqno,
      std::move(clipboard_paste_data),
      base::BindOnce(&ClipboardHostImpl::OnReadFilesPolicyResult,
                     weak_ptr_factory_.GetWeakPtr(), std::move(filenames),
                     std::move(callback)));
}

void ClipboardHostImpl::OnReadFilesPolicyResult(
    std::vector<ui::FileInfo> filenames,
    ReadFilesCallback callback,
    std::optional<ClipboardPasteData> clipboard_paste_data) {
  blink::mojom::ClipboardFilesPtr result = blink::mojom::ClipboardFiles::New();

  // The policy blocked the paste entirely.
  if (!clipboard_paste_data) {
    std::move(callback).Run(std::move(result));
    return;
  }

  // The policy may have allowed only a subset of the files. Restrict the files
  // to be granted to exactly that allowed subset, so blocked files are never
  // registered with ChildProcessSecurityPolicy or the IsolatedContext.
  std::set<base::FilePath> allowed_files(
      std::move_iterator(clipboard_paste_data->file_paths.begin()),
      std::move_iterator(clipboard_paste_data->file_paths.end()));

  std::vector<ui::FileInfo> allowed_filenames;
  allowed_filenames.reserve(filenames.size());
  for (ui::FileInfo& info : filenames) {
    if (allowed_files.contains(info.path)) {
      allowed_filenames.push_back(std::move(info));
    }
  }

  // This code matches the drag-and-drop DataTransfer code in
  // RenderWidgetHostImpl::DragTargetDrop().

  // Call PrepareDataTransferFilenamesForChildProcess() to register the allowed
  // files so they can be accessed by the renderer.
  ChildProcessId child_id = context_->GetChildProcessId();
  StoragePartitionImpl* storage_partition = context_->GetStoragePartition();
  result->file_system_id = PrepareDataTransferFilenamesForChildProcess(
      allowed_filenames, ChildProcessSecurityPolicyImpl::GetInstance(),
      child_id, storage_partition->GetFileSystemContext());

  // Convert to DataTransferFiles which creates the access token for each file.
  std::vector<blink::mojom::DataTransferFilePtr> files =
      FileInfosToDataTransferFiles(
          allowed_filenames, storage_partition->GetFileSystemAccessManager(),
          child_id.GetUnsafeValue());
  std::move(files.begin(), files.end(), std::back_inserter(result->files));

  std::move(callback).Run(std::move(result));
}

void ClipboardHostImpl::ReadDataTransferCustomData(
    ui::ClipboardBuffer clipboard_buffer,
    const std::u16string& type,
    ReadDataTransferCustomDataCallback callback) {
  if (!IsPasteAllowed()) {
    std::move(callback).Run(std::u16string());
    return;
  }

  auto data_dst = context_->CreateDataEndpoint();
  ui::Clipboard::GetForCurrentThread()->ReadDataTransferCustomData(
      clipboard_buffer, type, data_dst,
      base::BindOnce(&ClipboardHostImpl::OnReadDataTransferCustomData,
                     weak_ptr_factory_.GetWeakPtr(), clipboard_buffer, type,
                     ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
                         clipboard_buffer),
                     std::move(callback)));
}

void ClipboardHostImpl::OnReadDataTransferCustomData(
    ui::ClipboardBuffer clipboard_buffer,
    const std::u16string& type,
    ui::ClipboardSequenceNumberToken seqno,
    ReadDataTransferCustomDataCallback callback,
    std::u16string data) {
  ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.custom_data[type] = std::move(data);

  PasteIfPolicyAllowed(
      clipboard_buffer, ui::ClipboardFormatType::DataTransferCustomType(),
      seqno, std::move(clipboard_paste_data),
      base::BindOnce(
          [](ReadDataTransferCustomDataCallback callback,
             const std::u16string& type,
             std::optional<ClipboardPasteData> clipboard_paste_data) {
            std::u16string result;
            if (clipboard_paste_data) {
              result = std::move(clipboard_paste_data->custom_data[type]);
            }
            std::move(callback).Run(std::move(result));
          },
          std::move(callback), type));
}

void ClipboardHostImpl::WriteText(const std::u16string& text) {
  if (!IsWriteAllowed()) {
    return;
  }
  ClipboardPasteData data;
  data.text = text;
  ++pending_writes_;
  GetContentClient()->browser()->IsClipboardCopyAllowedByPolicy(
      context_->CreateClipboardEndpoint(),
      {
          .size = data.size(),
          .format_type = ui::ClipboardFormatType::PlainTextType(),
      },
      data,
      base::BindOnce(&ClipboardHostImpl::OnCopyAllowedResult,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ClipboardHostImpl::WriteHtml(const std::u16string& markup,
                                  const GURL& url) {
  if (!IsWriteAllowed()) {
    return;
  }
  ClipboardPasteData data;
  data.html = markup;
  ++pending_writes_;
  GetContentClient()->browser()->IsClipboardCopyAllowedByPolicy(
      context_->CreateClipboardEndpoint(),
      {
          .size = data.size(),
          .format_type = ui::ClipboardFormatType::HtmlType(),
      },
      data,
      base::BindOnce(&ClipboardHostImpl::OnCopyHtmlAllowedResult,
                     weak_ptr_factory_.GetWeakPtr(), url));
}

void ClipboardHostImpl::WriteSvg(const std::u16string& markup) {
  if (!IsWriteAllowed()) {
    return;
  }
  ClipboardPasteData data;
  data.svg = markup;
  ++pending_writes_;
  GetContentClient()->browser()->IsClipboardCopyAllowedByPolicy(
      context_->CreateClipboardEndpoint(),
      {
          .size = data.size(),
          .format_type = ui::ClipboardFormatType::SvgType(),
      },
      data,
      base::BindOnce(&ClipboardHostImpl::OnCopyAllowedResult,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ClipboardHostImpl::WriteSmartPasteMarker() {
  if (!IsWriteAllowed()) {
    return;
  }
  clipboard_writer_->WriteWebSmartPaste();
}

void ClipboardHostImpl::WriteDataTransferCustomData(
    const base::flat_map<std::u16string, std::u16string>& data) {
  if (!IsWriteAllowed()) {
    return;
  }
  ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.custom_data = data;

#if BUILDFLAG(IS_CHROMEOS)
  // `fs/*` custom DataTransfer types are reserved for the ChromeOS Files app.
  // Strip them unless the writing frame's origin is allowed to use them.
  if (!context_->CanUseFileSystemCustomData()) {
    if (base::EraseIf(clipboard_paste_data.custom_data,
                      [](const auto& kv) {
                        return base::StartsWith(
                            kv.first, u"fs/",
                            base::CompareCase::INSENSITIVE_ASCII);
                      }) > 0 &&
        clipboard_paste_data.custom_data.empty()) {
      return;
    }
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  ++pending_writes_;
  GetContentClient()->browser()->IsClipboardCopyAllowedByPolicy(
      context_->CreateClipboardEndpoint(),
      {
          .size = clipboard_paste_data.size(),
          .format_type = ui::ClipboardFormatType::DataTransferCustomType(),
      },
      clipboard_paste_data,
      base::BindOnce(&ClipboardHostImpl::OnCopyAllowedResult,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ClipboardHostImpl::WriteBookmark(const std::string& url,
                                      const std::u16string& title) {
  if (!IsWriteAllowed()) {
    return;
  }

  GURL gurl(url);
  // An invalid URL is never written, and spec() below CHECKs on one
  // (crbug.com/495504337).
  if (!gurl.is_valid()) {
    return;
  }
  // Drop file:// URLs so a renderer cannot place a local path on the clipboard
  // via WriteBookmark and read it back via ReadFiles().
  if (gurl.SchemeIsFile()) {
    return;
  }

  // ClipboardPasteData has no field for a bookmark, so the policy check,
  // content scanning and reporting see the URL and title as the plain text
  // they amount to. The bookmark itself is bound to the result callback, which
  // writes it only if the policy allows it.
  ClipboardPasteData data;
  data.text = base::UTF8ToUTF16(gurl.spec());
  if (!title.empty()) {
    data.text = base::StrCat({data.text, u"\n", title});
  }
  ++pending_writes_;
  GetContentClient()->browser()->IsClipboardCopyAllowedByPolicy(
      context_->CreateClipboardEndpoint(),
      {
          .size = data.size(),
          .format_type = ui::ClipboardFormatType::PlainTextType(),
      },
      data,
      base::BindOnce(
          &ClipboardHostImpl::OnCopyBookmarkAllowedResult,
          weak_ptr_factory_.GetWeakPtr(),
          ui::ClipboardUrlInfo{.url = std::move(gurl), .title = title}));
}

void ClipboardHostImpl::WriteImage(const SkBitmap& bitmap) {
  if (!IsWriteAllowed()) {
    return;
  }
  ClipboardPasteData data;
  data.bitmap = bitmap;
  ++pending_writes_;
  GetContentClient()->browser()->IsClipboardCopyAllowedByPolicy(
      context_->CreateClipboardEndpoint(),
      {
          .size = data.size(),
          .format_type = ui::ClipboardFormatType::BitmapType(),
      },
      data,
      base::BindOnce(&ClipboardHostImpl::OnCopyAllowedResult,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ClipboardHostImpl::CommitWrite() {
  if (!IsWriteAllowed()) {
    clipboard_writer_->Reset();
    ResetClipboardWriter();
    pending_commit_write_ = false;
    return;
  }
  if (pending_writes_ != 0) {
    // This branch indicates that some callbacks passed to
    // `IsClipboardCopyAllowedByPolicy` still haven't been called, so committing
    // data to the clipboard should be delayed.
    pending_commit_write_ = true;
    return;
  }
  pending_commit_write_ = false;

  // A worker can terminate mid-write, leaving no browser context to ask. Treat
  // that as off the record, since persisting is the answer we cannot take back.
  BrowserContext* browser_context = context_->GetBrowserContext();
  if (!browser_context || browser_context->IsOffTheRecord()) {
    clipboard_writer_->MarkAsOffTheRecord();
  }
  ResetClipboardWriter();
}

bool ClipboardHostImpl::IsPasteAllowed() {
  return context_->IsActive() && context_->CanRead() &&
         context_->IsPasteAllowed();
}

bool ClipboardHostImpl::IsWriteAllowed() {
  return context_->IsActive() && context_->CanWrite();
}

void ClipboardHostImpl::ReadAvailableCustomAndStandardFormats(
    ReadAvailableCustomAndStandardFormatsCallback callback) {
  if (!IsPasteAllowed()) {
    std::move(callback).Run(std::vector<std::u16string>());
    return;
  }

  auto data_endpoint = context_->CreateDataEndpoint();
  ui::Clipboard::GetForCurrentThread()
      ->ReadAvailableStandardAndCustomFormatNames(
          ui::ClipboardBuffer::kCopyPaste, data_endpoint,
          base::BindOnce(
              [](std::optional<ui::DataTransferEndpoint> data_endpoint,
                 ReadAvailableCustomAndStandardFormatsCallback callback,
                 std::vector<std::u16string> format_types) {
                std::move(callback).Run(std::move(format_types));
              },
              data_endpoint, std::move(callback)));
}

void ClipboardHostImpl::ReadUnsanitizedCustomFormat(
    const std::u16string& format,
    ReadUnsanitizedCustomFormatCallback callback) {
  if (!IsPasteAllowed()) {
    std::move(callback).Run(mojo_base::BigBuffer());
    return;
  }

  // `kMaxFormatSize` includes the null terminator as well so we check if
  // the `format` size is strictly less than `kMaxFormatSize` or not.
  if (format.length() >= blink::mojom::ClipboardHost::kMaxFormatSize) {
    std::move(callback).Run(mojo_base::BigBuffer());
    return;
  }

  // Extract the custom format names and then query the web custom format
  // corresponding to the MIME type.
  std::string format_name = base::UTF16ToASCII(format);
  auto data_endpoint = context_->CreateDataEndpoint();
  ui::Clipboard::GetForCurrentThread()->ExtractCustomPlatformNames(
      ui::ClipboardBuffer::kCopyPaste, data_endpoint,
      base::BindOnce(&ClipboardHostImpl::OnExtractCustomPlatformNames,
                     weak_ptr_factory_.GetWeakPtr(), format_name, data_endpoint,
                     ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
                         ui::ClipboardBuffer::kCopyPaste),
                     std::move(callback)));
}

void ClipboardHostImpl::OnExtractCustomPlatformNames(
    const std::string& format_name,
    std::optional<ui::DataTransferEndpoint> data_endpoint,
    ui::ClipboardSequenceNumberToken seqno,
    ReadUnsanitizedCustomFormatCallback callback,
    std::map<std::string, std::string> custom_format_names) {
  std::string web_custom_format_string;
  auto it = custom_format_names.find(format_name);
  if (it != custom_format_names.end()) {
    web_custom_format_string = it->second;
  }
  if (web_custom_format_string.empty()) {
    std::move(callback).Run(mojo_base::BigBuffer());
    return;
  }

  ui::Clipboard::GetForCurrentThread()->ReadData(
      ui::ClipboardFormatType::CustomPlatformType(web_custom_format_string),
      data_endpoint,
      base::BindOnce(&ClipboardHostImpl::OnReadUnsanitizedCustomFormat,
                     weak_ptr_factory_.GetWeakPtr(), seqno,
                     std::move(callback)));
}

void ClipboardHostImpl::OnReadUnsanitizedCustomFormat(
    ui::ClipboardSequenceNumberToken seqno,
    ReadUnsanitizedCustomFormatCallback callback,
    std::string result) {
  if (result.size() >= blink::mojom::ClipboardHost::kMaxDataSize) {
    std::move(callback).Run(mojo_base::BigBuffer());
    return;
  }
  // Custom format data is opaque binary; pass empty `ClipboardPasteData`.
  // TODO(crbug.com/505366839): Update ClipboardPasteData to include custom
  // format payload to allow for deep content scanning.
  ClipboardPasteData clipboard_paste_data;
  PasteIfPolicyAllowed(
      ui::ClipboardBuffer::kCopyPaste,
      ui::ClipboardFormatType::WebCustomFormatMap(), seqno,
      std::move(clipboard_paste_data),
      base::BindOnce(
          [](std::string result, ReadUnsanitizedCustomFormatCallback callback,
             std::optional<ClipboardPasteData> clipboard_paste_data) {
            if (!clipboard_paste_data) {
              // If policy engine blocks the paste or attempts to substitute a
              // string warning, block custom format read entirely. Custom
              // formats are opaque binary objects and cannot be cleanly
              // replaced with text.
              std::move(callback).Run(mojo_base::BigBuffer());
              return;
            }

            std::move(callback).Run(
                mojo_base::BigBuffer(base::as_byte_span(result)));
          },
          std::move(result), std::move(callback)));
}

void ClipboardHostImpl::WriteUnsanitizedCustomFormat(
    const std::u16string& format,
    mojo_base::BigBuffer data) {
  if (!IsWriteAllowed()) {
    return;
  }
  // `kMaxFormatSize` & `kMaxDataSize` includes the null terminator.
  if (format.length() >= blink::mojom::ClipboardHost::kMaxFormatSize)
    return;
  if (data.size() >= blink::mojom::ClipboardHost::kMaxDataSize)
    return;

  // Defer writing to the clipboard until the policy check completes.
  // Custom format data is opaque binary; pass empty `ClipboardPasteData`.
  // TODO(crbug.com/505366839): Update ClipboardPasteData to include custom
  // format payload to allow for deep content scanning.

  size_t data_size = data.size();
  ++pending_writes_;
  GetContentClient()->browser()->IsClipboardCopyAllowedByPolicy(
      context_->CreateClipboardEndpoint(),
      {
          .size = data_size,
          .format_type = ui::ClipboardFormatType::WebCustomFormatMap(),
      },
      ClipboardPasteData(),
      base::BindOnce(&ClipboardHostImpl::OnCopyCustomFormatAllowedResult,
                     weak_ptr_factory_.GetWeakPtr(), format, std::move(data)));
}

void ClipboardHostImpl::OnCopyCustomFormatAllowedResult(
    const std::u16string& format,
    mojo_base::BigBuffer data,
    const ui::ClipboardFormatType&,
    const ClipboardPasteData&,
    std::optional<std::u16string> replacement_data) {
  CHECK_GT(pending_writes_, 0, base::NotFatalUntil::M152);
  --pending_writes_;

  context_->AddSourceDataToClipboardWriter(*clipboard_writer_);

  if (replacement_data) {
    clipboard_writer_->WriteText(std::move(*replacement_data));
  } else {
    // The `format` is mapped to user agent defined web custom format before
    // writing to the clipboard. This happens in
    // `ScopedClipboardWriter::WriteData`.
    clipboard_writer_->WriteData(format, std::move(data));
  }
  if (pending_commit_write_) {
    CommitWrite();
  }
}

void ClipboardHostImpl::PasteIfPolicyAllowed(
    ui::ClipboardBuffer clipboard_buffer,
    const ui::ClipboardFormatType& data_type,
    ui::ClipboardSequenceNumberToken seqno,
    ClipboardPasteData clipboard_paste_data,
    IsClipboardPasteAllowedCallback callback) {
  // The read was allowed for the clipboard contents identified by `seqno`, but
  // the platform read can run much later: ClipboardWin reads on a worker
  // sequence, behind any earlier reads. If the clipboard changed meanwhile,
  // `clipboard_paste_data` may hold contents written after the read was
  // allowed, e.g. copied in another application after this document lost
  // focus. There is no way to tell which contents were read, so return none.
  if (ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
          clipboard_buffer) != seqno) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  std::optional<size_t> data_size;
  if (clipboard_paste_data.file_paths.empty()) {
    data_size = clipboard_paste_data.size();
  }

  auto data_dst = context_->CreateClipboardEndpoint();
  const ui::DataTransferEndpoint* data_dst_endpoint =
      base::OptionalToPtr(data_dst.data_transfer_endpoint());

  GetSourceClipboardEndpoint(
      data_dst_endpoint, clipboard_buffer,
      base::BindOnce(&ClipboardHostImpl::OnGetSourceClipboardEndpoint,
                     weak_ptr_factory_.GetWeakPtr(), data_type,
                     std::move(clipboard_paste_data), std::move(callback),
                     data_size, seqno, std::move(data_dst)));
}

void ClipboardHostImpl::OnGetSourceClipboardEndpoint(
    const ui::ClipboardFormatType& data_type,
    ClipboardPasteData clipboard_paste_data,
    IsClipboardPasteAllowedCallback callback,
    std::optional<size_t> data_size,
    ui::ClipboardSequenceNumberToken seqno,
    ClipboardEndpoint data_dst,
    ClipboardEndpoint source) {
  context_->IsClipboardPasteAllowedByPolicy(source, data_dst,
                                            {
                                                .size = data_size,
                                                .format_type = data_type,
                                                .seqno = seqno,
                                            },
                                            std::move(clipboard_paste_data),
                                            std::move(callback));
}

void ClipboardHostImpl::OnCopyHtmlAllowedResult(
    const GURL& source_url,
    const ui::ClipboardFormatType& data_type,
    const ClipboardPasteData& data,
    std::optional<std::u16string> replacement_data) {
  CHECK_GT(pending_writes_, 0, base::NotFatalUntil::M152);
  --pending_writes_;

  context_->AddSourceDataToClipboardWriter(*clipboard_writer_);

  if (replacement_data) {
    clipboard_writer_->WriteText(std::move(*replacement_data));
  } else {
    clipboard_writer_->WriteHTML(data.html, source_url.spec());
  }
  if (pending_commit_write_) {
    CommitWrite();
  }
}

void ClipboardHostImpl::OnCopyBookmarkAllowedResult(
    const ui::ClipboardUrlInfo& url_info,
    const ui::ClipboardFormatType& data_type,
    const ClipboardPasteData& data,
    std::optional<std::u16string> replacement_data) {
  CHECK_GT(pending_writes_, 0);
  --pending_writes_;

  context_->AddSourceDataToClipboardWriter(*clipboard_writer_);

  if (replacement_data) {
    clipboard_writer_->WriteText(std::move(*replacement_data));
  } else if (!data.empty()) {
    // The policy hands back the data it was given when it allows the copy, and
    // none when it blocks the copy without a replacement.
    clipboard_writer_->WriteURL(url_info);
  }
  if (pending_commit_write_) {
    CommitWrite();
  }
}

void ClipboardHostImpl::OnCopyAllowedResult(
    const ui::ClipboardFormatType& data_type,
    const ClipboardPasteData& data,
    std::optional<std::u16string> replacement_data) {
  CHECK_GT(pending_writes_, 0, base::NotFatalUntil::M152);
  --pending_writes_;

  context_->AddSourceDataToClipboardWriter(*clipboard_writer_);

  // If `replacement_data` is empty, only one of these fields should be
  // non-empty depending on which "Write" method was called by the renderer.
  if (replacement_data) {
    // `replacement_data` having a value implies the copy was not allowed and
    // that a warning message should instead be put into the clipboard.
    clipboard_writer_->WriteText(std::move(*replacement_data));
  } else if (data_type == ui::ClipboardFormatType::PlainTextType()) {
    // This branch should be reached only after `WriteText()` is called.
    clipboard_writer_->WriteText(data.text);
  } else if (data_type == ui::ClipboardFormatType::SvgType()) {
    // This branch should be reached only after `WriteSvg()` is called.
    clipboard_writer_->WriteSvg(data.svg);
  } else if (data_type == ui::ClipboardFormatType::BitmapType()) {
    // This branch should be reached only after `WriteImage()` is called.
    clipboard_writer_->WriteImage(data.bitmap);
  } else if (data_type == ui::ClipboardFormatType::DataTransferCustomType()) {
    // This branch should be reached only after `WriteCustomData()` is called.
    base::Pickle pickle;
    ui::WriteCustomDataToPickle(data.custom_data, &pickle);
    clipboard_writer_->WritePickledData(
        pickle, ui::ClipboardFormatType::DataTransferCustomType());
  } else {
    NOTREACHED();
  }

  if (pending_commit_write_) {
    CommitWrite();
  }

  // Notify the observer that the write was committed to the clipboard. We do
  // this only for text copies but it can be extended to other types if needed.
  if (!replacement_data &&
      data_type == ui::ClipboardFormatType::PlainTextType()) {
    context_->OnTextCopiedToClipboard(data.text);
  }
}

void ClipboardHostImpl::ResetClipboardWriter() {
  auto data_endpoint = context_->CreateDataEndpoint();
  std::unique_ptr<ui::DataTransferEndpoint> data_endpoint_ptr;
  if (data_endpoint) {
    data_endpoint_ptr =
        std::make_unique<ui::DataTransferEndpoint>(std::move(*data_endpoint));
  }
  clipboard_writer_ = std::make_unique<ui::ScopedClipboardWriter>(
      ui::ClipboardBuffer::kCopyPaste, std::move(data_endpoint_ptr));
}

bool ClipboardHostImpl::CanSendClipboardChangeNotification() const {
  return listening_to_clipboard_ && clipboard_listener_ &&
         context_->CanObserveChanges();
}

void ClipboardHostImpl::OnClipboardDataChanged() {
  if (!CanSendClipboardChangeNotification()) {
    return;
  }

  auto change_id = GetSequenceNumberImpl(ui::ClipboardBuffer::kCopyPaste);
  if (change_id == last_change_id_) {
    // We already sent an event with this change ID.
    return;
  }

  auto data_endpoint = context_->CreateDataEndpoint();
  ui::Clipboard::GetForCurrentThread()->ReadAvailableTypes(
      ui::ClipboardBuffer::kCopyPaste, data_endpoint,
      base::BindOnce(&ClipboardHostImpl::OnReadAvailableTypesForUpdate,
                     weak_ptr_factory_.GetWeakPtr(), change_id));
}

void ClipboardHostImpl::OnReadAvailableTypesForUpdate(
    absl::uint128 change_id,
    std::vector<std::u16string> types) {
  // These are re-checked because ReadAvailableTypes() is asynchronous: the
  // listener may have disconnected, or the document may have become inactive,
  // while the read was in flight.
  if (!CanSendClipboardChangeNotification()) {
    return;
  }

  if (change_id != GetSequenceNumberImpl(ui::ClipboardBuffer::kCopyPaste)) {
    // Clipboard changed meanwhile. There will be another notification anyway,
    // no need to retry here.
    return;
  }

  // Static list of allowed standard MIME types
  // https://w3c.github.io/clipboard-apis/#mandatory-data-types-x
  static constexpr auto kAllowedTypes =
      base::MakeFixedFlatSet<std::u16string_view>({
          ui::kMimeTypePng16,
          ui::kMimeTypeHtml16,
          ui::kMimeTypePlainText16,
      });
  std::erase_if(types, [](const std::u16string& type) {
    return !kAllowedTypes.contains(type);
  });
  std::vector<std::u16string> filtered_types =
      base::flat_set<std::u16string>(std::move(types)).extract();

  clipboard_listener_->OnClipboardDataChanged(
      filtered_types, last_change_id_.emplace(change_id));
}

void ClipboardHostImpl::ExtractText(
    ui::ClipboardBuffer clipboard_buffer,
    std::optional<ui::DataTransferEndpoint> data_dst,
    base::OnceCallback<void(std::u16string)> callback) {
  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  clipboard->GetAllAvailableFormats(
      clipboard_buffer, data_dst,
      base::BindOnce(
          [](ui::Clipboard* clipboard, ui::ClipboardBuffer clipboard_buffer,
             std::optional<ui::DataTransferEndpoint> data_dst,
             base::OnceCallback<void(std::u16string)> callback,
             base::flat_set<ui::ClipboardFormatType> formats) {
            if (formats.contains(ui::ClipboardFormatType::PlainTextType())) {
              clipboard->ReadText(clipboard_buffer, data_dst,
                                  std::move(callback));
              return;
            }
#if BUILDFLAG(IS_WIN)
            if (formats.contains(ui::ClipboardFormatType::PlainTextAType())) {
              clipboard->ReadAsciiText(
                  clipboard_buffer, data_dst,
                  base::BindOnce(
                      [](base::OnceCallback<void(std::u16string)> callback,
                         std::string ascii) {
                        std::move(callback).Run(base::ASCIIToUTF16(ascii));
                      },
                      std::move(callback)));
              return;
            }
#endif
            std::move(callback).Run(std::u16string());
          },
          clipboard, clipboard_buffer, data_dst, std::move(callback)));
}

void ClipboardHostImpl::RegisterClipboardListener(
    mojo::PendingRemote<blink::mojom::ClipboardListener> listener) {
  if (!context_->IsActive() || !context_->CanObserveChanges()) {
    return;
  }
  // Replace the current listener with the new one
  clipboard_listener_.reset();
  clipboard_listener_.Bind(std::move(listener));

  // Set up connection error handler to stop observing when connection is closed
  clipboard_listener_.set_disconnect_handler(
      base::BindOnce(&ClipboardHostImpl::StopObservingClipboard,
                     weak_ptr_factory_.GetWeakPtr()));

  // Start listening for clipboard changes if not already doing so
  if (!listening_to_clipboard_) {
    ui::ClipboardMonitor::GetInstance()->AddObserver(this);
    listening_to_clipboard_ = true;
  }
}

void ClipboardHostImpl::StopObservingClipboard() {
  if (listening_to_clipboard_) {
    ui::ClipboardMonitor::GetInstance()->RemoveObserver(this);
    listening_to_clipboard_ = false;
  }
  clipboard_listener_.reset();
}

}  // namespace content

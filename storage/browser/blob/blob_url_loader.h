// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef STORAGE_BROWSER_BLOB_BLOB_URL_LOADER_H_
#define STORAGE_BROWSER_BLOB_BLOB_URL_LOADER_H_

#include <cstdint>
#include <optional>
#include <string>

#include "base/component_export.h"
#include "base/memory/weak_ptr.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "net/base/net_errors.h"
#include "net/http/http_byte_range.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "third_party/blink/public/mojom/blob/blob.mojom.h"

namespace network {
struct ResourceRequest;
}

namespace storage {
// Handles a request for a blob: URL. Owned by its self-owned URLLoader
// receiver, which closes when the read finishes or the client disconnects.
class COMPONENT_EXPORT(STORAGE_BROWSER) BlobURLLoader
    : public network::mojom::URLLoader,
      public blink::mojom::BlobReaderClient {
 public:
  static void CreateAndStart(
      mojo::PendingReceiver<network::mojom::URLLoader> url_loader_receiver,
      const network::ResourceRequest& request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      mojo::PendingRemote<blink::mojom::Blob> blob);

  BlobURLLoader(const BlobURLLoader&) = delete;
  BlobURLLoader& operator=(const BlobURLLoader&) = delete;

  ~BlobURLLoader() override;

 private:
  BlobURLLoader(mojo::PendingRemote<network::mojom::URLLoaderClient> client,
                mojo::PendingRemote<blink::mojom::Blob> blob);

  void Start(const std::string& method, const net::HttpRequestHeaders& headers);
  void OnBlobDisconnected();
  void OnGotMetadata(blink::mojom::BlobMetadataPtr metadata);
  void Complete(net::Error error_code, uint64_t total_written_bytes);

  // network::mojom::URLLoader implementation:
  void FollowRedirect(
      network::HttpRequestHeadersUpdateParams headers_update_params,
      const std::optional<GURL>& new_url) override;
  void SetPriority(net::RequestPriority priority,
                   int32_t intra_priority_value) override {}

  // blink::mojom::BlobReaderClient implementation:
  void OnCalculatedSize(uint64_t total_size, uint64_t content_size) override;
  void OnComplete(int32_t error_code, uint64_t total_written_bytes) override;

  mojo::SelfOwnedReceiverRef<network::mojom::URLLoader> receiver_;
  mojo::Remote<network::mojom::URLLoaderClient> client_;
  mojo::Remote<blink::mojom::Blob> blob_;
  mojo::Receiver<blink::mojom::BlobReaderClient> blob_reader_client_receiver_{
      this};

  std::optional<net::HttpByteRange> byte_range_;

  std::optional<uint64_t> content_size_;
  std::optional<uint64_t> range_total_size_;
  std::string content_type_;

  mojo::ScopedDataPipeConsumerHandle response_body_consumer_handle_;

  base::WeakPtrFactory<BlobURLLoader> weak_factory_{this};
};

}  // namespace storage

#endif  // STORAGE_BROWSER_BLOB_BLOB_URL_LOADER_H_

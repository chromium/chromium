// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/viz/public/cpp/compositing/copy_output_result_mojom_traits.h"

#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "gpu/command_buffer/client/client_shared_image.h"
#include "mojo/public/cpp/bindings/optional_as_pointer.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"

namespace {

// This class retains the ReleaseCallback of the CopyOutputResult that is being
// sent over mojo. A PendingRemote<TextureReleaser> that talks to this impl
// object will be sent over mojo instead of the release_callback_ (which is not
// serializable). Once the client calls Release, the release_callback_ will be
// called. An object of this class will remain alive until the MessagePipe
// attached to it goes away (i.e. SelfOwnedReceiver is used).
class TextureReleaserImpl : public viz::mojom::TextureReleaser {
 public:
  TextureReleaserImpl(scoped_refptr<gpu::ClientSharedImage> shared_image,
                      viz::ReleaseCallback release_callback)
      : shared_image_(std::move(shared_image)),
        release_callback_(std::move(release_callback)) {
    CHECK(shared_image_);
  }

  // mojom::TextureReleaser implementation:
  void Release(gpu::SharedImageExportResult export_result,
               bool is_lost) override {
    gpu::SyncToken sync_token =
        shared_image_->EndExport(std::move(export_result));
    shared_image_.reset();
    std::move(release_callback_).Run(sync_token, is_lost);
  }

 private:
  scoped_refptr<gpu::ClientSharedImage> shared_image_;
  viz::ReleaseCallback release_callback_;
};

void Release(mojo::PendingRemote<viz::mojom::TextureReleaser> pending_remote,
             scoped_refptr<gpu::ClientSharedImage> shared_image,
             const gpu::SyncToken& sync_token,
             bool is_lost) {
  // By default Mojo binds to the current task runner. If there is not one, such
  // as during test teardown, then there is no point in making the Remote. That
  // could lead to crashes.
  if (!base::SequencedTaskRunner::HasCurrentDefault()) {
    return;
  }
  mojo::Remote<viz::mojom::TextureReleaser> remote(std::move(pending_remote));
  remote->Release(shared_image->EndImport(sync_token), is_lost);
}

}  // namespace

namespace mojo {

// static
viz::mojom::CopyOutputResultFormat
EnumTraits<viz::mojom::CopyOutputResultFormat, viz::CopyOutputResult::Format>::
    ToMojom(viz::CopyOutputResult::Format format) {
  switch (format) {
    case viz::CopyOutputResult::Format::RGBA:
      return viz::mojom::CopyOutputResultFormat::RGBA;
    case viz::CopyOutputResult::Format::RGBAF16:
    case viz::CopyOutputResult::Format::I420_PLANES:
    case viz::CopyOutputResult::Format::NV12:
      break;  // Not intended for transport across service boundaries.
  }
  NOTREACHED();
}

// static
viz::CopyOutputResult::Format
EnumTraits<viz::mojom::CopyOutputResultFormat, viz::CopyOutputResult::Format>::
    FromMojom(viz::mojom::CopyOutputResultFormat input) {
  switch (input) {
    case viz::mojom::CopyOutputResultFormat::RGBA:
      return viz::CopyOutputResult::Format::RGBA;
  }
  NOTREACHED();
}

// static
viz::mojom::CopyOutputResultDestination
EnumTraits<viz::mojom::CopyOutputResultDestination,
           viz::CopyOutputResult::Destination>::
    ToMojom(viz::CopyOutputResult::Destination destination) {
  switch (destination) {
    case viz::CopyOutputResult::Destination::kSystemMemory:
      return viz::mojom::CopyOutputResultDestination::kSystemMemory;
    case viz::CopyOutputResult::Destination::kSharedImage:
      return viz::mojom::CopyOutputResultDestination::kSharedImage;
  }
}

// static
viz::CopyOutputResult::Destination
EnumTraits<viz::mojom::CopyOutputResultDestination,
           viz::CopyOutputResult::Destination>::
    FromMojom(viz::mojom::CopyOutputResultDestination input) {
  switch (input) {
    case viz::mojom::CopyOutputResultDestination::kSystemMemory:
      return viz::CopyOutputResult::Destination::kSystemMemory;
    case viz::mojom::CopyOutputResultDestination::kSharedImage:
      return viz::CopyOutputResult::Destination::kSharedImage;
  }
  NOTREACHED();
}

// static
viz::mojom::CopyOutputResultError EnumTraits<
    viz::mojom::CopyOutputResultError,
    viz::CopyOutputResult::Error>::ToMojom(viz::CopyOutputResult::Error error) {
  switch (error) {
    case viz::CopyOutputResult::Error::kNone:
      return viz::mojom::CopyOutputResultError::kNone;
    case viz::CopyOutputResult::Error::kUnknown:
      return viz::mojom::CopyOutputResultError::kUnknown;
    case viz::CopyOutputResult::Error::kTimeout:
      return viz::mojom::CopyOutputResultError::kTimeout;
    case viz::CopyOutputResult::Error::kEmbeddingTokenChanged:
      return viz::mojom::CopyOutputResultError::kEmbeddingTokenChanged;
    case viz::CopyOutputResult::Error::kSurfaceDestroyed:
      return viz::mojom::CopyOutputResultError::kSurfaceDestroyed;
    case viz::CopyOutputResult::Error::kSurfaceNotFound:
      return viz::mojom::CopyOutputResultError::kSurfaceNotFound;
    case viz::CopyOutputResult::Error::kNoActiveFrame:
      return viz::mojom::CopyOutputResultError::kNoActiveFrame;
  }
}

// static
viz::CopyOutputResult::Error
EnumTraits<viz::mojom::CopyOutputResultError, viz::CopyOutputResult::Error>::
    FromMojom(viz::mojom::CopyOutputResultError input) {
  switch (input) {
    case viz::mojom::CopyOutputResultError::kNone:
      return viz::CopyOutputResult::Error::kNone;
    case viz::mojom::CopyOutputResultError::kUnknown:
      return viz::CopyOutputResult::Error::kUnknown;
    case viz::mojom::CopyOutputResultError::kTimeout:
      return viz::CopyOutputResult::Error::kTimeout;
    case viz::mojom::CopyOutputResultError::kEmbeddingTokenChanged:
      return viz::CopyOutputResult::Error::kEmbeddingTokenChanged;
    case viz::mojom::CopyOutputResultError::kSurfaceDestroyed:
      return viz::CopyOutputResult::Error::kSurfaceDestroyed;
    case viz::mojom::CopyOutputResultError::kSurfaceNotFound:
      return viz::CopyOutputResult::Error::kSurfaceNotFound;
    case viz::mojom::CopyOutputResultError::kNoActiveFrame:
      return viz::CopyOutputResult::Error::kNoActiveFrame;
  }
  NOTREACHED();
}

// static
viz::CopyOutputResult::Format
StructTraits<viz::mojom::CopyOutputResultDataView,
             std::unique_ptr<viz::CopyOutputResult>>::
    format(const std::unique_ptr<viz::CopyOutputResult>& result) {
  return result->format();
}

// static
viz::CopyOutputResult::Destination
StructTraits<viz::mojom::CopyOutputResultDataView,
             std::unique_ptr<viz::CopyOutputResult>>::
    destination(const std::unique_ptr<viz::CopyOutputResult>& result) {
  return result->destination();
}

// static
const gfx::Rect& StructTraits<viz::mojom::CopyOutputResultDataView,
                              std::unique_ptr<viz::CopyOutputResult>>::
    rect(const std::unique_ptr<viz::CopyOutputResult>& result) {
  return result->rect();
}

// static
viz::CopyOutputResult::Error
StructTraits<viz::mojom::CopyOutputResultDataView,
             std::unique_ptr<viz::CopyOutputResult>>::
    error(const std::unique_ptr<viz::CopyOutputResult>& result) {
  return result->error();
}

// static
std::optional<viz::CopyOutputResult::ScopedSkBitmap>
StructTraits<viz::mojom::CopyOutputResultDataView,
             std::unique_ptr<viz::CopyOutputResult>>::
    bitmap(const std::unique_ptr<viz::CopyOutputResult>& result) {
  if (result->destination() !=
      viz::CopyOutputResult::Destination::kSystemMemory) {
    return std::nullopt;
  }
  auto scoped_bitmap = result->ScopedAccessSkBitmap();
  if (!scoped_bitmap.bitmap().readyToDraw()) {
    // During shutdown or switching to background on Android, Chrome will
    // release GPU context, it will release mapped GPU memory which is used
    // in SkBitmap, in that case, a null bitmap will be sent.
    return std::nullopt;
  }
  return scoped_bitmap;
}

// static
mojo::OptionalAsPointer<const gpu::Mailbox>
StructTraits<viz::mojom::CopyOutputResultDataView,
             std::unique_ptr<viz::CopyOutputResult>>::
    mailbox(const std::unique_ptr<viz::CopyOutputResult>& result) {
  if (result->destination() !=
          viz::CopyOutputResult::Destination::kSharedImage ||
      result->IsEmpty()) {
    return nullptr;
  }

  // Only RGBA can travel across process boundaries.
  DCHECK_EQ(result->format(), viz::CopyOutputResult::Format::RGBA);
  return mojo::OptionalAsPointer(&result->GetSharedImage()->mailbox());
}

// static
mojo::OptionalAsPointer<const gfx::ColorSpace>
StructTraits<viz::mojom::CopyOutputResultDataView,
             std::unique_ptr<viz::CopyOutputResult>>::
    color_space(const std::unique_ptr<viz::CopyOutputResult>& result) {
  if (result->destination() !=
          viz::CopyOutputResult::Destination::kSharedImage ||
      result->IsEmpty()) {
    return nullptr;
  }
  return mojo::OptionalAsPointer(&result->GetSharedImage()->color_space());
}

// static
mojo::PendingRemote<viz::mojom::TextureReleaser>
StructTraits<viz::mojom::CopyOutputResultDataView,
             std::unique_ptr<viz::CopyOutputResult>>::
    releaser(const std::unique_ptr<viz::CopyOutputResult>& result) {
  if (result->destination() !=
      viz::CopyOutputResult::Destination::kSharedImage) {
    return mojo::NullRemote();
  }

  // Only RGBA can travel across process boundaries, in which case there will be
  // at most one release callback set in the |result|:
  DCHECK_EQ(result->format(), viz::CopyOutputResult::Format::RGBA);
  viz::ReleaseCallback release_callback = result->TakeSharedImageOwnership();
  if (release_callback.is_null()) {
    return mojo::NullRemote();
  }

  mojo::PendingRemote<viz::mojom::TextureReleaser> releaser;
  MakeSelfOwnedReceiver(
      std::make_unique<TextureReleaserImpl>(result->GetSharedImage(),
                                            std::move(release_callback)),
      releaser.InitWithNewPipeAndPassReceiver());
  return releaser;
}

// static
const viz::TrackedElementRects&
StructTraits<viz::mojom::CopyOutputResultDataView,
             std::unique_ptr<viz::CopyOutputResult>>::
    tracked_element_rects(
        const std::unique_ptr<viz::CopyOutputResult>& result) {
  return result->GetTrackedElementRects();
}

// static
bool StructTraits<viz::mojom::CopyOutputResultDataView,
                  std::unique_ptr<viz::CopyOutputResult>>::
    Read(viz::mojom::CopyOutputResultDataView data,
         std::unique_ptr<viz::CopyOutputResult>* out_p) {
  // First read into local variables, and then instantiate an appropriate
  // implementation of viz::CopyOutputResult.
  viz::CopyOutputResult::Format format;
  viz::CopyOutputResult::Destination destination;
  viz::CopyOutputResult::Error error;
  gfx::Rect rect;

  if (!data.ReadFormat(&format) || !data.ReadDestination(&destination) ||
      !data.ReadRect(&rect) || !data.ReadError(&error)) {
    return false;
  }

  if (rect.IsEmpty()) {
    // An empty rect implies an empty result.
    *out_p =
        std::make_unique<viz::CopyOutputResult>(format, destination, error);
    return true;
  } else if (error != viz::CopyOutputResult::Error::kNone) {
    // If we have an error code that isn't kNone, the rect should be empty.
    return false;
  }

  switch (format) {
    case viz::CopyOutputResult::Format::RGBA:
      switch (destination) {
        case viz::CopyOutputResult::Destination::kSystemMemory: {
          std::optional<SkBitmap> bitmap_opt;
          if (!data.ReadBitmap(&bitmap_opt)) {
            return false;
          }
          if (!bitmap_opt) {
            // During shutdown or switching to background on Android, Chrome
            // will release GPU context, it will release mapped GPU memory which
            // is used in SkBitmap, in that case, the sender will send a null
            // bitmap. So we should consider the copy output result is empty.
            *out_p = std::make_unique<viz::CopyOutputResult>(
                format, destination, error);
            return true;
          }
          if (!bitmap_opt->readyToDraw()) {
            return false;
          }

          viz::TrackedElementRects tracked_element_rects;
          if (!data.ReadTrackedElementRects(&tracked_element_rects)) {
            return false;
          }

          *out_p = std::make_unique<viz::CopyOutputSkBitmapResult>(
              rect, std::move(*bitmap_opt));
          (*out_p)->SetTrackedElementRects(std::move(tracked_element_rects));
          return true;
        }

        case viz::CopyOutputResult::Destination::kSharedImage: {
          std::optional<gpu::Mailbox> mailbox;
          if (!data.ReadMailbox(&mailbox) || !mailbox) {
            return false;
          }
          std::optional<gfx::ColorSpace> color_space;
          if (!data.ReadColorSpace(&color_space) || !color_space) {
            return false;
          }

          if (mailbox->IsZero()) {
            // Returns an empty result.
            *out_p = std::make_unique<viz::CopyOutputResult>(
                format, destination, error);
            return true;
          }

          scoped_refptr<gpu::ClientSharedImage> shared_image =
              viz::CopyOutputSharedImageResult::CreateUnownedSharedImage(
                  viz::CopyOutputResult::Format::RGBA, rect.size(), *mailbox,
                  *color_space, "ReadStructTraits");

          viz::ReleaseCallback release_callback;
          auto releaser = data.TakeReleaser<
              mojo::PendingRemote<viz::mojom::TextureReleaser>>();
          // The releaser might be empty if the request included a blit request.
          if (releaser) {
            // Returns a result with a ReleaseCallback that will return here and
            // proxy the callback over mojo to the CopyOutputResult's origin via
            // a mojo::Remote<viz::mojom::TextureReleaser> remote. The same
            // `shared_image` that is handed to the client is bound, so that the
            // SyncTokens it tracks can be sent back to the origin.
            release_callback =
                base::BindOnce(&Release, std::move(releaser), shared_image);
          }

          *out_p = std::make_unique<viz::CopyOutputSharedImageResult>(
              viz::CopyOutputResult::Format::RGBA, rect,
              std::move(shared_image), std::move(release_callback));
          return true;
        }
      }

    case viz::CopyOutputResult::Format::RGBAF16:
    case viz::CopyOutputResult::Format::I420_PLANES:
    case viz::CopyOutputResult::Format::NV12:
      break;  // Not intended for transport across service boundaries.
  }

  NOTREACHED();
}

}  // namespace mojo

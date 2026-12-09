// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_INDIGO_INDIGO_IMAGE_REPLACEMENT_MANAGER_H_
#define CHROME_BROWSER_INDIGO_INDIGO_IMAGE_REPLACEMENT_MANAGER_H_

#include <array>
#include <optional>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/compiler_specific.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/token.h"
#include "base/types/expected.h"
#include "base/types/id_type.h"
#include "base/types/pass_key.h"
#include "chrome/browser/indigo/api_client.h"
#include "chrome/browser/indigo/indigo_image_replacement.h"
#include "content/public/browser/page_user_data.h"
#include "crypto/sha2.h"
#include "mojo/public/cpp/bindings/associated_receiver_set.h"
#include "mojo/public/cpp/bindings/pending_associated_remote.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/blink/public/mojom/image_replacement/image_replacement.mojom.h"
#include "ui/gfx/geometry/quad_f.h"
#include "ui/gfx/geometry/rect.h"
#include "url/gurl.h"

class SkBitmap;

namespace content {
class Page;
class RenderFrameHost;
}  // namespace content

namespace indigo {

class IndigoPageActionController;
enum class ResetType;
enum class IndigoTransformationResult;

// An identifier used to group a set of related (primary and non-primary)
// image replacements. This ID is currently shared with the Indigo component
// extension and is used to filter events.
using InvocationId = base::IdType32<class InvocationIdTag>;

// Manages a group of related ImageReplacements created by the content script
// run by IndigoAgent. The manager uses the "primary" ImageReplacement's
// original image's bytes to generate the replacement image. The replacement
// image is then shared with all active ImageReplacements. There can only be
// one "primary" ImageReplacement registered at any given time.
//
// All non-primary image replacements are ignored (and dropped) until the first
// primary image replacement is registered. If the primary disconnects before
// sending its original image, or no target replacement remains while a
// generation is in flight, all replacements are reset and the manager goes
// back to waiting for the next primary image replacement. Only the primary is
// a target, unless `kIndigoToolbarFollowsReplacedImage` is enabled, in which
// case any live replacement is. When a subsequent primary replacement is
// registered, the previous replacements are disconnected before processing
// the new primary replacement.
class IndigoImageReplacementManager
    : public content::PageUserData<IndigoImageReplacementManager>,
      public blink::mojom::ImageReplacementHost {
 public:
  ~IndigoImageReplacementManager() override;

  IndigoImageReplacementManager(const IndigoImageReplacementManager&) = delete;
  IndigoImageReplacementManager& operator=(
      const IndigoImageReplacementManager&) = delete;

  void RegisterImageReplacement(
      mojo::PendingAssociatedRemote<blink::mojom::ImageReplacement>
          image_replacement,
      bool is_primary);
  IndigoImageReplacement* GetImageReplacementForFrame(
      const content::RenderFrameHost& rfh);

  // Produces an SkBitmap suitable for export (e.g. copying to clipboard) from
  // the replacement image hosted in `rfh`. Decodes the replacement image
  // asynchronously in an isolated utility process. Runs `callback` with the
  // decoded bitmap, or an empty SkBitmap on error.
  void GetReplacementImageForExport(
      const content::RenderFrameHost& rfh,
      base::OnceCallback<void(const SkBitmap&)> callback);
  // Resets all image replacements owned and managed by this class.
  void ResetAllReplacements(base::PassKey<IndigoPageActionController>);
  // Returns true if a new generate request is sent, false otherwise.
  // Note: This does not wait for the request to complete.
  bool RegenerateImage();
  const GURL& generated_image_url() const { return generated_image_url_; }

  // Returns true if the cache holds a generated image output that can be reused
  // later if the same product image is used.
  bool HasCachedImage() const;

  // Drops the cached generated image output (e.g., if a new one is requested or
  // the user photo is known to have changed), but does not affect the currently
  // rendered replacement image.
  void ClearCachedImage();

  std::optional<base::Token> GetPrimaryTrackedElementId() const;
  // Returns the tracked element ids of all live replacements.
  absl::flat_hash_set<base::Token> GetTrackedReplacementIds() const;
  std::optional<InvocationId> active_invocation_id() const {
    return active_invocation_id_;
  }

  base::OneShotTimer& cache_expiration_timer_for_testing() {
    return cache_expiration_timer_;
  }

  // blink::mojom::ImageReplacementHost implementation:
  void ReplacementFrameAttached(
      const blink::LocalFrameToken& replacement_frame_token,
      blink::mojom::ReplacementDataPtr replacement_data) override;

 private:
  friend class content::PageUserData<IndigoImageReplacementManager>;
  PAGE_USER_DATA_KEY_DECL();

  enum class State {
    // No active invocation.
    kIdle,
    // A primary registered but hasn't sent its original image yet.
    kWaitingForPrimary,
    // A generate request is in flight.
    kGenerating,
    // The generated image is available to replacements.
    kImageReady,
  };

  explicit IndigoImageReplacementManager(content::Page& page);

  IndigoPageActionController* GetIndigoPageActionController();

  // Returns whether a live replacement can receive a generated image: the
  // primary, or with `kIndigoToolbarFollowsReplacedImage` any replacement.
  bool HasTargetReplacement() const;
  void GenerateReplacementImage();
  void OnReplacementImageGenerated(
      base::expected<GeneratedImage, GenerateImageError> result);
  void NotifyReplacementsReady(bool is_cache_hit);
  void CancelActiveRequest();
  void OnReceiverDisconnected();
  void ResetState();
  void OnReplacementDisconnected(bool is_primary);
  // Reports a bad message from the current receiver and handles it like a
  // disconnect, since `ReportBadMessage()` doesn't run the disconnect handler.
  NOT_TAIL_CALLED void ReportBadMessage(std::string_view error);
  void Reset(ResetType reset_type);
  void ShowErrorToast(IndigoTransformationResult result);

  // Called when the user deletes or replaces their uploaded photo anywhere in
  // the profile, so that any cached or in-flight generated image output is
  // dropped without disturbing active on-screen looks.
  void OnPhotoChanged();

  void RecordImageDisplayed();

  mojo::AssociatedReceiverSet<blink::mojom::ImageReplacementHost,
                              IndigoImageReplacement>
      receivers_;
  // Only set while the primary replacement is connected.
  std::optional<mojo::ReceiverId> primary_receiver_id_;
  State state_ = State::kIdle;
  std::optional<std::array<uint8_t, crypto::kSHA256Length>>
      cached_input_image_hash_;
  GURL generated_image_url_;
  base::OneShotTimer cache_expiration_timer_;
  std::vector<uint8_t> primary_original_image_webp_bytes_;
  std::optional<InvocationId> active_invocation_id_;
  base::OnceClosure cancel_active_request_;
  base::CallbackListSubscription photo_changed_subscription_;
  bool photo_changed_since_last_generate_ = false;
  base::TimeTicks generate_start_time_;
  // This WeakPtr factory is specifically used when creating a callback when
  // starting a generate request. Prefer using `weak_ptr_factory_` for other
  // purposes.
  base::WeakPtrFactory<IndigoImageReplacementManager>
      generate_weak_ptr_factory_{this};
  base::WeakPtrFactory<IndigoImageReplacementManager> weak_ptr_factory_{this};
};

}  // namespace indigo

#endif  // CHROME_BROWSER_INDIGO_INDIGO_IMAGE_REPLACEMENT_MANAGER_H_

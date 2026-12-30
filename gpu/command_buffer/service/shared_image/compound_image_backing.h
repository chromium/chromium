// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GPU_COMMAND_BUFFER_SERVICE_SHARED_IMAGE_COMPOUND_IMAGE_BACKING_H_
#define GPU_COMMAND_BUFFER_SERVICE_SHARED_IMAGE_COMPOUND_IMAGE_BACKING_H_

#include <vector>

#include "base/containers/enum_set.h"
#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/thread_annotations.h"
#include "gpu/command_buffer/common/mailbox.h"
#include "gpu/command_buffer/common/shared_image_info.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/command_buffer/service/memory_tracking.h"
#include "gpu/command_buffer/service/shared_image/shared_image_backing.h"
#include "gpu/command_buffer/service/shared_image/shared_image_factory.h"
#include "gpu/command_buffer/service/shared_image/shared_image_manager.h"
#include "gpu/command_buffer/service/shared_image/shared_image_representation.h"
#include "gpu/gpu_gles2_export.h"
#include "gpu/ipc/common/surface_handle.h"
#include "ui/gfx/color_space.h"
#include "ui/gfx/geometry/size.h"

namespace gpu {

class D3DImageBackingFactoryTest;
class SharedImageBackingFactory;
class SharedImageCopyManager;
class SharedImageFactory;
class SharedImageFactoryRef;

namespace gles2 {
class GLES2DecoderPassthroughCompoundImageTest;
}  // namespace gles2

// TODO(kylechar): Merge with OzoneImageBacking::AccessStream enum.
//
// LINT.IfChange(SharedImageAccessStream)
enum class SharedImageAccessStream {
  kSkia,
  kOverlay,
  kGL,
  kDawn,
  kDawnBuffer,
  kMemory,
  kVaapi,
  kWebNNTensor,
  kVulkan,
  kExternal,
  kMaxValue = kExternal
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/gpu/enums.xml:SharedImageAccessStream)

GPU_GLES2_EXPORT std::ostream& operator<<(
    std::ostream& os,
    SharedImageAccessStream access_stream);

// Used to represent what access streams a backing can be used for.
using AccessStreamSet = base::EnumSet<SharedImageAccessStream,
                                      SharedImageAccessStream::kSkia,
                                      SharedImageAccessStream::kMaxValue>;

// A CompoundImageBacking is a specialized container that manages one or more
// underlying SharedImageBacking instances of different types. It serves as a
// bridge to allow a single SharedImage to be backed by multiple memory types
// (e.g., CPU memory and GPU memory OR multiple GPU memory) and provides the
// necessary interoperability (interop) to synchronize data between them as
// usage requirements change.
//
// ----------------------------------
// Core Architecture and Interop
// ----------------------------------
//
// Initial Creation: It creates one or more backings during initial setup based
// on the provided SharedImageUsageSet.
//
// Dynamic GPU Allocation & Data Sync: If a client requests a new usage that
// the current backings cannot satisfy, CompoundImageBacking can create a new
// GPU backing at runtime. Upon creation, the latest data from the existing
// backings is efficiently and automatically copied to this new backing to
// ensure continuity.
//
// Automated Interop: The container manages the lifecycle and data consistency
// between its members. If a client writes to one backing (e.g., CPU) and later
// requires a different representation (e.g., GPU), the CompoundImageBacking
// handles the synchronization logic internally.
//
// Dynamic Management: To optimize memory, backings can be deleted dynamically
// based on usage and memory pressure, provided that at least one backing
// remains active at all times.
//
// ---------------------------------------
// Critical Constraints and Assumptions
// ---------------------------------------
//
// Shared Memory Limit: A CompoundImageBacking can never have more than one
// SharedMemoryImageBacking.
//
// Mappable Backing Placement: Any type of mappable backing (including
// SharedMemoryImageBacking) must be created during the initial setup and is
// never allocated dynamically. These are strictly stored as the first element
// (elements_[0]).
// TODO(crbug.com/471036798): Add CHECK to ensure that mappable backings are
// never created dynamically.
//
// Persistence: The container must always maintain at least one backing to
// ensure the SharedImage remains valid during dynamic memory adjustments.
//
// Memory Upload Requirements: When combining a shared memory backing with a
// hardware-based GPU backing:
// 1.The GPU backing must implement UploadFromMemory() and ReadbackToMemory() to
// copy to/from shared memory backing.
// 2.The GPU backing must not have its own separate shared memory segment, as it
// relies on the primary shared memory backing for data transfers.
//
// ---------------------------------------
// Thread Safety and Multi-threading
// ---------------------------------------
//
// CompoundImageBacking serves as a thread-safe container when multi-threaded
// access is required (e.g., in DrDC or WebView environments).
//
// 1. Requirement Detection: Thread safety is no longer solely determined based
// on initial shared image usage. Evolution of CSI to a dynamic-CSI have relaxed
// the requirements for clients to specify all shared image usages during
// creation time. Hence capturing the thread safety requirements based on
// initial usage set is no longer enough. The backing automatically determines
// its thread safety requirement during creation by consulting both client usage
// flags and global environmental flags (DrDC/WebView) provided by the factory.
//
// 2. Container Protection: If created as thread-safe, it enables an internal
// lock (via the base class) that protects its metadata, such as the
// |elements_| vector, from concurrent access during Produce*() calls.
//
// 3. Underlying Backings thread safety: The underlying backings/elements
// themselves may or may not be thread-safe. When the container is thread-safe
// (e.g. for DrDC or WebView), any dynamically allocated backing that is not
// thread-safe is treated as "transient." It is owned by the representation and
// destroyed after use, rather than being added to the container's permanent
// elements. This ensures that non-thread-safe backings are never accessed
// concurrently across threads. Upon completion of access, any writes to a
// transient backing are synchronized back to the container's permanent
// backings. Note that indiscriminately making all backings thread-safe
// (especially for internal images like Render Passes) could lead to performance
// regressions, so this transient approach provides safety without unnecessary
// overhead.
//
// 4. Shared memory with GPU usage shared between threads: when the GPU usage
// of a shared memory backing is shared between threads (e.g. DISPLAY_* under
// DrDC), its GPU backing is created thread-safe, and at creation time on the
// GPU main thread rather than lazily, since backing factories can't be used on
// the display compositor thread. CPU uploads and readbacks between the shared
// memory backing and the GPU backing run under this container's lock on the
// accessing thread; the GPU backing uses that thread's context.
class GPU_GLES2_EXPORT CompoundImageBacking
    : public ClearTrackingSharedImageBacking {
 public:
  using CreateBackingCallback =
      base::OnceCallback<void(std::unique_ptr<SharedImageBacking>&)>;

  // Creates a CompoundImageBacking that wraps or allocates the appropriate
  // underlying backing(s) provided by `shared_image_factory`.
  static std::unique_ptr<SharedImageBacking> Create(
      SharedImageFactory* shared_image_factory,
      const Mailbox& mailbox,
      const SharedImageInfo& si_info,
      SurfaceHandle surface_handle);

  static std::unique_ptr<SharedImageBacking> Create(
      SharedImageFactory* shared_image_factory,
      const Mailbox& mailbox,
      const SharedImageInfo& si_info,
      SurfaceHandle surface_handle,
      gfx::BufferUsage buffer_usage);

  static std::unique_ptr<SharedImageBacking> Create(
      SharedImageFactory* shared_image_factory,
      const Mailbox& mailbox,
      const SharedImageInfo& si_info,
      base::span<const uint8_t> pixel_data);

  static std::unique_ptr<SharedImageBacking> Create(
      SharedImageFactory* shared_image_factory,
      const Mailbox& mailbox,
      const SharedImageInfo& si_info,
      gfx::GpuMemoryBufferHandle handle);

  ~CompoundImageBacking() override;

  // Called by wrapped representations before access. This will update
  // the backing that is going to be accessed if most recent pixels are in
  // a different backing. Returns false if a required content sync failed,
  // in which case the caller must not proceed with the access.
  [[nodiscard]] bool NotifyBeginAccess(SharedImageBacking* backing,
                                       RepresentationAccessMode mode,
                                       SharedImageAccessStream stream);

  // Called by wrapped representations during EndAccess(). This will update the
  // CompoundImageBacking's clear rect with the accessed backing's clear rect it
  // the access was a write access.
  void NotifyEndAccess(SharedImageBacking* backing,
                       RepresentationAccessMode mode);

  // SharedImageBacking implementation.
  void OnContextLost() override;
  void SetPurgeable(bool purgeable) override;
  bool IsPurgeable() const override;
  SharedImageBackingType GetType() const override;
  void Update(gfx::GpuFenceHandle in_fence) override;
  bool CopyToGpuMemoryBuffer() override;
  void CopyToGpuMemoryBufferAsync(
      base::OnceCallback<void(bool)> callback) override;

  // CompoundImageBacking now supports partial clear for upcoming use
  // cases as it evolves. The cleared rect is now tracked on the compound
  // backing as well as its underlying backings.
  // Some important things to note that is :
  // 1. When a CompoundImageBacking is backed by a single gpu backing, clear
  // rect of CompoundImageBacking will track and reflect clear rect of the
  // underlying backing.
  // 2. When CompoundImageBacking contains more than 1 gpu backing, clear rect
  // of the CompoundImageBacking will track and reflect clear rect of the
  // most recently written backing. Note that when a read is performed from a
  // stale backing, the latest backing content as well as its clear rect will
  // be copied into it.
  // 3. Anytime a copy is performend between backings, the src backing's cleared
  // rect will be xfered to the dst backing.
  // 4. If there is a shm backing, CompoundImageBacking starts logically
  // cleared, while newly created GPU backings remain uncleared until first
  // access uploads from shared memory.
  void SetClearedRect(const gfx::Rect& cleared_rect) override;

  void OnAddSecondaryReference() override;

  // CompoundImageBacking is registered as the primary backing while creating a
  // SharedImageRepresentationFactoryRef whereas the underlying
  // elements/backings it holds are not. Since the MarkForDestruction() method
  // in SharedImageRepresentationFactoryRef only runs for primary backing,
  // CompoundImageBacking needs to propagate this call to all its elements.
  void MarkForDestruction() override;
  gfx::GpuMemoryBufferHandle GetGpuMemoryBufferHandle() override;
  scoped_refptr<gfx::NativePixmap> GetNativePixmap() override;

#if BUILDFLAG(IS_ANDROID)
  std::optional<VulkanYCbCrInfo> GetVkCbCrInfo(
      SharedContextState* context_state) override;
#endif

 protected:
  // SharedImageBacking implementation.
  std::unique_ptr<DawnImageRepresentation> ProduceDawn(
      SharedImageManager* manager,
      MemoryTypeTracker* tracker,
      const wgpu::Device& device,
      wgpu::BackendType backend_type,
      std::vector<wgpu::TextureFormat> view_formats,
      scoped_refptr<SharedContextState> context_state) override;
  std::unique_ptr<DawnBufferRepresentation> ProduceDawnBuffer(
      SharedImageManager* manager,
      MemoryTypeTracker* tracker,
      const wgpu::Device& device,
      wgpu::BackendType backend_type,
      scoped_refptr<SharedContextState> context_state) override;
  std::unique_ptr<GLTextureImageRepresentation> ProduceGLTexture(
      SharedImageManager* manager,
      MemoryTypeTracker* tracker) override;
  std::unique_ptr<GLTexturePassthroughImageRepresentation>
  ProduceGLTexturePassthrough(SharedImageManager* manager,
                              MemoryTypeTracker* tracker) override;
  std::unique_ptr<SkiaGaneshImageRepresentation> ProduceSkiaGanesh(
      SharedImageManager* manager,
      MemoryTypeTracker* tracker,
      scoped_refptr<SharedContextState> context_state) override;
  std::unique_ptr<SkiaGraphiteImageRepresentation> ProduceSkiaGraphite(
      SharedImageManager* manager,
      MemoryTypeTracker* tracker,
      scoped_refptr<SharedContextState> context_state) override;
  std::unique_ptr<OverlayImageRepresentation> ProduceOverlay(
      SharedImageManager* manager,
      MemoryTypeTracker* tracker) override;
  std::unique_ptr<WebNNTensorRepresentation> ProduceWebNNTensor(
      SharedImageManager* manager,
      MemoryTypeTracker* tracker) override;
  std::unique_ptr<MemoryImageRepresentation> ProduceMemory(
      SharedImageManager* manager,
      MemoryTypeTracker* tracker) override;
  std::unique_ptr<VideoImageRepresentation> ProduceVideo(
      SharedImageManager* manager,
      MemoryTypeTracker* tracker,
      VideoDevice device) override;

#if BUILDFLAG(ENABLE_VULKAN)
  std::unique_ptr<VulkanImageRepresentation> ProduceVulkan(
      SharedImageManager* manager,
      MemoryTypeTracker* tracker,
      gpu::VulkanDeviceQueue* vulkan_device_queue,
      gpu::VulkanImplementation& vulkan_impl,
      bool needs_detiling) override;
#endif

 private:
  friend class CompoundImageBackingTest;
  friend class D3DImageBackingFactoryTest;
  friend class gles2::GLES2DecoderPassthroughCompoundImageTest;

  // Holds one element, aka SharedImageBacking and related information, that
  // makes up the compound.
  struct ElementHolder {
   public:
    ElementHolder();
    ElementHolder(const ElementHolder& other) = delete;
    ElementHolder& operator=(const ElementHolder& other) = delete;
    ElementHolder(ElementHolder&& other);
    ElementHolder& operator=(ElementHolder&& other);
    ~ElementHolder();

    // Will invoke `create_callback` to create backing if required. Callers must
    // hold `CompoundImageBacking::lock_`.
    void CreateBackingIfNecessary();

    // Returns the backing. Will call `CreateBackingIfNecessary()`. Callers must
    // hold `CompoundImageBacking::lock_`.
    SharedImageBacking* GetBacking();

    AccessStreamSet access_streams;
    uint64_t content_id_ = 0;
    bool is_dynamically_allocated = false;

    CreateBackingCallback create_callback;
    std::unique_ptr<SharedImageBacking> backing;
  };

  // Creates a backing that contains a shared memory backing and (when GPU
  // usages are present) a GPU backing provided by `shared_image_factory`.
  // Either `handle` is provided by the caller, or `buffer_usage` is provided
  // to allocate a new shared memory buffer.
  // TODO(crbug.com/40276878): Remove `buffer_usage` once we figure out the
  // mapping between SharedImageUsage and BufferUsage and no longer need to use
  // BufferUsage.
  static std::unique_ptr<SharedImageBacking> CreateSharedMemory(
      SharedImageFactory* shared_image_factory,
      const Mailbox& mailbox,
      const SharedImageInfo& si_info,
      gfx::GpuMemoryBufferHandle handle,
      std::optional<gfx::BufferUsage> buffer_usage = std::nullopt);

  static std::unique_ptr<SharedImageBacking> CreateSharedMemoryInternal(
      const Mailbox& mailbox,
      const SharedImageInfo& si_info,
      gfx::GpuMemoryBufferHandle handle,
      std::optional<gfx::BufferUsage> buffer_usage,
      base::WeakPtr<SharedImageBackingFactory> gpu_backing_factory,
      bool gpu_backing_is_thread_safe,
      scoped_refptr<SharedImageCopyManager> copy_manager,
      scoped_refptr<SharedImageFactoryRef> shared_image_factory);

  // Creates a CompoundImageBacking with `backing` as its sole initial element.
  // `has_external_access` must be true only when `backing` is created from a
  // GpuMemoryBufferHandle or mappable BufferUsage so it owns
  // `SharedImageAccessStream::kExternal`. Returns nullptr if `backing` is null.
  static std::unique_ptr<CompoundImageBacking> CreateSingleElement(
      std::unique_ptr<SharedImageBacking> backing,
      scoped_refptr<SharedImageCopyManager> copy_manager,
      scoped_refptr<SharedImageFactoryRef> shared_image_factory = nullptr,
      bool has_external_access = false);

  // Creates a backing that contains a shared memory backing and GPU backing
  // provided by `gpu_backing_factory`.
  static std::unique_ptr<SharedImageBacking> CreateSharedMemoryForTesting(
      SharedImageBackingFactory* gpu_backing_factory,
      scoped_refptr<SharedImageCopyManager> copy_manager,
      const Mailbox& mailbox,
      gfx::GpuMemoryBufferHandle handle,
      const SharedImageInfo& si_info);

  // Creates a backing that contains a shared memory backing and GPU backing
  // provided by `gpu_backing_factory`. We additionally pass a |buffer_usage|
  // parameter here in order to create a CPU mappable by creating a shared
  // memory handle.
  // TODO(crbug.com/40276878): Remove this method once we figure out the mapping
  // between SharedImageUsage and BufferUsage and no longer need to use
  // BufferUsage.
  // If `shared_image_factory` is non-null, dynamic backing allocation is
  // possible, which lets tests exercise the path where GetOrAllocateBacking()
  // allocates an additional element because no existing element supports the
  // requested access stream.
  static std::unique_ptr<SharedImageBacking> CreateSharedMemoryForTesting(
      SharedImageBackingFactory* gpu_backing_factory,
      scoped_refptr<SharedImageCopyManager> copy_manager,
      const Mailbox& mailbox,
      const SharedImageInfo& si_info,
      gfx::BufferUsage buffer_usage,
      scoped_refptr<SharedImageFactoryRef> shared_image_factory = nullptr);

  CompoundImageBacking(
      const Mailbox& mailbox,
      const SharedImageInfo& si_info,
      ElementHolder initial_element,
      scoped_refptr<SharedImageCopyManager> copy_manager,
      scoped_refptr<SharedImageFactoryRef> shared_image_factory,
      std::optional<gfx::BufferUsage> buffer_usage);

  // Adds a GPU element serving all streams except kMemory. Created lazily on
  // first use unless `is_thread_safe` is true, in which case it is allocated
  // eagerly on the creating thread (returns false if allocation fails).
  bool AddGpuElement(
      base::WeakPtr<SharedImageBackingFactory> gpu_backing_factory,
      SharedImageUsageSet gpu_usage,
      bool is_thread_safe,
      std::string debug_label);

  base::trace_event::MemoryAllocatorDump* OnMemoryDump(
      const std::string& dump_name,
      base::trace_event::MemoryAllocatorDumpGuid client_guid,
      base::trace_event::ProcessMemoryDump* pmd,
      uint64_t client_tracing_id) override;

  template <typename WrappedRep, typename ProduceFn, typename... ExtraArgs>
  std::unique_ptr<typename WrappedRep::BaseRepresentation> ProduceWrapped(
      SharedImageManager* manager,
      MemoryTypeTracker* tracker,
      SharedImageAccessStream stream,
      const AccessParams& params,
      ProduceFn&& produce_fn,
      ExtraArgs&&... extra_args);

  // Gets the element corresponding to the backing.
  ElementHolder* GetElement(const SharedImageBacking* backing)
      EXCLUSIVE_LOCKS_REQUIRED(lock_);

  struct CopyToGmbPlan;

  // Validates state and locates the source and destination elements for a
  // CopyToGpuMemoryBuffer[Async]() operation.
  CopyToGmbPlan PrepareCopyToGpuMemoryBuffer(bool is_async)
      EXCLUSIVE_LOCKS_REQUIRED(lock_);

  // Finds the first permanent element (excluding `exclude_element` when
  // non-null) that holds the most recent content (`content_id_ ==
  // latest_content_id_`).
  ElementHolder* GetElementWithLatestContent(
      const ElementHolder* exclude_element) EXCLUSIVE_LOCKS_REQUIRED(lock_);

  // Gets or allocates a backing for a given `stream` and `params`.
  // It finds a backing that supports the given `stream` and is compatible
  // with the context information in `params` by calling `SupportsAccess()`.
  // If a compatible backing is present, it will either return the
  // backing with the latest content OR will return any supported backing (the
  // first one it finds).
  // If no backing is found, then it will allocate an appropriate backing which
  // can support the `stream`.
  // If CSI is thread-safe and the dynamically allocated backing is not thread
  // safe, then the dynamically created backing will be moved to
  // `out_transient_backing` and not added to `elements_`.
  SharedImageBacking* GetOrAllocateBacking(
      SharedImageAccessStream stream,
      const AccessParams& params,
      std::unique_ptr<SharedImageBacking>& out_transient_backing);

  bool HasLatestContent(const ElementHolder& element) const
      EXCLUSIVE_LOCKS_REQUIRED(lock_);

  // Runs CreateSharedImage() on `factory` and stores the result in `backing`.
  // If successful this will update the estimated size of compound backing.
  // In multi-threading environment, caller should ensure that the
  // SharedImageBackingFactory is alive while this method is being executed.
  void CreateBackingFromBackingFactory(
      SharedImageBackingFactory* backing_factory,
      std::string debug_label,
      SharedImageUsageSet usage,
      viz::SharedImageFormat backing_format,
      bool is_thread_safe,
      std::unique_ptr<SharedImageBacking>& backing)
      EXCLUSIVE_LOCKS_REQUIRED(lock_);

  // Method used for lazy backing creation. It will use
  // `shared_image_factory_` to safely find the correct factory and create
  // the backing while holding the factory lock. Callers must hold `lock_`.
  void LazyCreateBacking(SharedImageBackingType factory_type,
                         base::WeakPtr<SharedImageBackingFactory> test_factory,
                         SharedImageUsageSet usage,
                         std::string debug_label,
                         std::unique_ptr<SharedImageBacking>& backing);

  // `src_content_id` is the content id the readback source held when the copy
  // was issued, which is what the shared memory holds once it completes.
  void OnCopyToGpuMemoryBufferComplete(uint64_t src_content_id, bool success);

  // Computes the thread safety requirement for the backing based on the
  // usage and environment flags from the factory.
  static bool ComputeIsThreadSafe(SharedImageFactoryRef* factory_ref,
                                  SharedImageUsageSet usage);

  // This is required for CompoundImageBacking to be able to query an
  // appropriate SharedImageBackingFactory dynamically based on clients
  // required usage(Produce*) which typically happens after the backing
  // creation time. This uses a thread-safe ref-holder to safely access the
  // factory from any thread.
  scoped_refptr<SharedImageFactoryRef> shared_image_factory_;

  // 64-bit so it never wraps back to a stale element's content id in practice.
  uint64_t latest_content_id_ GUARDED_BY(lock_) = 1;

  // Holds all of the "element" backings that make up this compound backing. For
  // each there is a backing, set of streams and tracking for latest content.
  //
  // It's expected that for each access stream there is exactly one element used
  // to access it. Note that it's possible the backing for a given access stream
  // can't actually support that type of usage, in which case the backing will
  // be null or the ProduceX() call will just fail.
  // As of now, CompoundImageBacking only has 2 backings,i.e., 1 shm and 1 gpu
  // backing. In future, it will evolve into a dynamic CompoundImageBacking
  // where it can have any number of gpu backings and at most 1 cpu backing.
  std::vector<ElementHolder> elements_ GUARDED_BY(lock_);

  base::OnceCallback<void(bool)> pending_copy_to_gmb_callback_
      GUARDED_BY(lock_);
  scoped_refptr<SharedImageCopyManager> copy_manager_;
  // Tracks the maximum number of SharedImageBacking elements that were
  // allocated within this CompoundImageBacking instance during its lifetime.
  // This value is recorded in a UMA histogram in the destructor.
  size_t max_elements_allocated_ = 0;
};

}  // namespace gpu

#endif  // GPU_COMMAND_BUFFER_SERVICE_SHARED_IMAGE_COMPOUND_IMAGE_BACKING_H_

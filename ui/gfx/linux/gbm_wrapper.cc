// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gfx/linux/gbm_wrapper.h"

#include <drm_fourcc.h>
#include <gbm.h>
#include <sys/mman.h>

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/numerics/safe_conversions.h"
#include "base/posix/eintr_wrapper.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "skia/ext/legacy_display_globals.h"
#include "third_party/skia/include/core/SkSurface.h"
#include "ui/gfx/buffer_types.h"
#include "ui/gfx/linux/drm_util_linux.h"
#include "ui/gfx/linux/gbm_buffer.h"
#include "ui/gfx/linux/gbm_device.h"
#include "ui/gfx/linux/gbm_util.h"
#include "ui/gfx/linux/scoped_gbm_device.h"

#if !defined(MINIGBM)
#include <dlfcn.h>
#include <fcntl.h>
#include <xf86drm.h>

#include "base/strings/stringize_macros.h"
#endif

namespace ui {
namespace gbm_wrapper {
namespace {

// Maximum dimension for GBM buffer allocation to prevent integer overflow in
// minigbm stride/size calculations (https://crbug.com/536516239).
constexpr int kMaxGbmBufferDimension = 16384;
// Maximum dimension for 1D BLOB/R8 buffer allocation (e.g. camera JPEG
// streams).
constexpr int kMaxGbm1DBufferDimension = 256 * 1024 * 1024;

uint32_t GetHandleForPlane(struct gbm_bo* bo, int plane) {
  return gbm_bo_get_handle_for_plane(bo, plane).u32;
}

uint32_t GetStrideForPlane(struct gbm_bo* bo, int plane) {
  return gbm_bo_get_stride_for_plane(bo, plane);
}

uint32_t GetOffsetForPlane(struct gbm_bo* bo, int plane) {
  return gbm_bo_get_offset(bo, plane);
}

int GetPlaneCount(struct gbm_bo* bo) {
  return gbm_bo_get_plane_count(bo);
}

// Calls gbm_bo_get_fd_for_plane() through a pointer from dlsym(), which CFI
// cannot verify.
DISABLE_CFI_DLSYM
base::ScopedFD GetPlaneFdForBo(gbm_bo* bo, size_t plane) {
#if defined(MINIGBM)
  return base::ScopedFD(gbm_bo_get_plane_fd(bo, plane));
#else
  // libgbm >= 21.1.0 has gbm_bo_get_fd_for_plane(). Look it up at runtime
  // since the sysroot's libgbm lacks it: a weak reference would be resolved
  // to null at link time by some linkers (e.g. mold).
  using GbmBoGetFdForPlaneFn = int (*)(struct gbm_bo*, int);
  static const auto get_fd_for_plane = reinterpret_cast<GbmBoGetFdForPlaneFn>(
      dlsym(RTLD_DEFAULT, "gbm_bo_get_fd_for_plane"));
  if (get_fd_for_plane) {
    int fd = get_fd_for_plane(bo, static_cast<int>(plane));
    if (fd >= 0) {
      return base::ScopedFD(fd);
    }
  }

  // Systems which use a libgbm < 21.1.0 do not have fds per plane support
  // Thus, get plane handle and use drm ioctl to get a prime fd out of it.

  // TODO(crbug.com/439501268): Check if this fallback can be removed once the
  // sysroot is updated to include libgbm >= 21.1.0 (e.g. debian bookworm) with
  // gbm_bo_get_fd_for_plane support.
  const int plane_count = GetPlaneCount(bo);
  DCHECK(plane_count > 0 && plane < static_cast<size_t>(plane_count));

  gbm_device* gbm_dev = gbm_bo_get_device(bo);
  int dev_fd = gbm_device_get_fd(gbm_dev);
  DCHECK_GE(dev_fd, 0);

  uint32_t plane_handle = GetHandleForPlane(bo, plane);

  int fd = -1;
  int ret;
  // Use DRM_RDWR to allow the fd to be mappable in another process.
  ret = drmPrimeHandleToFD(dev_fd, plane_handle, DRM_CLOEXEC | DRM_RDWR, &fd);
  PLOG_IF(ERROR, ret != 0) << "Failed to get fd for plane.";

  // Older DRM implementations blocked DRM_RDWR, but gave a read/write mapping
  // anyways
  if (ret) {
    ret = drmPrimeHandleToFD(dev_fd, plane_handle, DRM_CLOEXEC, &fd);
  }

  return ret ? base::ScopedFD() : base::ScopedFD(fd);
#endif
}

size_t GetSizeOfPlane(gbm_bo* bo,
                      uint32_t format,
                      const gfx::Size& size,
                      size_t plane) {
#if defined(MINIGBM)
  return gbm_bo_get_plane_size(bo, plane);
#else
  DCHECK(!size.IsEmpty());

  // Get row size of the plane, stride and subsampled height to finally get the
  // size of a plane in bytes.
  const viz::SharedImageFormat si_format =
      ui::GetSharedImageFormatFromFourCCFormat(format);
  const base::CheckedNumeric<size_t> stride_for_plane =
      GetStrideForPlane(bo, plane);

  // TODO(crbug.com/443776737): Linux platforms can have multiple memory planes
  // for single-planar format, for eg. RGBX_8888 can have possible 3 memory
  // planes. In such cases, the plane index can go out of bounds for
  // SharedImageFormat as these are not format planes. This is needed on Linux
  // because the buffer is just big blob of memory instead of platform-specific
  // image and so sampling for channels is not so easily possible. For a proper
  // fix, NativePixmapPlane shouldn't really need size and we should use stride
  // and offset as long as the places where size is being used is for linear
  // buffer formats.
  int plane_index = si_format.is_single_plane() ? 0 : plane;
  const base::CheckedNumeric<size_t> subsampled_height =
      si_format.GetPlaneSize(plane_index, size).height();

  // Apply subsampling factor to get size in bytes.
  const base::CheckedNumeric<size_t> checked_plane_size =
      subsampled_height * stride_for_plane;

  return checked_plane_size.ValueOrDie();
#endif
}

}  // namespace

class Buffer final : public ui::GbmBuffer {
 public:
  Buffer(struct gbm_bo* bo,
         uint32_t format,
         uint32_t flags,
         uint64_t modifier,
         const gfx::Size& size,
         gfx::NativePixmapHandle handle)
      : bo_(bo),
        format_(format),
        format_modifier_(modifier),
        flags_(flags),
        size_(size),
        handle_(std::move(handle)) {
    handle_.supports_zero_copy_webgpu_import = SupportsZeroCopyWebGPUImport();
  }

  Buffer(const Buffer&) = delete;
  Buffer& operator=(const Buffer&) = delete;

  ~Buffer() override {
    DCHECK(!mmap_data_);
    gbm_bo_destroy(bo_.ExtractAsDangling());
  }

  uint32_t GetFormat() const override { return format_; }
  uint64_t GetFormatModifier() const override { return format_modifier_; }
  uint32_t GetFlags() const override { return flags_; }
  // TODO(reveman): This should not be needed once crbug.com/597932 is fixed,
  // as the size would be queried directly from the underlying bo.
  gfx::Size GetSize() const override { return size_; }
  viz::SharedImageFormat GetSharedImageFormat() const override {
    return ui::GetSharedImageFormatFromFourCCFormat(format_);
  }
  bool AreFdsValid() const override {
    if (handle_.planes.empty())
      return false;

    for (const auto& plane : handle_.planes) {
      if (!plane.fd.is_valid())
        return false;
    }
    return true;
  }
  size_t GetNumPlanes() const override { return handle_.planes.size(); }
  int GetPlaneFd(size_t plane) const override {
    DCHECK_LT(plane, handle_.planes.size());
    return handle_.planes[plane].fd.get();
  }

  bool SupportsZeroCopyWebGPUImport() const override {
    bool supported = true;
    // NOT supported if the buffer is multi-planar and its planes are disjoint.
    size_t plane_count = GetNumPlanes();
    if (plane_count > 1) {
      uint32_t handle = GetPlaneHandle(0);
      for (size_t plane = 1; plane < plane_count; ++plane) {
        if (GetPlaneHandle(plane) != handle) {
          supported = false;
          break;
        }
      }
    }
    base::UmaHistogramBoolean("Graphics.Gbm.SupportsZeroCopyWebGPUImport",
                              supported);
    return supported;
  }

  uint32_t GetPlaneStride(size_t plane) const override {
    DCHECK_LT(plane, handle_.planes.size());
    return handle_.planes[plane].stride;
  }
  size_t GetPlaneOffset(size_t plane) const override {
    DCHECK_LT(plane, handle_.planes.size());
    return handle_.planes[plane].offset;
  }
  size_t GetPlaneSize(size_t plane) const override {
    DCHECK_LT(plane, handle_.planes.size());
    return static_cast<size_t>(handle_.planes[plane].size);
  }
  uint32_t GetPlaneHandle(size_t plane) const override {
    DCHECK_LT(plane, handle_.planes.size());
    return GetHandleForPlane(bo_, plane);
  }
  uint32_t GetHandle() const override { return gbm_bo_get_handle(bo_).u32; }
  gfx::NativePixmapHandle ExportHandle() const override {
    return CloneHandleForIPC(handle_);
  }

  sk_sp<SkSurface> GetSurface() override {
    DCHECK(!mmap_data_);
    uint32_t stride;
    void* addr = gbm_bo_map(bo_, 0, 0, gbm_bo_get_width(bo_),
                            gbm_bo_get_height(bo_), GBM_BO_TRANSFER_READ_WRITE,
                            &stride, &mmap_data_.AsEphemeralRawAddr());

    if (addr == nullptr || addr == MAP_FAILED) {
      return nullptr;
    }
    SkImageInfo info =
        SkImageInfo::MakeN32Premul(size_.width(), size_.height());
    SkSurfaceProps props = skia::LegacyDisplayGlobals::GetSkSurfaceProps();
    return SkSurfaces::WrapPixels(info, addr, stride, &Buffer::UnmapGbmBo, this,
                                  &props);
  }

 private:
  static void UnmapGbmBo(void* pixels, void* context) {
    Buffer* buffer = static_cast<Buffer*>(context);
    gbm_bo_unmap(buffer->bo_, buffer->mmap_data_);
    buffer->mmap_data_ = nullptr;
  }

  raw_ptr<gbm_bo> bo_;
  raw_ptr<void> mmap_data_ = nullptr;

  const uint32_t format_;
  const uint64_t format_modifier_;
  const uint32_t flags_;

  const gfx::Size size_;

  gfx::NativePixmapHandle handle_;
};

std::unique_ptr<Buffer> CreateBufferForBO(struct gbm_bo* bo,
                                          uint32_t format,
                                          const gfx::Size& size,
                                          uint32_t flags) {
  DCHECK(bo);
  gfx::NativePixmapHandle handle;

  const uint64_t modifier = gbm_bo_get_modifier(bo);
  const int plane_count = GetPlaneCount(bo);
  // The Mesa's gbm implementation explicitly checks whether plane count <= and
  // returns 1 if the condition is true. Nevertheless, use a DCHECK here to make
  // sure the condition is not broken there.
  DCHECK_GT(plane_count, 0);
  // Ensure there are no differences in integer signs by casting any possible
  // values to size_t.
  for (size_t i = 0; i < static_cast<size_t>(plane_count); ++i) {
    // The fd returned by gbm_bo_get_fd is not ref-counted and need to be
    // kept open for the lifetime of the buffer.
    auto fd = GetPlaneFdForBo(bo, i);
    if (!fd.is_valid()) {
      PLOG(ERROR) << "Failed to export buffer to dma_buf";
      gbm_bo_destroy(bo);
      return nullptr;
    }

    handle.planes.emplace_back(
        GetStrideForPlane(bo, i), GetOffsetForPlane(bo, i),
        GetSizeOfPlane(bo, format, size, i), std::move(fd));
  }

  handle.modifier = modifier;
  return std::make_unique<Buffer>(bo, format, flags, modifier, size,
                                  std::move(handle));
}

// Device may be used concurrently from several threads (e.g. the GPU main and
// IO threads), so its entry points and `modifier_blocklist_` are serialized
// with `lock_`. Per-buffer libgbm calls made by `Buffer` (destroy, map and
// unmap) do not take `lock_` and rely on libgbm's own thread safety.
class Device final : public ui::GbmDevice {
 public:
  explicit Device(gbm_device* device) : device_(device) {}

  Device(const Device&) = delete;
  Device& operator=(const Device&) = delete;
  ~Device() override = default;

  std::unique_ptr<ui::GbmBuffer> CreateBuffer(uint32_t format,
                                              const gfx::Size& size,
                                              uint32_t flags) override {
    base::AutoLock lock(lock_);
    return CreateBufferLocked(format, size, flags);
  }

  std::unique_ptr<ui::GbmBuffer> CreateBufferWithModifiers(
      uint32_t format,
      const gfx::Size& requested_size,
      uint32_t flags,
      const std::vector<uint64_t>& modifiers) override {
    base::AutoLock lock(lock_);
    if (modifiers.empty()) {
      return CreateBufferLocked(format, requested_size, flags);
    }
    if (format == DRM_FORMAT_R8 && requested_size.height() == 1) {
      CHECK_LE(requested_size.width(), kMaxGbm1DBufferDimension);
    } else {
      CHECK_LE(requested_size.width(), kMaxGbmBufferDimension);
      CHECK_LE(requested_size.height(), kMaxGbmBufferDimension);
    }

    // Buggy drivers prevent us from getting plane FDs from a BO which had its
    // previously imported BO destroyed. E.g: Nvidia. Thus, on Linux Desktop, we
    // do the create/import modifiers validation loop below using a separate set
    // of 1x1 BOs which are destroyed before creating the final BO creation used
    // to instantiate the returned GbmBuffer.
    gfx::Size size_for_verification =
#if BUILDFLAG(IS_LINUX)
        gfx::Size(1, 1);
#else
        requested_size;
#endif
    struct gbm_bo* created_bo = nullptr;
    const std::vector<uint64_t> filtered_modifiers = SelectGbmModifiers(
        GetFilteredModifiers(format, flags, modifiers),
        [&](const std::vector<uint64_t>& candidates)
            -> std::optional<GbmModifierProbeResult> {
          lock_.AssertAcquired();
          struct gbm_bo* bo = gbm_bo_create_with_modifiers(
              device_.get(), size_for_verification.width(),
              size_for_verification.height(), format, candidates.data(),
              candidates.size());
          if (!bo) {
            return std::nullopt;
          }

          const int planes_count = gbm_bo_get_plane_count(bo);
          struct gbm_import_fd_modifier_data fd_data = {
              .width =
                  base::checked_cast<uint32_t>(size_for_verification.width()),
              .height =
                  base::checked_cast<uint32_t>(size_for_verification.height()),
              .format = format,
              .num_fds = base::checked_cast<uint32_t>(planes_count),
              .modifier = gbm_bo_get_modifier(bo)};
          // Store fds in a base::ScopedFDs vector. Will be released
          // automatically.
          std::vector<base::ScopedFD> fds;
          for (size_t i = 0; i < static_cast<size_t>(fd_data.num_fds); ++i) {
            fds.emplace_back(GetPlaneFdForBo(bo, i));
            base::span(fd_data.fds)[i] = fds.back().get();
            base::span(fd_data.strides)[i] = gbm_bo_get_stride_for_plane(bo, i);
            base::span(fd_data.offsets)[i] = gbm_bo_get_offset(bo, i);
          }

          struct gbm_bo* imported_bo = gbm_bo_import(
              device_.get(), GBM_BO_IMPORT_FD_MODIFIER, &fd_data, flags);
          const bool imported = !!imported_bo;
          if (imported) {
            gbm_bo_destroy(imported_bo);
          }

          if (imported && size_for_verification == requested_size) {
            created_bo = bo;
          } else {
            gbm_bo_destroy(bo);
          }
          return GbmModifierProbeResult{.modifier = fd_data.modifier,
                                        .imported = imported};
        },
        [&](uint64_t modifier) {
          lock_.AssertAcquired();
          AddModifierToBlocklist(format, flags, modifier);
        });
    const bool valid_modifiers = !filtered_modifiers.empty();

    // If modifiers were successfully verified though `created_bo` is null here,
    // it it means that the buffer created for verification could not be reused,
    // ie: different size, so create it now with the `requested_size`.
    if (valid_modifiers && !created_bo) {
      created_bo = gbm_bo_create_with_modifiers(
          device_.get(), requested_size.width(), requested_size.height(),
          format, filtered_modifiers.data(), filtered_modifiers.size());
      PLOG_IF(ERROR, !created_bo) << "Failed to create BO with modifiers.";
    }

    // TODO(327768768): Add a test for this about size.
    return created_bo
               ? CreateBufferForBO(created_bo, format, requested_size, flags)
               : nullptr;
  }

  std::unique_ptr<ui::GbmBuffer> CreateBufferFromHandle(
      uint32_t format,
      const gfx::Size& size,
      gfx::NativePixmapHandle handle) override {
    base::AutoLock lock(lock_);
    if (handle.planes.empty()) {
      LOG(ERROR) << "Importing handle with no planes";
      return nullptr;
    }
    if (handle.planes[0].offset != 0u) {
      LOG(ERROR) << "Unsupported handle: expected an offset of 0 for the first "
                    "plane; got "
                 << handle.planes[0].offset;
      return nullptr;
    }

    int gbm_flags = 0;
    if ((gbm_flags = GetSupportedGbmFlags(format)) == 0) {
      LOG(ERROR) << "gbm format not supported: " << DrmFormatToString(format);
      return nullptr;
    }

    struct gbm_import_fd_modifier_data fd_data;
    fd_data.width = size.width();
    fd_data.height = size.height();
    fd_data.format = format;
    fd_data.num_fds = handle.planes.size();
    fd_data.modifier = handle.modifier;

    if (handle.planes.size() > 3u) {
      LOG(ERROR) << "Importing handle with too many planes: "
                 << handle.planes.size();
      return nullptr;
    }

    for (size_t i = 0; i < handle.planes.size(); ++i) {
      UNSAFE_TODO(fd_data.fds[i]) =
          handle.planes[i < handle.planes.size() ? i : 0].fd.get();
      UNSAFE_TODO(fd_data.strides[i]) = handle.planes[i].stride;
      UNSAFE_TODO(fd_data.offsets[i]) = handle.planes[i].offset;
    }

    // The fd passed to gbm_bo_import is not ref-counted and need to be
    // kept open for the lifetime of the buffer.
    struct gbm_bo* bo = gbm_bo_import(device_.get(), GBM_BO_IMPORT_FD_MODIFIER,
                                      &fd_data, gbm_flags);
    if (!bo) {
      LOG(ERROR) << "nullptr returned from gbm_bo_import";
      return nullptr;
    }

    return std::make_unique<Buffer>(bo, format, gbm_flags, handle.modifier,
                                    size, std::move(handle));
  }

  bool CanCreateBufferForFormat(uint32_t format) override {
    base::AutoLock lock(lock_);
    return GetSupportedGbmFlags(format) != 0;
  }

 private:
  std::unique_ptr<ui::GbmBuffer> CreateBufferLocked(uint32_t format,
                                                    const gfx::Size& size,
                                                    uint32_t flags)
      EXCLUSIVE_LOCKS_REQUIRED(lock_) {
    if (format == DRM_FORMAT_R8 && size.height() == 1) {
      CHECK_LE(size.width(), kMaxGbm1DBufferDimension);
    } else {
      CHECK_LE(size.width(), kMaxGbmBufferDimension);
      CHECK_LE(size.height(), kMaxGbmBufferDimension);
    }
    struct gbm_bo* bo = gbm_bo_create(device_.get(), size.width(),
                                      size.height(), format, flags);
    if (!bo) {
#if DCHECK_IS_ON()
      const char fourcc_as_string[5] = {
          static_cast<char>(format), static_cast<char>(format >> 8),
          static_cast<char>(format >> 16), static_cast<char>(format >> 24), 0};

      DVLOG(2) << "Failed to create GBM BO, " << fourcc_as_string << ", "
               << size.ToString() << ", flags: 0x" << std::hex << flags
               << "; gbm_device_is_format_supported() = "
               << gbm_device_is_format_supported(device_.get(), format, flags);
#endif
      return nullptr;
    }

    return CreateBufferForBO(bo, format, size, flags);
  }

#if defined(MINIGBM)
  int GetSupportedGbmFlags(uint32_t format) EXCLUSIVE_LOCKS_REQUIRED(lock_) {
    int gbm_flags = GBM_BO_USE_SCANOUT | GBM_BO_USE_TEXTURING;
    if (gbm_device_is_format_supported(device_.get(), format, gbm_flags)) {
      return gbm_flags;
    }
    gbm_flags = GBM_BO_USE_TEXTURING;
    if (gbm_device_is_format_supported(device_.get(), format, gbm_flags)) {
      return gbm_flags;
    }
    return 0;
  }
#else
  int GetSupportedGbmFlags(uint32_t format) EXCLUSIVE_LOCKS_REQUIRED(lock_) {
    if (gbm_device_is_format_supported(device_.get(), format,
                                       GBM_BO_USE_SCANOUT)) {
      return GBM_BO_USE_SCANOUT;
    }
    return 0;
  }
#endif

  std::vector<uint64_t> GetFilteredModifiers(
      uint32_t format,
      uint32_t flags,
      const std::vector<uint64_t>& modifiers) EXCLUSIVE_LOCKS_REQUIRED(lock_) {
    std::vector<uint64_t> filtered_modifiers = modifiers;

    for (const auto& [entry_format, entry_flags, entry_modifier] :
         modifier_blocklist_) {
      if (entry_format == format && entry_flags == flags) {
        std::erase(filtered_modifiers, entry_modifier);
      }
    }

    return filtered_modifiers;
  }

  void AddModifierToBlocklist(uint32_t format,
                              uint32_t flags,
                              uint64_t modifier)
      EXCLUSIVE_LOCKS_REQUIRED(lock_) {
    modifier_blocklist_.push_back({format, flags, modifier});
  }

  base::Lock lock_;
  const ScopedGbmDevice device_ GUARDED_BY(lock_);
  std::vector<std::tuple<uint32_t, uint32_t, uint64_t>> modifier_blocklist_
      GUARDED_BY(lock_);
};

}  // namespace gbm_wrapper

std::unique_ptr<GbmDevice> CreateGbmDevice(int fd) {
  gbm_device* device = gbm_create_device(fd);
  if (!device)
    return nullptr;
  return std::make_unique<gbm_wrapper::Device>(device);
}

std::unique_ptr<GbmDevice> WrapGbmDevice(gbm_device* device) {
  CHECK(device);
  return std::make_unique<gbm_wrapper::Device>(device);
}

}  // namespace ui

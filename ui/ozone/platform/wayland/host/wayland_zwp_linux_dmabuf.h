// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_OZONE_PLATFORM_WAYLAND_HOST_WAYLAND_ZWP_LINUX_DMABUF_H_
#define UI_OZONE_PLATFORM_WAYLAND_HOST_WAYLAND_ZWP_LINUX_DMABUF_H_

#include <optional>
#include <vector>

#include "base/files/scoped_file.h"
#include "base/memory/raw_ptr.h"
#include "ui/ozone/platform/wayland/common/wayland_object.h"
#include "ui/ozone/platform/wayland/common/wayland_util.h"

struct zwp_linux_buffer_params_v1;
struct zwp_linux_dmabuf_v1;
struct zwp_linux_dmabuf_feedback_v1;

namespace gfx {
class Size;
}  // namespace gfx

namespace ui {

class WaylandConnection;

// Wrapper around |zwp_linux_dmabuf_v1| Wayland factory, which creates
// |wl_buffer|s backed by dmabuf prime file descriptor.
class WaylandZwpLinuxDmabuf
    : public wl::GlobalObjectRegistrar<WaylandZwpLinuxDmabuf> {
 public:
  static constexpr char kInterfaceName[] = "zwp_linux_dmabuf_v1";

  static void Instantiate(WaylandConnection* connection,
                          wl_registry* registry,
                          uint32_t name,
                          const std::string& interface,
                          uint32_t version);

  WaylandZwpLinuxDmabuf(zwp_linux_dmabuf_v1* zwp_linux_dmabuf,
                        WaylandConnection* connection);

  WaylandZwpLinuxDmabuf(const WaylandZwpLinuxDmabuf&) = delete;
  WaylandZwpLinuxDmabuf& operator=(const WaylandZwpLinuxDmabuf&) = delete;

  ~WaylandZwpLinuxDmabuf();

  // Requests to create a wl_buffer backed by the dmabuf prime |fds|
  // descriptors, one per plane. The result is sent back via the |callback|. If
  // buffer creation failed, nullptr is sent back via the callback. Otherwise, a
  // pointer to the |wl_buffer| is sent.
  void CreateBuffer(const std::vector<base::ScopedFD>& fds,
                    const gfx::Size& size,
                    const std::vector<uint32_t>& strides,
                    const std::vector<uint32_t>& offsets,
                    const std::vector<uint64_t>& modifiers,
                    uint32_t format,
                    uint32_t planes_count,
                    wl::OnRequestBufferCallback callback);

  // Returns supported formats received from the Wayland compositor.
  wl::SharedImageFormatsWithModifiersMap supported_formats() const {
    return supported_formats_with_modifiers_;
  }

  // Says if a new buffer can be created immediately. Depends on the version of
  // the |zwp_linux_dmabuf| object.
  bool CanCreateBufferImmed() const;

 private:
  friend class WaylandZwpLinuxDmabufTest;

  struct FormatModifierPair {
    uint32_t format;
    uint64_t modifier;
  };

  struct Tranche {
    Tranche();
    ~Tranche();
    dev_t target_device;
    std::vector<uint16_t> formats;
  };

  // Receives supported |fourcc_format| from either ::Modifers or ::Format call
  // (depending on the protocol version), and stores it as
  // viz::SharedImageFormat to the |supported_formats_| container. Modifiers can
  // also be passed to this method to be stored as a map of the format and
  // modifier.
  void AddSupportedFourCCFormatAndModifier(uint32_t fourcc_format,
                                           std::optional<uint64_t> modifier);

  // Finds the stored callback corresponding to the |params| created in the
  // RequestBufferAsync call, and passes the wl_buffer to the client. The
  // |new_buffer| can be null.
  void NotifyRequestCreateBufferDone(zwp_linux_buffer_params_v1* params,
                                     wl_buffer* new_buffer);

  // Called with the render node of the compositor's main device. Resets the
  // supported formats and decides whether modifiers must be restricted to
  // DRM_FORMAT_MOD_LINEAR, which is the case when --render-node-override
  // names a different device.
  void OnMainDeviceRenderNode(const char* main_device_path);

  // zwp_linux_dmabuf_v1_listener callbacks:
  static void OnModifiers(void* data,
                          zwp_linux_dmabuf_v1* linux_dmabuf,
                          uint32_t format,
                          uint32_t modifier_hi,
                          uint32_t modifier_lo);
  static void OnFormat(void* data,
                       zwp_linux_dmabuf_v1* linux_dmabuf,
                       uint32_t format);

  // zwp_linux_buffer_params_v1_listener callbacks:
  static void OnCreated(void* data,
                        zwp_linux_buffer_params_v1* params,
                        wl_buffer* new_buffer);
  static void OnFailed(void* data, zwp_linux_buffer_params_v1* params);

  // zwp_linux_dmabuf_feedback_v1_listener callbacks:
  static void OnDone(void* data, zwp_linux_dmabuf_feedback_v1* feedback);
  static void OnFormatTable(void* data,
                            zwp_linux_dmabuf_feedback_v1* feedback,
                            int32_t fd,
                            uint32_t size);
  static void OnMainDevice(void* data,
                           zwp_linux_dmabuf_feedback_v1* feedback,
                           struct wl_array* device);
  static void OnTrancheDone(void* data, zwp_linux_dmabuf_feedback_v1* feedback);
  static void OnTrancheTargetDevice(void* data,
                                    zwp_linux_dmabuf_feedback_v1* feedback,
                                    struct wl_array* device);
  static void OnTrancheFormats(void* data,
                               zwp_linux_dmabuf_feedback_v1* feedback,
                               struct wl_array* indices);
  static void OnTrancheFlags(void* data,
                             zwp_linux_dmabuf_feedback_v1* feedback,
                             uint32_t flags);

  // Holds pointer to the
  // zwp_linux_dmabuf_v1 Wayland
  // factory.
  const wl::Object<zwp_linux_dmabuf_v1> zwp_linux_dmabuf_;
  wl::Object<zwp_linux_dmabuf_feedback_v1> zwp_linux_dmabuf_feedback_;

  // Non-owned.
  const raw_ptr<WaylandConnection> connection_;

  // Holds supported DRM formats translated to viz::SharedImageFormat.
  wl::SharedImageFormatsWithModifiersMap supported_formats_with_modifiers_;

  // Contains callbacks for requests to create |wl_buffer|s using
  // |zwp_linux_dmabuf_| factory.
  base::flat_map<wl::Object<zwp_linux_buffer_params_v1>,
                 wl::OnRequestBufferCallback>
      pending_params_;

  std::vector<FormatModifierPair> format_table_;

  dev_t main_dev_;

  Tranche pending_tranche_;

  // True if buffers are allocated on a different device than the compositor's
  // main device, so only linear buffers can be shared with the compositor.
  bool restrict_to_linear_modifiers_ = false;
};

}  // namespace ui

#endif  // UI_OZONE_PLATFORM_WAYLAND_HOST_WAYLAND_ZWP_LINUX_DMABUF_H_

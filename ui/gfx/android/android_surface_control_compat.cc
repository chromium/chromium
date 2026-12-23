// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gfx/android/android_surface_control_compat.h"

#include <android/data_space.h>
#include <android/hdr_metadata.h>
#include <dlfcn.h>
#include <pthread.h>

#include <atomic>
#include <cstdint>
#include <string>

#include "base/android/android_info.h"
#include "base/android/jni_android.h"
#include "base/android/scoped_java_ref.h"
#include "base/atomic_sequence_num.h"
#include "base/check.h"
#include "base/compiler_specific.h"
#include "base/debug/crash_logging.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/system/sys_info.h"
#include "base/task/bind_post_task.h"
#include "base/task/single_thread_task_runner.h"
#include "base/trace_event/trace_event.h"
#include "skia/ext/skcolorspace_trfn.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/perfetto/include/perfetto/tracing/track.h"
#include "third_party/perfetto/include/perfetto/tracing/track_event_args.h"
#include "ui/gfx/color_space.h"

extern "C" {
typedef struct ASurfaceTransactionStats ASurfaceTransactionStats;
typedef void (*ASurfaceTransaction_OnComplete)(void* context,
                                               ASurfaceTransactionStats* stats);
typedef void (*ASurfaceTransaction_OnCommit)(void* context,
                                             ASurfaceTransactionStats* stats);

// ASurface
using pASurfaceControl_createFromWindow =
    ASurfaceControl* (*)(ANativeWindow* parent, const char* name);
using pASurfaceControl_create = ASurfaceControl* (*)(ASurfaceControl* parent,
                                                     const char* name);
using pASurfaceControl_fromJava = ASurfaceControl* (*)(JNIEnv*, jobject);
using pASurfaceControl_release = void (*)(ASurfaceControl*);

// ASurfaceTransaction enums
enum {
  ASURFACE_TRANSACTION_TRANSPARENCY_TRANSPARENT = 0,
  ASURFACE_TRANSACTION_TRANSPARENCY_TRANSLUCENT = 1,
  ASURFACE_TRANSACTION_TRANSPARENCY_OPAQUE = 2,
};

// ASurfaceTransaction
using pASurfaceTransaction_create = ASurfaceTransaction* (*)(void);
using pASurfaceTransaction_delete = void (*)(ASurfaceTransaction*);
using pASurfaceTransaction_apply = int64_t (*)(ASurfaceTransaction*);
using pASurfaceTransaction_setOnComplete =
    void (*)(ASurfaceTransaction*, void* ctx, ASurfaceTransaction_OnComplete);
using pASurfaceTransaction_setOnCommit = void (*)(ASurfaceTransaction*,
                                                  void* ctx,
                                                  ASurfaceTransaction_OnCommit);
using pASurfaceTransaction_setVisibility = void (*)(ASurfaceTransaction*,
                                                    ASurfaceControl*,
                                                    int8_t visibility);
using pASurfaceTransaction_setZOrder =
    void (*)(ASurfaceTransaction* transaction, ASurfaceControl*, int32_t z);
using pASurfaceTransaction_setBuffer =
    void (*)(ASurfaceTransaction* transaction,
             ASurfaceControl*,
             AHardwareBuffer*,
             int32_t fence_fd);
using pASurfaceTransaction_setGeometry =
    void (*)(ASurfaceTransaction* transaction,
             ASurfaceControl* surface,
             const ARect& src,
             const ARect& dst,
             int32_t transform);
using pASurfaceTransaction_setPosition =
    void (*)(ASurfaceTransaction* transaction,
             ASurfaceControl* surface,
             int32_t x,
             int32_t y);
using pASurfaceTransaction_setScale = void (*)(ASurfaceTransaction* transaction,
                                               ASurfaceControl* surface,
                                               float x_scale,
                                               float y_scale);
using pASurfaceTransaction_setCrop = void (*)(ASurfaceTransaction* transaction,
                                              ASurfaceControl* surface,
                                              const ARect& src);
using pASurfaceTransaction_setBufferTransparency =
    void (*)(ASurfaceTransaction* transaction,
             ASurfaceControl* surface,
             int8_t transparency);
using pASurfaceTransaction_setDamageRegion =
    void (*)(ASurfaceTransaction* transaction,
             ASurfaceControl* surface,
             const ARect rects[],
             uint32_t count);
using pASurfaceTransaction_setBufferDataSpace =
    void (*)(ASurfaceTransaction* transaction,
             ASurfaceControl* surface,
             ADataSpace data_space);
using pASurfaceTransaction_setHdrMetadata_cta861_3 =
    void (*)(ASurfaceTransaction* transaction,
             ASurfaceControl* surface,
             struct AHdrMetadata_cta861_3* metadata);
using pASurfaceTransaction_setHdrMetadata_smpte2086 =
    void (*)(ASurfaceTransaction* transaction,
             ASurfaceControl* surface,
             struct AHdrMetadata_smpte2086* metadata);
using pASurfaceTransaction_setExtendedRangeBrightness =
    void (*)(ASurfaceTransaction* transaction,
             ASurfaceControl* surface_control,
             float currentBufferRatio,
             float desiredRatio);
using pASurfaceTransaction_setFrameRate =
    void (*)(ASurfaceTransaction* transaction,
             ASurfaceControl* surface_control,
             float frameRate,
             int8_t compatibility);
using pASurfaceTransaction_setFrameTimeline =
    void (*)(ASurfaceTransaction* transaction, int64_t vsync_id);
using pASurfaceTransaction_reparent = void (*)(ASurfaceTransaction*,
                                               ASurfaceControl* surface_control,
                                               ASurfaceControl* new_parent);
// ASurfaceTransactionStats
using pASurfaceTransactionStats_getPresentFenceFd =
    int (*)(ASurfaceTransactionStats* stats);
using pASurfaceTransactionStats_getLatchTime =
    int64_t (*)(ASurfaceTransactionStats* stats);
using pASurfaceTransactionStats_getASurfaceControls =
    void (*)(ASurfaceTransactionStats* stats,
             ASurfaceControl*** surface_controls,
             size_t* size);
using pASurfaceTransactionStats_releaseASurfaceControls =
    void (*)(ASurfaceControl** surface_controls);
using pASurfaceTransactionStats_getPreviousReleaseFenceFd =
    int (*)(ASurfaceTransactionStats* stats, ASurfaceControl* surface_control);
using pASurfaceTransaction_setEnableBackPressure =
    void (*)(ASurfaceTransaction* transaction,
             ASurfaceControl* surface_control,
             bool enable_back_pressure);
using pASurfaceTransaction_setSecure =
    void (*)(ASurfaceTransaction* transaction,
             ASurfaceControl* surface_control,
             bool is_secure);
}

namespace gfx {

namespace {

// Enables Android 10-17 SetSecure fallback via SurfaceControl.nativeSetFlags
// when ASurfaceTransaction_setSecure is unavailable.
BASE_FEATURE(kAndroidSurfaceControlLegacySetSecure,
             base::FEATURE_DISABLED_BY_DEFAULT);

base::AtomicSequenceNumber g_next_transaction_id;

uint64_t g_agb_required_usage_bits = AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY;

#define LOAD_FUNCTION(lib, func)                             \
  do {                                                       \
    func##Fn = reinterpret_cast<p##func>(dlsym(lib, #func)); \
    if (!func##Fn) {                                         \
      LOG(FATAL) << "Unable to load function " << #func;     \
    }                                                        \
  } while (0)

#define LOAD_FUNCTION_MAYBE(lib, func, min_sdk_int)                        \
  do {                                                                     \
    if (base::android::android_info::sdk_int() >= min_sdk_int) {           \
      func##Fn = reinterpret_cast<p##func>(dlsym(lib, #func));             \
      LOG_IF(FATAL, !func##Fn) << "Unable to load " << #func << " on sdk " \
                               << base::android::android_info::sdk_int();  \
    }                                                                      \
  } while (0)

struct SurfaceControlMethods {
 public:
  static SurfaceControlMethods& GetImpl(bool load_functions) {
    static SurfaceControlMethods instance(load_functions);
    return instance;
  }

  static const SurfaceControlMethods& Get() {
    return GetImpl(/*load_functions=*/true);
  }

  void InitWithStubs() {
    struct TransactionStub {
      ASurfaceTransaction_OnComplete on_complete = nullptr;
      raw_ptr<void> on_complete_ctx = nullptr;
      ASurfaceTransaction_OnCommit on_commit = nullptr;
      raw_ptr<void> on_commit_ctx = nullptr;
    };

    ASurfaceTransaction_createFn = []() {
      return reinterpret_cast<ASurfaceTransaction*>(new TransactionStub);
    };
    ASurfaceTransaction_deleteFn = [](ASurfaceTransaction* transaction) {
      delete reinterpret_cast<TransactionStub*>(transaction);
    };
    ASurfaceTransaction_applyFn = [](ASurfaceTransaction* transaction) {
      auto* stub = reinterpret_cast<TransactionStub*>(transaction);

      if (stub->on_commit)
        stub->on_commit(stub->on_commit_ctx, nullptr);
      stub->on_commit = nullptr;
      stub->on_commit_ctx = nullptr;

      if (stub->on_complete)
        stub->on_complete(stub->on_complete_ctx, nullptr);
      stub->on_complete = nullptr;
      stub->on_complete_ctx = nullptr;

      return static_cast<int64_t>(0);
    };

    ASurfaceTransaction_setOnCompleteFn =
        [](ASurfaceTransaction* transaction, void* ctx,
           ASurfaceTransaction_OnComplete callback) {
          auto* stub = reinterpret_cast<TransactionStub*>(transaction);
          stub->on_complete = callback;
          stub->on_complete_ctx = ctx;
        };

    ASurfaceTransaction_setOnCommitFn =
        [](ASurfaceTransaction* transaction, void* ctx,
           ASurfaceTransaction_OnCommit callback) {
          auto* stub = reinterpret_cast<TransactionStub*>(transaction);
          stub->on_commit = callback;
          stub->on_commit_ctx = ctx;
        };
  }

  SurfaceControlMethods(bool load_functions) {
    if (!load_functions) {
      return;
    }

    if (!SurfaceControl::IsSupported()) {
      return;
    }

    void* main_dl_handle = dlopen("libandroid.so", RTLD_NOW);
    if (!main_dl_handle) {
      LOG(FATAL) << "Couldnt load android so";
    }

    LOAD_FUNCTION(main_dl_handle, ASurfaceControl_createFromWindow);
    LOAD_FUNCTION(main_dl_handle, ASurfaceControl_create);
    LOAD_FUNCTION_MAYBE(main_dl_handle, ASurfaceControl_fromJava,
                        base::android::android_info::SDK_VERSION_U);
    LOAD_FUNCTION(main_dl_handle, ASurfaceControl_release);

    LOAD_FUNCTION(main_dl_handle, ASurfaceTransaction_create);
    LOAD_FUNCTION(main_dl_handle, ASurfaceTransaction_delete);
    LOAD_FUNCTION(main_dl_handle, ASurfaceTransaction_apply);
    LOAD_FUNCTION(main_dl_handle, ASurfaceTransaction_setOnComplete);
    LOAD_FUNCTION_MAYBE(main_dl_handle, ASurfaceTransaction_setOnCommit,
                        base::android::android_info::SDK_VERSION_S);
    LOAD_FUNCTION(main_dl_handle, ASurfaceTransaction_reparent);
    LOAD_FUNCTION(main_dl_handle, ASurfaceTransaction_setVisibility);
    LOAD_FUNCTION(main_dl_handle, ASurfaceTransaction_setZOrder);
    LOAD_FUNCTION(main_dl_handle, ASurfaceTransaction_setBuffer);
    LOAD_FUNCTION(main_dl_handle, ASurfaceTransaction_setGeometry);
    LOAD_FUNCTION_MAYBE(main_dl_handle, ASurfaceTransaction_setPosition,
                        base::android::android_info::SDK_VERSION_S);
    LOAD_FUNCTION_MAYBE(main_dl_handle, ASurfaceTransaction_setScale,
                        base::android::android_info::SDK_VERSION_S);
    LOAD_FUNCTION_MAYBE(main_dl_handle, ASurfaceTransaction_setCrop,
                        base::android::android_info::SDK_VERSION_S);
    LOAD_FUNCTION(main_dl_handle, ASurfaceTransaction_setBufferTransparency);
    LOAD_FUNCTION(main_dl_handle, ASurfaceTransaction_setDamageRegion);
    LOAD_FUNCTION(main_dl_handle, ASurfaceTransaction_setBufferDataSpace);
    LOAD_FUNCTION(main_dl_handle, ASurfaceTransaction_setHdrMetadata_cta861_3);
    LOAD_FUNCTION(main_dl_handle, ASurfaceTransaction_setHdrMetadata_smpte2086);
    LOAD_FUNCTION_MAYBE(main_dl_handle,
                        ASurfaceTransaction_setExtendedRangeBrightness,
                        base::android::android_info::SDK_VERSION_U);
    LOAD_FUNCTION_MAYBE(main_dl_handle, ASurfaceTransaction_setFrameRate,
                        base::android::android_info::SDK_VERSION_R);
    LOAD_FUNCTION_MAYBE(main_dl_handle, ASurfaceTransaction_setFrameTimeline,
                        base::android::android_info::SDK_VERSION_T);

    LOAD_FUNCTION(main_dl_handle, ASurfaceTransactionStats_getPresentFenceFd);
    LOAD_FUNCTION(main_dl_handle, ASurfaceTransactionStats_getLatchTime);
    LOAD_FUNCTION(main_dl_handle, ASurfaceTransactionStats_getASurfaceControls);
    LOAD_FUNCTION(main_dl_handle,
                  ASurfaceTransactionStats_releaseASurfaceControls);
    LOAD_FUNCTION(main_dl_handle,
                  ASurfaceTransactionStats_getPreviousReleaseFenceFd);
    LOAD_FUNCTION_MAYBE(main_dl_handle,
                        ASurfaceTransaction_setEnableBackPressure,
                        base::android::android_info::SDK_VERSION_S);
    functions_loaded = true;
  }

  ~SurfaceControlMethods() = default;

  // Surface methods.
  pASurfaceControl_createFromWindow ASurfaceControl_createFromWindowFn =
      nullptr;
  pASurfaceControl_create ASurfaceControl_createFn = nullptr;
  pASurfaceControl_fromJava ASurfaceControl_fromJavaFn = nullptr;
  pASurfaceControl_release ASurfaceControl_releaseFn = nullptr;

  // Transaction methods.
  pASurfaceTransaction_create ASurfaceTransaction_createFn = nullptr;
  pASurfaceTransaction_delete ASurfaceTransaction_deleteFn = nullptr;
  pASurfaceTransaction_apply ASurfaceTransaction_applyFn = nullptr;
  pASurfaceTransaction_setOnComplete ASurfaceTransaction_setOnCompleteFn =
      nullptr;
  pASurfaceTransaction_setOnCommit ASurfaceTransaction_setOnCommitFn = nullptr;
  pASurfaceTransaction_reparent ASurfaceTransaction_reparentFn = nullptr;
  pASurfaceTransaction_setVisibility ASurfaceTransaction_setVisibilityFn =
      nullptr;
  pASurfaceTransaction_setZOrder ASurfaceTransaction_setZOrderFn = nullptr;
  pASurfaceTransaction_setBuffer ASurfaceTransaction_setBufferFn = nullptr;
  pASurfaceTransaction_setGeometry ASurfaceTransaction_setGeometryFn = nullptr;
  pASurfaceTransaction_setPosition ASurfaceTransaction_setPositionFn = nullptr;
  pASurfaceTransaction_setScale ASurfaceTransaction_setScaleFn = nullptr;
  pASurfaceTransaction_setCrop ASurfaceTransaction_setCropFn = nullptr;
  pASurfaceTransaction_setBufferTransparency
      ASurfaceTransaction_setBufferTransparencyFn = nullptr;
  pASurfaceTransaction_setDamageRegion ASurfaceTransaction_setDamageRegionFn =
      nullptr;
  pASurfaceTransaction_setBufferDataSpace
      ASurfaceTransaction_setBufferDataSpaceFn = nullptr;
  pASurfaceTransaction_setHdrMetadata_cta861_3
      ASurfaceTransaction_setHdrMetadata_cta861_3Fn = nullptr;
  pASurfaceTransaction_setHdrMetadata_smpte2086
      ASurfaceTransaction_setHdrMetadata_smpte2086Fn = nullptr;
  pASurfaceTransaction_setExtendedRangeBrightness
      ASurfaceTransaction_setExtendedRangeBrightnessFn = nullptr;

  pASurfaceTransaction_setFrameRate ASurfaceTransaction_setFrameRateFn =
      nullptr;
  pASurfaceTransaction_setFrameTimeline ASurfaceTransaction_setFrameTimelineFn =
      nullptr;
  pASurfaceTransaction_setEnableBackPressure
      ASurfaceTransaction_setEnableBackPressureFn = nullptr;
  bool functions_loaded = false;

  // TransactionStats methods.
  pASurfaceTransactionStats_getPresentFenceFd
      ASurfaceTransactionStats_getPresentFenceFdFn = nullptr;
  pASurfaceTransactionStats_getLatchTime
      ASurfaceTransactionStats_getLatchTimeFn = nullptr;
  pASurfaceTransactionStats_getASurfaceControls
      ASurfaceTransactionStats_getASurfaceControlsFn = nullptr;
  pASurfaceTransactionStats_releaseASurfaceControls
      ASurfaceTransactionStats_releaseASurfaceControlsFn = nullptr;
  pASurfaceTransactionStats_getPreviousReleaseFenceFd
      ASurfaceTransactionStats_getPreviousReleaseFenceFdFn = nullptr;
};

ARect RectToARect(const gfx::Rect& rect) {
  return ARect{rect.x(), rect.y(), rect.right(), rect.bottom()};
}

int32_t OverlayTransformToWindowTransform(gfx::OverlayTransform transform) {
  // Note that the gfx::OverlayTransform expresses rotations in anticlockwise
  // direction while the ANativeWindow rotations are in clockwise direction.
  switch (transform) {
    case gfx::OVERLAY_TRANSFORM_INVALID:
      DCHECK(false) << "Invalid Transform";
      return ANATIVEWINDOW_TRANSFORM_IDENTITY;
    case gfx::OVERLAY_TRANSFORM_NONE:
      return ANATIVEWINDOW_TRANSFORM_IDENTITY;
    case gfx::OVERLAY_TRANSFORM_FLIP_HORIZONTAL:
      return ANATIVEWINDOW_TRANSFORM_MIRROR_HORIZONTAL;
    case gfx::OVERLAY_TRANSFORM_FLIP_VERTICAL:
      return ANATIVEWINDOW_TRANSFORM_MIRROR_VERTICAL;
    case gfx::OVERLAY_TRANSFORM_ROTATE_CLOCKWISE_90:
      return ANATIVEWINDOW_TRANSFORM_ROTATE_270;
    case gfx::OVERLAY_TRANSFORM_ROTATE_CLOCKWISE_180:
      return ANATIVEWINDOW_TRANSFORM_ROTATE_180;
    case gfx::OVERLAY_TRANSFORM_ROTATE_CLOCKWISE_270:
      return ANATIVEWINDOW_TRANSFORM_ROTATE_90;
    case gfx::OVERLAY_TRANSFORM_FLIP_VERTICAL_CLOCKWISE_90:
      return ANATIVEWINDOW_TRANSFORM_MIRROR_VERTICAL |
             ANATIVEWINDOW_TRANSFORM_ROTATE_90;
    case gfx::OVERLAY_TRANSFORM_FLIP_VERTICAL_CLOCKWISE_270:
      return ANATIVEWINDOW_TRANSFORM_MIRROR_HORIZONTAL |
             ANATIVEWINDOW_TRANSFORM_ROTATE_90;
  };
  NOTREACHED();
}

inline ADataSpace operator|(ADataSpace a, ADataSpace b) {
  return static_cast<ADataSpace>(static_cast<int32_t>(a) |
                                 static_cast<int32_t>(b));
}

inline ADataSpace& operator|=(ADataSpace& a, ADataSpace b) {
  return a = static_cast<ADataSpace>(static_cast<int32_t>(a) |
                                     static_cast<int32_t>(b));
}

bool SetDataSpaceStandard(const gfx::ColorSpace& color_space,
                          ADataSpace& dataspace) {
  switch (color_space.GetPrimaryID()) {
    case gfx::ColorSpace::PrimaryID::BT709:
      dataspace |= ADATASPACE_STANDARD_BT709;
      return true;
    case gfx::ColorSpace::PrimaryID::BT470BG:
      dataspace |= ADATASPACE_STANDARD_BT601_625;
      return true;
    case gfx::ColorSpace::PrimaryID::SMPTE170M:
      dataspace |= ADATASPACE_STANDARD_BT601_525;
      return true;
    case gfx::ColorSpace::PrimaryID::BT2020:
      dataspace |= ADATASPACE_STANDARD_BT2020;
      return true;
    case gfx::ColorSpace::PrimaryID::P3:
      dataspace |= ADATASPACE_STANDARD_DCI_P3;
      return true;
    default:
      return false;
  }
}

bool SetDataSpaceTransfer(const gfx::ColorSpace& color_space,
                          ADataSpace& dataspace,
                          float& extended_range_brightness_ratio) {
  extended_range_brightness_ratio = 1.f;
  switch (color_space.GetTransferID()) {
    case gfx::ColorSpace::TransferID::LINEAR_HDR:
      dataspace |= ADATASPACE_TRANSFER_LINEAR;
      return true;
    case gfx::ColorSpace::TransferID::PQ:
      dataspace |= ADATASPACE_TRANSFER_ST2084;
      return true;
    case gfx::ColorSpace::TransferID::HLG:
      dataspace |= ADATASPACE_TRANSFER_HLG;
      return true;
    case gfx::ColorSpace::TransferID::SRGB:
      dataspace |= ADATASPACE_TRANSFER_SRGB;
      return true;
    case gfx::ColorSpace::TransferID::BT709:
    case gfx::ColorSpace::TransferID::SMPTE170M:
      // We use SRGB for BT709 and SMPTE170M. See
      // |ColorSpace::GetTransferFunction()| and go/smpte170m-cursed for
      // details.
      dataspace |= ADATASPACE_TRANSFER_SRGB;
      return true;
    default: {
      skcms_TransferFunction trfn;
      // Detect scaled versions of sRGB and linear for HDR content.
      if (color_space.GetTransferFunction(&trfn)) {
        if (skia::IsScaledTransferFunction(SkNamedTransferFn::kSRGB, trfn,
                                           &extended_range_brightness_ratio)) {
          dataspace |= ADATASPACE_TRANSFER_SRGB;
          return true;
        }
        if (skia::IsScaledTransferFunction(SkNamedTransferFn::kLinear, trfn,
                                           &extended_range_brightness_ratio)) {
          dataspace |= ADATASPACE_TRANSFER_LINEAR;
          return true;
        }
      }
      return false;
    }
  }
}

bool SetDataSpaceRange(const gfx::ColorSpace& color_space,
                       float extended_range_brightness_ratio,
                       float desired_brightness_ratio,
                       ADataSpace& dataspace) {
  switch (color_space.GetRangeID()) {
    case gfx::ColorSpace::RangeID::FULL:
      if (extended_range_brightness_ratio > 1.f ||
          desired_brightness_ratio > 1.f) {
        dataspace |= ADATASPACE_RANGE_EXTENDED;
      } else {
        dataspace |= ADATASPACE_RANGE_FULL;
      }
      return true;
    case gfx::ColorSpace::RangeID::LIMITED:
      dataspace |= ADATASPACE_RANGE_LIMITED;
      return true;
    default:
      return false;
  };
}

SurfaceControl::TransactionStats ToTransactionStats(
    ASurfaceTransactionStats* stats) {
  SurfaceControl::TransactionStats transaction_stats;

  // In unit tests we don't have stats.
  if (!stats)
    return transaction_stats;

  transaction_stats.present_fence = base::ScopedFD(
      SurfaceControlMethods::Get().ASurfaceTransactionStats_getPresentFenceFdFn(
          stats));
  transaction_stats.latch_time =
      base::TimeTicks() +
      base::Nanoseconds(
          SurfaceControlMethods::Get().ASurfaceTransactionStats_getLatchTimeFn(
              stats));
  if (transaction_stats.latch_time == base::TimeTicks())
    transaction_stats.latch_time = base::TimeTicks::Now();

  ASurfaceControl** surface_controls = nullptr;
  size_t size = 0u;
  SurfaceControlMethods::Get().ASurfaceTransactionStats_getASurfaceControlsFn(
      stats, &surface_controls, &size);

  transaction_stats.surface_stats.reserve(size);
  for (size_t i = 0u; i < size; ++i) {
    ASurfaceControl* surface = UNSAFE_TODO(surface_controls[i]);
    if (!surface) {
      continue;
    }
    SurfaceControl::SurfaceStats& surface_stat =
        transaction_stats.surface_stats.emplace_back();
    surface_stat.surface = surface;
    int fence_fd = SurfaceControlMethods::Get()
                       .ASurfaceTransactionStats_getPreviousReleaseFenceFdFn(
                           stats, surface);
    if (fence_fd != -1) {
      surface_stat.fence = base::ScopedFD(fence_fd);
    }
  }
  SurfaceControlMethods::Get()
      .ASurfaceTransactionStats_releaseASurfaceControlsFn(surface_controls);

  return transaction_stats;
}

struct TransactionAckCtx {
  int id = 0;
  SurfaceControl::Transaction::OnCompleteCb callback;
  SurfaceControl::Transaction::OnCommitCb latch_callback;
};

uint64_t GetTraceIdForTransaction(int transaction_id) {
  // Xor with a mask to reduce likelihood of flow id collision with non-surface
  // tasks. First 64-bits of SHA256 hash of "SurfaceControl::Transaction",
  // interpreted as a big-endian integer. Python snippet:
  // hashlib.sha256(b'SurfaceControl::Transaction').hexdigest()[:16]
  constexpr uint64_t kMask = 0x11119f59bb2a2b31;
  return kMask ^ transaction_id;
}

// Note that the framework API states that this callback can be dispatched on
// any thread (in practice it should be a binder thread).
void OnTransactionCompletedOnAnyThread(void* context,
                                       ASurfaceTransactionStats* stats) {
  auto* ack_ctx = static_cast<TransactionAckCtx*>(context);
  auto transaction_stats = ToTransactionStats(stats);
  TRACE_EVENT_END("gpu,benchmark", /*"SurfaceControlTransaction"*/
                  perfetto::Track(ack_ctx->id));
  TRACE_EVENT(
      "toplevel.flow", "gfx::SurfaceControlTransaction completed",
      perfetto::TerminatingFlow::Global(GetTraceIdForTransaction(ack_ctx->id)));

  std::move(ack_ctx->callback).Run(std::move(transaction_stats));
  delete ack_ctx;
}

// Note that the framework API states that this callback can be dispatched on
// any thread (in practice it should be a binder thread).
void OnTransactiOnCommittedOnAnyThread(void* context,
                                       ASurfaceTransactionStats* stats) {
  auto* ack_ctx = static_cast<TransactionAckCtx*>(context);
  TRACE_EVENT_INSTANT("gpu,benchmark", "SurfaceControlTransaction committed");

  std::move(ack_ctx->latch_callback).Run();
  delete ack_ctx;
}

// Temporary Android 10-17 fallback when libandroid.so does not export
// ASurfaceTransaction_setSecure. Delete this class and its GetSetSecureFn()
// call site once minSdkVersion > SDK_VERSION_CINNAMON_BUN.
//
// SurfaceControl is loaded in many processes that never query SetSecure, so
// initialization is deferred until the first GetIfAvailable() call when the
// feature and SDK checks pass.
class LegacySetSecure {
 public:
  // Returns a function pointer matching ASurfaceTransaction_setSecure if the
  // fallback is enabled and resolved, or nullptr otherwise. Does not inspect
  // `failed_` so SupportsSetSecure() stays constant for the process lifetime.
  static pASurfaceTransaction_setSecure GetIfAvailable() {
    if (!IsAllowed()) {
      return nullptr;
    }
    return GetInstance().IsValid() ? &SetSecure : nullptr;
  }

 private:
  friend class base::NoDestructor<LegacySetSecure>;

  static LegacySetSecure& GetInstance() {
    static base::NoDestructor<LegacySetSecure> instance;
    return *instance;
  }

  static void SetSecure(ASurfaceTransaction* transaction,
                        ASurfaceControl* surface,
                        bool is_secure) {
    GetInstance().SetSecureImpl(transaction, surface, is_secure);
  }

  void SetSecureImpl(ASurfaceTransaction* transaction,
                     ASurfaceControl* surface,
                     bool is_secure) {
    if (failed_.load(std::memory_order_relaxed)) {
      return;
    }
    CHECK(transaction);
    CHECK(surface);

    // ASurfaceTransaction* and ASurfaceControl* alias the native pointers
    // accepted by SurfaceControl.nativeSetFlags(long, long, int, int).
    // 0x80 is SurfaceControl.SECURE / layer_state_t::eLayerSecure.
    constexpr int32_t kLayerFlagSecure = 0x80;
    const auto transaction_ptr =
        static_cast<int64_t>(reinterpret_cast<uintptr_t>(transaction));
    const auto surface_ptr =
        static_cast<int64_t>(reinterpret_cast<uintptr_t>(surface));
    const int32_t flags = is_secure ? kLayerFlagSecure : 0;

    JNIEnv* env = base::android::AttachCurrentThread();
    env->CallStaticVoidMethod(surface_control_class_.obj(), native_set_flags_,
                              transaction_ptr, surface_ptr, flags,
                              /*mask=*/kLayerFlagSecure);
    if (std::string error = ConsumeExceptionMessage(env);
        !error.empty() && !failed_.exchange(true, std::memory_order_relaxed)) {
      LOG(ERROR) << "LegacySetSecure: SurfaceControl.nativeSetFlags threw; "
                    "disabling fallback: "
                 << error;
    }
  }

  LegacySetSecure() {
    // ART's hidden-API check inspects Java frames on the calling thread's
    // stack. Resolving on a fresh native pthread has no Java frames, matching
    // base/android/input_hint_checker.cc.
    pthread_t thread;
    auto resolve_entry = [](void* arg) -> void* {
      JNIEnv* env =
          base::android::AttachCurrentThreadWithName("LegacySetSecure");
      static_cast<LegacySetSecure*>(arg)->ResolveOnNativeThread(env);
      jni_zero::DetachCurrentThread();
      return nullptr;
    };
    if (int err = pthread_create(&thread, nullptr, resolve_entry, this);
        err == 0) {
      pthread_join(thread, nullptr);
    } else {
      LOG(ERROR) << "LegacySetSecure: pthread_create failed: " << err;
    }
  }

  static std::string ConsumeExceptionMessage(JNIEnv* env) {
    if (!env->ExceptionCheck()) {
      return {};
    }
    jthrowable raw_throwable = env->ExceptionOccurred();
    env->ExceptionClear();
    if (!raw_throwable) {
      return "unknown exception";
    }
    return base::android::GetJavaExceptionInfo(
        env, base::android::ScopedJavaLocalRef<jthrowable>::Adopt(
                 env, raw_throwable));
  }

  static bool IsAllowed() {
    return base::android::IsJavaAvailable() && SurfaceControl::IsSupported() &&
           base::android::android_info::sdk_int() <=
               base::android::android_info::SDK_VERSION_CINNAMON_BUN &&
           base::FeatureList::IsEnabled(kAndroidSurfaceControlLegacySetSecure);
  }

  bool IsValid() const { return surface_control_class_ && native_set_flags_; }

  void ResolveOnNativeThread(JNIEnv* env) {
    jclass raw_class = env->FindClass("android/view/SurfaceControl");
    if (std::string error = ConsumeExceptionMessage(env);
        !error.empty() || !raw_class) {
      LOG(ERROR)
          << "LegacySetSecure: failed to find android/view/SurfaceControl"
          << (error.empty() ? "" : ": " + error);
      return;
    }
    auto local_class =
        base::android::ScopedJavaLocalRef<jclass>::Adopt(env, raw_class);

    jmethodID method_id =
        env->GetStaticMethodID(local_class.obj(), "nativeSetFlags", "(JJII)V");
    if (std::string error = ConsumeExceptionMessage(env);
        !error.empty() || !method_id) {
      LOG(ERROR)
          << "LegacySetSecure: failed to find SurfaceControl.nativeSetFlags"
          << (error.empty() ? "" : ": " + error);
      return;
    }
    surface_control_class_ =
        base::android::ScopedJavaGlobalRef<jclass>(env, local_class);
    native_set_flags_ = method_id;
  }

  base::android::ScopedJavaGlobalRef<jclass> surface_control_class_;
  jmethodID native_set_flags_ = nullptr;
  std::atomic<bool> failed_{false};
};

pASurfaceTransaction_setSecure GetNdkSetSecureFn() {
  if (!SurfaceControlMethods::Get().functions_loaded) {
    return nullptr;
  }
  // `ASurfaceTransaction_setSecure` targets API 38; pre-release builds report
  // `SDK_VERSION_CINNAMON_BUN`. Skip older SDKs and resolve lazily on first use
  // (without filtering `"REL"`, so QPR/trunk builds with the symbol still hit
  // it) to avoid missing-symbol `dlsym` stalls during GPU startup.
  // TODO(crbug.com/390223056): Use `LOAD_FUNCTION_MAYBE` once the API level is
  // final.
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_CINNAMON_BUN) {
    return nullptr;
  }
  static const pASurfaceTransaction_setSecure set_secure_fn = []() {
    void* main_dl_handle = dlopen("libandroid.so", RTLD_NOW | RTLD_NOLOAD);
    if (!main_dl_handle) {
      return static_cast<pASurfaceTransaction_setSecure>(nullptr);
    }
    return reinterpret_cast<pASurfaceTransaction_setSecure>(
        dlsym(main_dl_handle, "ASurfaceTransaction_setSecure"));
  }();
  return set_secure_fn;
}

pASurfaceTransaction_setSecure GetSetSecureFn() {
  if (auto fn = GetNdkSetSecureFn()) {
    return fn;
  }
  return LegacySetSecure::GetIfAvailable();
}

}  // namespace

// static
bool SurfaceControl::IsSupported() {
  // Disabled on Samsung devices due to a platform bug fixed in R.
  int min_sdk_version = base::android::android_info::SDK_VERSION_Q;
  if (base::EqualsCaseInsensitiveASCII(
          base::android::android_info::manufacturer(), "samsung")) {
    min_sdk_version = base::android::android_info::SDK_VERSION_R;
  }

  return base::android::android_info::sdk_int() >= min_sdk_version;
}

bool SurfaceControl::SupportsColorSpace(const gfx::ColorSpace& color_space) {
  float desired_brightness_ratio = 1.f;
  ADataSpace dataspace = ADATASPACE_UNKNOWN;
  float extended_range_brightness_ratio = 1.f;
  return ColorSpaceToADataSpace(color_space, desired_brightness_ratio,
                                dataspace, extended_range_brightness_ratio);
}

bool SurfaceControl::ColorSpaceToADataSpace(
    const gfx::ColorSpace& color_space,
    float desired_brightness_ratio,
    ADataSpace& out_dataspace,
    float& out_extended_range_brightness_ratio) {
  out_dataspace = ADATASPACE_UNKNOWN;
  out_extended_range_brightness_ratio = 1.f;

  if (!color_space.IsValid()) {
    out_dataspace = ADATASPACE_SRGB;
    return true;
  }

  if (base::android::android_info::sdk_int() >=
      base::android::android_info::SDK_VERSION_S) {
    if (color_space == gfx::ColorSpace::CreateExtendedSRGB()) {
      out_dataspace = ADATASPACE_STANDARD_BT709 | ADATASPACE_TRANSFER_SRGB |
                      ADATASPACE_RANGE_EXTENDED;
      return true;
    }

    ADataSpace dataspace = ADATASPACE_UNKNOWN;
    float extended_range_brightness_ratio = 1.f;
    if (!SetDataSpaceStandard(color_space, dataspace)) {
      return false;
    }
    if (!SetDataSpaceTransfer(color_space, dataspace,
                              extended_range_brightness_ratio)) {
      return false;
    }
    if (!SetDataSpaceRange(color_space, extended_range_brightness_ratio,
                           desired_brightness_ratio, dataspace)) {
      return false;
    }
    out_dataspace = dataspace;
    out_extended_range_brightness_ratio = extended_range_brightness_ratio;
    return true;
  }

  if (!color_space.IsValid() || color_space == gfx::ColorSpace::CreateSRGB()) {
    out_dataspace = ADATASPACE_SRGB;
    return true;
  }

  if (color_space == gfx::ColorSpace::CreateSRGBLinear()) {
    out_dataspace = ADATASPACE_SCRGB_LINEAR;
    return true;
  }

  if (color_space == gfx::ColorSpace::CreateDisplayP3D65()) {
    out_dataspace = ADATASPACE_DISPLAY_P3;
    return true;
  }

  return false;
}

uint64_t SurfaceControl::RequiredUsage() {
  if (!IsSupported())
    return 0u;
  return g_agb_required_usage_bits;
}

void SurfaceControl::EnableQualcommUBWC() {
  g_agb_required_usage_bits |= AHARDWAREBUFFER_USAGE_VENDOR_0;
}

bool SurfaceControl::SupportsSetFrameRate() {
  return base::android::android_info::sdk_int() >=
         base::android::android_info::SDK_VERSION_R;
}

bool SurfaceControl::SupportsOnCommit() {
  return base::android::android_info::sdk_int() >=
         base::android::android_info::SDK_VERSION_S;
}

bool SurfaceControl::SupportsFrameRateCompatAtLeast() {
  return SupportsSetFrameRate() &&
         base::android::android_info::sdk_int() >=
             base::android::android_info::SDK_VERSION_BAKLAVA;
}

bool SurfaceControl::SupportsSetFrameTimeline() {
  return base::android::android_info::sdk_int() >=
         base::android::android_info::SDK_VERSION_T;
}

bool SurfaceControl::SupportsSurfacelessControl() {
  return base::android::android_info::sdk_int() >=
         base::android::android_info::SDK_VERSION_U;
}

bool SurfaceControl::SupportsSetEnableBackPressure() {
  return base::android::android_info::sdk_int() >=
         base::android::android_info::SDK_VERSION_S;
}

bool SurfaceControl::SupportsSetSecure() {
  return GetSetSecureFn() != nullptr;
}

void SurfaceControl::SetStubImplementationForTesting() {
  SurfaceControlMethods::GetImpl(/*load_functions=*/false).InitWithStubs();
}

void SurfaceControl::ApplyTransaction(ASurfaceTransaction* transaction) {
  SurfaceControlMethods::Get().ASurfaceTransaction_applyFn(transaction);
}

scoped_refptr<SurfaceControl::Surface> SurfaceControl::Surface::WrapUnowned(
    ASurfaceControl* surface) {
  scoped_refptr<SurfaceControl::Surface> result =
      base::MakeRefCounted<SurfaceControl::Surface>();
  result->surface_ = surface;
  return result;
}

SurfaceControl::Surface::Surface() = default;

SurfaceControl::Surface::Surface(const Surface& parent, const char* name) {
  owned_surface_ = SurfaceControlMethods::Get().ASurfaceControl_createFn(
      parent.surface(), name);
  if (!owned_surface_)
    LOG(ERROR) << "Failed to create ASurfaceControl : " << name;
  surface_ = owned_surface_;
}

SurfaceControl::Surface::Surface(ANativeWindow* parent, const char* name) {
  owned_surface_ =
      SurfaceControlMethods::Get().ASurfaceControl_createFromWindowFn(parent,
                                                                      name);
  if (!owned_surface_)
    LOG(ERROR) << "Failed to create ASurfaceControl : " << name;
  surface_ = owned_surface_;
}

SurfaceControl::Surface::Surface(
    JNIEnv* env,
    const base::android::JavaRef<jobject>& j_surface_control) {
  CHECK(SurfaceControlMethods::Get().ASurfaceControl_fromJavaFn);
  owned_surface_ = SurfaceControlMethods::Get().ASurfaceControl_fromJavaFn(
      env, j_surface_control.obj());
  if (!owned_surface_) {
    LOG(ERROR) << "Failed to obtain ASurfaceControl from java";
    return;
  }
  surface_ = owned_surface_;
}

SurfaceControl::Surface::~Surface() {
  if (owned_surface_)
    SurfaceControlMethods::Get().ASurfaceControl_releaseFn(owned_surface_);
}

SurfaceControl::SurfaceStats::SurfaceStats() = default;
SurfaceControl::SurfaceStats::~SurfaceStats() = default;

SurfaceControl::SurfaceStats::SurfaceStats(SurfaceStats&& other) = default;
SurfaceControl::SurfaceStats& SurfaceControl::SurfaceStats::operator=(
    SurfaceStats&& other) = default;

SurfaceControl::TransactionStats::TransactionStats() = default;
SurfaceControl::TransactionStats::~TransactionStats() = default;

SurfaceControl::TransactionStats::TransactionStats(TransactionStats&& other) =
    default;
SurfaceControl::TransactionStats& SurfaceControl::TransactionStats::operator=(
    TransactionStats&& other) = default;

SurfaceControl::Transaction::Transaction()
    : id_(g_next_transaction_id.GetNext()) {
  transaction_ = SurfaceControlMethods::Get().ASurfaceTransaction_createFn();
  DCHECK(transaction_);
}

SurfaceControl::Transaction::~Transaction() {
  DestroyIfNeeded();
}

void SurfaceControl::Transaction::DestroyIfNeeded() {
  if (!transaction_)
    return;
  if (need_to_apply_)
    SurfaceControlMethods::Get().ASurfaceTransaction_applyFn(transaction_);
  SurfaceControlMethods::Get().ASurfaceTransaction_deleteFn(transaction_);
  transaction_ = nullptr;
}

SurfaceControl::Transaction::Transaction(Transaction&& other)
    : id_(other.id_),
      transaction_(other.transaction_),
      on_commit_cb_(std::move(other.on_commit_cb_)),
      on_complete_cb_(std::move(other.on_complete_cb_)),
      need_to_apply_(other.need_to_apply_) {
  other.transaction_ = nullptr;
  other.id_ = 0;
  other.need_to_apply_ = false;
}

SurfaceControl::Transaction& SurfaceControl::Transaction::operator=(
    Transaction&& other) {
  if (this == &other)
    return *this;

  DestroyIfNeeded();

  transaction_ = other.transaction_;
  id_ = other.id_;
  on_commit_cb_ = std::move(other.on_commit_cb_);
  on_complete_cb_ = std::move(other.on_complete_cb_);
  need_to_apply_ = other.need_to_apply_;

  other.transaction_ = nullptr;
  other.id_ = 0;
  other.need_to_apply_ = false;
  return *this;
}

void SurfaceControl::Transaction::SetVisibility(const Surface& surface,
                                                bool show) {
  SurfaceControlMethods::Get().ASurfaceTransaction_setVisibilityFn(
      transaction_, surface.surface(), show);
}

void SurfaceControl::Transaction::SetZOrder(const Surface& surface, int32_t z) {
  SurfaceControlMethods::Get().ASurfaceTransaction_setZOrderFn(
      transaction_, surface.surface(), z);
}

void SurfaceControl::Transaction::SetBuffer(const Surface& surface,
                                            AHardwareBuffer* buffer,
                                            base::ScopedFD fence_fd) {
  SurfaceControlMethods::Get().ASurfaceTransaction_setBufferFn(
      transaction_, surface.surface(), buffer,
      fence_fd.is_valid() ? fence_fd.release() : -1);
  // In T OS, setBuffer call setOnComplete internally, so Apply() is required to
  // decrease ref count of SurfaceControl.
  // TODO(crbug.com/40249006): remove this if AOSP fix the issue
  if (base::android::android_info::sdk_int() >=
      base::android::android_info::SDK_VERSION_T) {
    need_to_apply_ = true;
  }
}

void SurfaceControl::Transaction::SetGeometry(const Surface& surface,
                                              const gfx::Rect& src,
                                              const gfx::Rect& dst,
                                              gfx::OverlayTransform transform) {
  SurfaceControlMethods::Get().ASurfaceTransaction_setGeometryFn(
      transaction_, surface.surface(), RectToARect(src), RectToARect(dst),
      OverlayTransformToWindowTransform(transform));
}

void SurfaceControl::Transaction::SetPosition(const Surface& surface,
                                              const gfx::Point& position) {
  CHECK(SurfaceControlMethods::Get().ASurfaceTransaction_setPositionFn);
  SurfaceControlMethods::Get().ASurfaceTransaction_setPositionFn(
      transaction_, surface.surface(), position.x(), position.y());
}

void SurfaceControl::Transaction::SetScale(const Surface& surface,
                                           const float sx,
                                           float sy) {
  CHECK(SurfaceControlMethods::Get().ASurfaceTransaction_setScaleFn);
  SurfaceControlMethods::Get().ASurfaceTransaction_setScaleFn(
      transaction_, surface.surface(), sx, sy);
}

void SurfaceControl::Transaction::SetCrop(const Surface& surface,
                                          const gfx::Rect& rect) {
  CHECK(SurfaceControlMethods::Get().ASurfaceTransaction_setCropFn);
  SurfaceControlMethods::Get().ASurfaceTransaction_setCropFn(
      transaction_, surface.surface(), RectToARect(rect));
}

void SurfaceControl::Transaction::SetFrameTimelineId(int64_t vsync_id) {
  CHECK(SurfaceControlMethods::Get().ASurfaceTransaction_setFrameTimelineFn);
  SurfaceControlMethods::Get().ASurfaceTransaction_setFrameTimelineFn(
      transaction_, vsync_id);
}

void SurfaceControl::Transaction::SetOpaque(const Surface& surface,
                                            bool opaque) {
  int8_t transparency = opaque ? ASURFACE_TRANSACTION_TRANSPARENCY_OPAQUE
                               : ASURFACE_TRANSACTION_TRANSPARENCY_TRANSLUCENT;
  SurfaceControlMethods::Get().ASurfaceTransaction_setBufferTransparencyFn(
      transaction_, surface.surface(), transparency);
}

void SurfaceControl::Transaction::SetDamageRect(const Surface& surface,
                                                const gfx::Rect& rect) {
  // SF will reject the transaction if the damage rect is empty.
  CHECK(!rect.IsEmpty());
  auto a_rect = RectToARect(rect);
  SurfaceControlMethods::Get().ASurfaceTransaction_setDamageRegionFn(
      transaction_, surface.surface(), &a_rect, 1u);
}

void SurfaceControl::Transaction::SetColorSpace(
    const Surface& surface,
    const ColorSpace& color_space,
    const HDRMetadata& metadata,
    float desired_brightness_ratio) {
  // Populate the data space and brightness ratios.
  ADataSpace data_space = ADATASPACE_UNKNOWN;
  float extended_range_brightness_ratio = 1.f;
  if (!SurfaceControlMethods::Get()
           .ASurfaceTransaction_setExtendedRangeBrightnessFn) {
    // Without ASurfaceTransaction_setExtendedRangeBrightness, HDR headroom
    // cannot be requested.
    desired_brightness_ratio = 1.f;
  }
  ColorSpaceToADataSpace(color_space, desired_brightness_ratio, data_space,
                         extended_range_brightness_ratio);

  // Log the data space in crash keys for debugging crbug.com/997592.
  static auto* kCrashKey = base::debug::AllocateCrashKeyString(
      "data_space_for_buffer", base::debug::CrashKeySize::Size256);
  auto crash_key_value = base::NumberToString(data_space);
  base::debug::ScopedCrashKeyString scoped_crash_key(kCrashKey,
                                                     crash_key_value);

  SurfaceControlMethods::Get().ASurfaceTransaction_setBufferDataSpaceFn(
      transaction_, surface.surface(), data_space);

  const bool extended_range =
      (data_space & ADATASPACE_RANGE_MASK) == ADATASPACE_RANGE_EXTENDED;

  // Set the HDR metadata for not extended SRGB case.
  if (!extended_range) {
    if (metadata.HasCLLI()) {
      const auto& clli = metadata.GetCLLI();
      AHdrMetadata_cta861_3 cta861_3 = {
          .maxContentLightLevel = clli.fMaxCLL,
          .maxFrameAverageLightLevel = clli.fMaxFALL};
      SurfaceControlMethods::Get()
          .ASurfaceTransaction_setHdrMetadata_cta861_3Fn(
              transaction_, surface.surface(), &cta861_3);
    }

    if (metadata.HasMDCV()) {
      const auto& mdcv = metadata.GetMDCV();
      const auto& primaries = mdcv.fDisplayPrimaries;
      AHdrMetadata_smpte2086 smpte2086 = {
          .displayPrimaryRed = {.x = primaries.fRX, .y = primaries.fRY},
          .displayPrimaryGreen = {.x = primaries.fGX, .y = primaries.fGY},
          .displayPrimaryBlue = {.x = primaries.fBX, .y = primaries.fBY},
          .whitePoint = {.x = primaries.fWX, .y = primaries.fWY},
          .maxLuminance = mdcv.fMaximumDisplayMasteringLuminance,
          .minLuminance = mdcv.fMinimumDisplayMasteringLuminance};
      SurfaceControlMethods::Get()
          .ASurfaceTransaction_setHdrMetadata_smpte2086Fn(
              transaction_, surface.surface(), &smpte2086);
    }
  } else {
    SurfaceControlMethods::Get().ASurfaceTransaction_setHdrMetadata_cta861_3Fn(
        transaction_, surface.surface(), nullptr);
    SurfaceControlMethods::Get().ASurfaceTransaction_setHdrMetadata_smpte2086Fn(
        transaction_, surface.surface(), nullptr);
  }

  // Set brightness points for extended range.
  if (extended_range) {
    CHECK(SurfaceControlMethods::Get()
              .ASurfaceTransaction_setExtendedRangeBrightnessFn);
    SurfaceControlMethods::Get()
        .ASurfaceTransaction_setExtendedRangeBrightnessFn(
            transaction_, surface.surface(), extended_range_brightness_ratio,
            desired_brightness_ratio);
  } else {
    // If extended range brightness is supported, we need reset it to default
    // values.
    if (SurfaceControlMethods::Get()
            .ASurfaceTransaction_setExtendedRangeBrightnessFn) {
      SurfaceControlMethods::Get()
          .ASurfaceTransaction_setExtendedRangeBrightnessFn(
              transaction_, surface.surface(), 1.0f, 1.0f);
    }
  }
}

void SurfaceControl::Transaction::SetFrameRate(
    const Surface& surface,
    SurfaceControlFrameRate frame_rate) {
  CHECK(SurfaceControlMethods::Get().ASurfaceTransaction_setFrameRateFn);
  int8_t compatibility = ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_FIXED_SOURCE;
  switch (frame_rate.compatibility) {
    case gfx::SurfaceControlFrameRateCompatibility::kFixedSource:
      compatibility = ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_FIXED_SOURCE;
      break;
    case gfx::SurfaceControlFrameRateCompatibility::kAtLeast:
      if (SupportsFrameRateCompatAtLeast()) {
        // Temporary hard code value until Android B NDK is available.
        constexpr int8_t ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_AT_LEAST = 2u;
        compatibility = ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_AT_LEAST;
      } else {
        compatibility = ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_FIXED_SOURCE;
      }
      break;
  }

  SurfaceControlMethods::Get().ASurfaceTransaction_setFrameRateFn(
      transaction_, surface.surface(), frame_rate.frame_rate, compatibility);
}

void SurfaceControl::Transaction::SetParent(const Surface& surface,
                                            Surface* new_parent) {
  SurfaceControlMethods::Get().ASurfaceTransaction_reparentFn(
      transaction_, surface.surface(),
      new_parent ? new_parent->surface() : nullptr);
}

void SurfaceControl::Transaction::SetOnCompleteCb(
    OnCompleteCb cb,
    scoped_refptr<base::SingleThreadTaskRunner> task_runner) {
  TRACE_EVENT("toplevel.flow",
              "gfx::SurfaceControl::Transaction::SetOnCompleteCb",
              perfetto::Flow::Global(GetTraceIdForTransaction(id_)));

  DCHECK(!on_complete_cb_);
  on_complete_cb_ = base::BindPostTask(std::move(task_runner), std::move(cb));
}

void SurfaceControl::Transaction::SetOnCommitCb(
    OnCommitCb cb,
    scoped_refptr<base::SingleThreadTaskRunner> task_runner) {
  DCHECK(!on_commit_cb_);
  on_commit_cb_ = base::BindPostTask(std::move(task_runner), std::move(cb));
}

void SurfaceControl::Transaction::Apply() {
  TRACE_EVENT_BEGIN("gpu,benchmark", "SurfaceControlTransaction",
                    perfetto::Track(id_));

  PrepareCallbacks();
  SurfaceControlMethods::Get().ASurfaceTransaction_applyFn(transaction_);
  need_to_apply_ = false;
}

ASurfaceTransaction* SurfaceControl::Transaction::GetTransaction() {
  PrepareCallbacks();
  need_to_apply_ = false;
  return transaction_;
}

void SurfaceControl::Transaction::PrepareCallbacks() {
  if (on_commit_cb_) {
    TransactionAckCtx* ack_ctx = new TransactionAckCtx;
    ack_ctx->latch_callback = std::move(on_commit_cb_);
    ack_ctx->id = id_;

    SurfaceControlMethods::Get().ASurfaceTransaction_setOnCommitFn(
        transaction_, ack_ctx, &OnTransactiOnCommittedOnAnyThread);
    // setOnCommit and setOnComplete increase ref count of SurfaceControl and
    // Apply() is required to decrease the ref count.
    need_to_apply_ = true;
  }

  if (on_complete_cb_) {
    TransactionAckCtx* ack_ctx = new TransactionAckCtx;
    ack_ctx->callback = std::move(on_complete_cb_);
    ack_ctx->id = id_;

    SurfaceControlMethods::Get().ASurfaceTransaction_setOnCompleteFn(
        transaction_, ack_ctx, &OnTransactionCompletedOnAnyThread);
    need_to_apply_ = true;
  }
}

void SurfaceControl::Transaction::SetEnableBackPressure(const Surface& surface,
                                                        bool enable) {
  SurfaceControlMethods::Get().ASurfaceTransaction_setEnableBackPressureFn(
      transaction_, surface.surface(), enable);
}

void SurfaceControl::Transaction::SetSecure(const Surface& surface,
                                            bool is_secure) {
  auto set_secure_fn = GetSetSecureFn();
  CHECK(set_secure_fn);
  set_secure_fn(transaction_, surface.surface(), is_secure);
}

}  // namespace gfx

// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_BASE_KEY_SYSTEMS_IMPL_H_
#define MEDIA_BASE_KEY_SYSTEMS_IMPL_H_

#include <stdint.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/no_destructor.h"
#include "base/threading/thread_checker.h"
#include "media/base/decrypt_config.h"
#include "media/base/eme_constants.h"
#include "media/base/key_system_info.h"
#include "media/base/key_systems.h"
#include "media/base/media_export.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"

namespace media {

// Tells the browser that `key_system` was queried, so that it starts the lazy
// capability checks of that key system.
using RequestKeySystemCapabilitiesCB =
    base::RepeatingCallback<void(const std::string& key_system)>;

// An implementation of KeySystems that provides functionality to query
// registered key systems.
class MEDIA_EXPORT KeySystemsImpl : public KeySystems {
 public:
  // `request_cb`, if non-null, is run every time a non-empty, non-ClearKey
  // key system is passed to UpdateIfNeeded().
  explicit KeySystemsImpl(
      RequestKeySystemCapabilitiesCB request_cb = base::NullCallback());
  ~KeySystemsImpl() override;

  KeySystemsImpl(const KeySystemsImpl&) = delete;
  KeySystemsImpl& operator=(const KeySystemsImpl&) = delete;

  // Called by the owner whenever the supported key systems change.
  // `key_systems` contains key systems with known capabilities, and
  // `pending_key_systems` contains key systems whose capability checks have not
  // finished yet.
  //
  // For non-ClearKey queries, UpdateIfNeeded() defers its `done_cb` until
  // this method has been called at least once (or once after
  // ResetPendingUpdates()) and the queried key system is no longer in
  // `pending_key_systems`.
  void OnSupportedKeySystemsUpdated(
      KeySystemInfos key_systems,
      base::flat_set<std::string> pending_key_systems);

  // Called by the owner when updates stop coming, e.g. because their
  // connection is gone. The next update starts over:
  // - UpdateIfNeeded() waits for that update, like before the first one.
  // - Until then, the key systems known so far stay usable, e.g. by a MediaKeys
  //   object created earlier.
  // - UpdateIfNeeded() callbacks that are still waiting are run asynchronously,
  //   with the key systems known so far.
  void ResetPendingUpdates();

  // Implementation of KeySystems interface.
  void UpdateIfNeeded(const std::string& key_system,
                      base::OnceClosure done_cb) override;
  std::string GetBaseKeySystemName(
      const std::string& key_system) const override;
  bool IsSupportedKeySystem(const std::string& key_system) const override;
  bool ShouldUseBaseKeySystemName(const std::string& key_system) const override;
  bool CanUseAesDecryptor(const std::string& key_system) const override;
  bool IsSupportedInitDataType(const std::string& key_system,
                               EmeInitDataType init_data_type) const override;
  EmeConfig::Rule GetEncryptionSchemeConfigRule(
      const std::string& key_system,
      EncryptionScheme encryption_scheme) const override;
  EmeConfig::Rule GetContentTypeConfigRule(
      const std::string& key_system,
      EmeMediaType media_type,
      const std::string& container_mime_type,
      const std::vector<std::string>& codecs) const override;
  EmeConfig::Rule GetRobustnessConfigRule(
      const std::string& key_system,
      EmeMediaType media_type,
      const std::string& requested_robustness,
      const bool* hw_secure_requirement) const override;
  EmeConfig::Rule GetPersistentLicenseSessionSupport(
      const std::string& key_system) const override;
  EmeFeatureSupport GetPersistentStateSupport(
      const std::string& key_system) const override;
  EmeFeatureSupport GetDistinctiveIdentifierSupport(
      const std::string& key_system) const override;

  // These functions are for testing purpose only.
  void AddCodecMaskForTesting(EmeMediaType media_type,
                              const std::string& codec,
                              uint32_t mask);
  void AddMimeTypeCodecMaskForTesting(const std::string& mime_type,
                                      uint32_t mask);

 private:
  using MimeTypeToCodecsMap = absl::flat_hash_map<std::string, SupportedCodecs>;
  using CodecMap = absl::flat_hash_map<std::string, EmeCodec>;
  using InitDataTypesMap = absl::flat_hash_map<std::string, EmeInitDataType>;

  void Initialize();

  void ProcessSupportedKeySystems(KeySystemInfos key_systems);

  const KeySystemInfo* GetKeySystemInfo(const std::string& key_system) const;

  // Returns whether a capability query for `key_system` is pending.
  bool IsKeySystemPending(const std::string& key_system) const;

  void RegisterMimeType(const std::string& mime_type, SupportedCodecs codecs);
  bool IsValidMimeTypeCodecsCombination(const std::string& mime_type,
                                        SupportedCodecs codecs) const;

  // TODO(crbug.com/40386158): Separate container enum from codec mask value.
  // Potentially pass EmeMediaType and a container enum.
  SupportedCodecs GetCodecMaskForMimeType(
      const std::string& container_mime_type) const;

  // Converts a full `codec_string` (e.g. vp09.02.10.10) to an EmeCodec. Returns
  // EME_CODEC_NONE is the |codec_string| is invalid or not supported by EME.
  EmeCodec GetEmeCodecForString(EmeMediaType media_type,
                                const std::string& container_mime_type,
                                const std::string& codec_string) const;

  // True until the first OnSupportedKeySystemsUpdated() call (or again after
  // ResetPendingUpdates()).
  bool awaiting_initial_update_ = true;

  // Pending UpdateIfNeeded() callbacks, with the key system each is waiting on.
  std::vector<std::pair<std::string, base::OnceClosure>> pending_callbacks_;

  // Key systems with a pending capability check (not started yet or still in
  // progress). UpdateIfNeeded() waits for them.
  // TODO(crbug.com/489920801): Consider keeping the pending state in
  // KeySystemInfo instead of in a separate set.
  base::flat_set<std::string> pending_key_systems_;

  // Supported key systems. An entry can also be in `pending_key_systems_` if a
  // previously reported key system later gained a pending check; see
  // ProcessSupportedKeySystems().
  KeySystemInfos key_system_info_vector_;

  // This member should only be modified by RegisterMimeType().
  MimeTypeToCodecsMap mime_type_to_codecs_map_;

  // For unit test only.
  CodecMap codec_map_for_testing_;

  SupportedCodecs audio_codec_mask_ = EME_CODEC_AUDIO_ALL;
  SupportedCodecs video_codec_mask_ = EME_CODEC_VIDEO_ALL;

  // Makes sure all methods are called from the same thread.
  base::ThreadChecker thread_checker_;

  RequestKeySystemCapabilitiesCB request_key_system_capabilities_cb_;
};

}  // namespace media

#endif  // MEDIA_BASE_KEY_SYSTEMS_IMPL_H_

// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_BASE_ANDROID_MEDIA_DRM_BRIDGE_H_
#define MEDIA_BASE_ANDROID_MEDIA_DRM_BRIDGE_H_

#include <jni.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/gtest_prod_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner_helpers.h"
#include "base/types/expected.h"
#include "base/types/pass_key.h"
#include "base/version.h"
#include "media/base/android/media_crypto_context.h"
#include "media/base/android/media_crypto_context_impl.h"
#include "media/base/android/media_drm_storage_bridge.h"
#include "media/base/android/media_jni_headers/MediaDrmBridge_shared_jni.h"
#include "media/base/callback_registry.h"
#include "media/base/cdm_context.h"
#include "media/base/cdm_factory.h"
#include "media/base/cdm_promise.h"
#include "media/base/cdm_promise_adapter.h"
#include "media/base/content_decryption_module.h"
#include "media/base/media_drm_storage.h"
#include "media/base/media_export.h"
#include "media/base/provision_fetcher.h"
#include "media/base/status.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/origin.h"

namespace base {
class SingleThreadTaskRunner;
}

namespace media {

class MediaDrmBridgeDelegate;

// Implements a CDM using Android MediaDrm API.
//
// Thread Safety:
//
// This class lives on the thread where it is created. All methods must be
// called on the `task_runner_` except for the `RegisterEventCB()` and
// `SetMediaCryptoReadyCB()`, which can be called on any thread.

class MEDIA_EXPORT MediaDrmBridge : public ContentDecryptionModule,
                                    public CdmContext {
 public:
  // See android.media.MediaDrm.SecurityLevel.
  enum SecurityLevel {
    SECURITY_LEVEL_UNKNOWN = 0,
    SECURITY_LEVEL_SW_SECURE_CRYPTO = 1,
    SECURITY_LEVEL_SW_SECURE_DECODE = 2,
    SECURITY_LEVEL_HW_SECURE_CRYPTO = 3,
    SECURITY_LEVEL_HW_SECURE_DECODE = 4,
    SECURITY_LEVEL_HW_SECURE_ALL = 5,
  };

  // MediaDrm system codes. These are used to keep track of failures in
  // MediaDrm. As they are reported as system codes, the numbers must be
  // different than those reported by other CDMs and CdmPromise::SystemCode.
  // These are reported to UMA server. Do not renumber or reuse values.
  // GENERATED_JAVA_ENUM_PACKAGE: org.chromium.media
  enum class MediaDrmSystemCode {
    MIN_VALUE = 1100000,  // To avoid conflict with other reported system codes.
    SET_SERVER_CERTIFICATE_FAILED = MIN_VALUE,
    NO_MEDIA_DRM,
    INVALID_SESSION_ID,
    NOT_PROVISIONED,
    CREATE_SESSION_FAILED,
    OPEN_SESSION_FAILED,
    UPDATE_FAILED,
    NOT_PERSISTENT_LICENSE,
    SET_KEY_TYPE_RELEASE_FAILED,
    GET_KEY_REQUEST_FAILED,
    KEY_UPDATE_FAILED,
    GET_KEY_RELEASE_REQUEST_FAILED,
    DENIED_BY_SERVER,
    ILLEGAL_STATE,
    MAX_VALUE = ILLEGAL_STATE,
  };

  // Errors that can occur when creating a MediaDrmBridge Java object.
  // GENERATED_JAVA_ENUM_PACKAGE: org.chromium.media
  enum class MediaDrmCreateError {
    MIN_VALUE = 0,
    SUCCESS = MIN_VALUE,
    UNSUPPORTED_DRM_SCHEME,
    MEDIADRM_ILLEGAL_ARGUMENT,
    MEDIADRM_ILLEGAL_STATE,
    FAILED_SECURITY_LEVEL,
    FAILED_SECURITY_ORIGIN,
    FAILED_MEDIA_CRYPTO_SESSION,
    FAILED_TO_START_PROVISIONING,
    FAILED_MEDIA_CRYPTO_CREATE,
    UNSUPPORTED_MEDIACRYPTO_SCHEME,
    MAX_VALUE = UNSUPPORTED_MEDIACRYPTO_SCHEME,
  };

  // Reasons for CDM session closed unique to MediaDrm.
  // GENERATED_JAVA_ENUM_PACKAGE: org.chromium.media
  enum class MediaDrmCdmSessionClosedReason {
    CLOSE = 0,
    SESSION_RECLAIMED = 1,
    SESSION_LOST = 2,
    MAX_VALUE = SESSION_LOST,
  };

  using MediaCryptoReadyCB = MediaCryptoContext::MediaCryptoReadyCB;
  using CdmCreationResult =
      base::expected<scoped_refptr<MediaDrmBridge>, CreateCdmStatus>;
  using GetVersionResult = base::expected<base::Version, CreateCdmStatus>;

  // Checks whether |key_system| is supported.
  static bool IsKeySystemSupported(const std::string& key_system);

  using SupportedContainers = base::flat_set<std::string>;

  // Returns the supported container MIME types (e.g. "video/webm", "video/mp4")
  // for the specified |key_system| and |security_level|.
  static SupportedContainers GetSupportedContainers(
      const std::string& key_system,
      SecurityLevel security_level = SECURITY_LEVEL_UNKNOWN);

  static bool IsPersistentLicenseTypeSupported(const std::string& key_system);

  // Returns the list of the platform-supported key system names that
  // are not handled by Chrome explicitly.
  static std::vector<std::string> GetPlatformKeySystemNames();

  // Returns the scheme UUID for |key_system|.
  static std::vector<uint8_t> GetUUID(const std::string& key_system);

  // Gets the current version for `key_system`. Returns an error if unable
  // to create a MediaDrm object, signifying that the device does not support
  // `security_level`. For key systems other than Widevine, base::Version() is
  // returned. Note, this may be invalid.
  static GetVersionResult MaybeGetVersion(
      const std::string& key_system,
      MediaDrmBridge::SecurityLevel security_level);

  // Same as Create() except that no session callbacks are provided. This is
  // used when we need to use MediaDrmBridge without creating any sessions.
  //
  // |create_fetcher_cb| can be empty when we don't want origin provision
  // to happen, e.g. when unprovision the origin.
  static CdmCreationResult CreateWithoutSessionSupport(
      const std::string& key_system,
      const std::string& origin_id,
      SecurityLevel security_level,
      const std::string& message,
      CreateFetcherCB create_fetcher_cb);

  // Constructs a MediaDrmBridge for |scheme_uuid| and |security_level|. The
  // default security level will be used if |security_level| is
  // SECURITY_LEVEL_DEFAULT.
  //
  // |origin_id| is a random string that can identify an origin.
  //
  // If |requires_media_crypto| is true, MediaCrypto is expected to be created
  // and notified via MediaCryptoReadyCB set in SetMediaCryptoReadyCB(). This
  // may trigger the provisioning process. Before MediaCrypto is notified, no
  // other methods should be called.
  // TODO(xhwang): It's odd to rely on MediaCryptoReadyCB. Maybe we should add a
  // dedicated Initialize() method.
  //
  // If |requires_media_crypto| is false, MediaCrypto will not be created. This
  // object cannot be used for playback, but can be used to unprovision the
  // device/origin via Unprovision(). Sessions are not created in this mode.
  MediaDrmBridge(base::PassKey<MediaDrmBridge>,
                 const std::vector<uint8_t>& scheme_uuid,
                 const std::string& origin_id,
                 SecurityLevel security_level,
                 const std::string& message,
                 bool requires_media_crypto,
                 std::unique_ptr<MediaDrmStorageBridge> storage,
                 const CreateFetcherCB& create_fetcher_cb,
                 const SessionMessageCB& session_message_cb,
                 const SessionClosedCB& session_closed_cb,
                 const SessionKeysChangeCB& session_keys_change_cb,
                 const SessionExpirationUpdateCB& session_expiration_update_cb);
  MediaDrmBridge(const MediaDrmBridge&) = delete;
  MediaDrmBridge& operator=(const MediaDrmBridge&) = delete;

  // ContentDecryptionModule implementation.
  void SetServerCertificate(const std::vector<uint8_t>& certificate,
                            std::unique_ptr<SimpleCdmPromise> promise) override;
  void GetStatusForPolicy(
      HdcpVersion min_hdcp_version,
      std::unique_ptr<KeyStatusCdmPromise> promise) override;
  void CreateSessionAndGenerateRequest(
      CdmSessionType session_type,
      EmeInitDataType init_data_type,
      const std::vector<uint8_t>& init_data,
      std::unique_ptr<NewSessionCdmPromise> promise) override;
  void LoadSession(CdmSessionType session_type,
                   const std::string& session_id,
                   std::unique_ptr<NewSessionCdmPromise> promise) override;
  void UpdateSession(const std::string& session_id,
                     const std::vector<uint8_t>& response,
                     std::unique_ptr<SimpleCdmPromise> promise) override;
  void CloseSession(const std::string& session_id,
                    std::unique_ptr<SimpleCdmPromise> promise) override;
  void RemoveSession(const std::string& session_id,
                     std::unique_ptr<SimpleCdmPromise> promise) override;
  CdmContext* GetCdmContext() override;
  void DeleteOnCorrectThread() const override;

  // CdmContext implementation.
  std::unique_ptr<CallbackRegistration> RegisterEventCB(
      EventCB event_cb) override;
  MediaCryptoContext* GetMediaCryptoContext() override;

  // Provision the origin bound with |this|. |provisioning_complete_cb| will be
  // called asynchronously to indicate whether this was successful or not.
  // MediaDrmBridge must be created with a valid origin ID.
  void Provision(base::OnceCallback<void(bool)> provisioning_complete_cb);

  // Unprovision the origin bound with |this|. This will remove the cert for
  // current origin and leave the offline licenses in invalid state (offline
  // licenses can't be used anymore).
  //
  // MediaDrmBridge must be created with a valid origin ID without session
  // support. This function won't touch persistent storage.
  void Unprovision();

  // Helper function to determine whether a secure decoder is required for the
  // video playback.
  bool IsSecureCodecRequired();

  MediaDrmStorageBridge* storage() const { return storage_.get(); }

  // Helper functions to resolve promises.
  void ResolvePromise(uint32_t promise_id);
  void ResolvePromiseWithSession(uint32_t promise_id,
                                 const std::string& session_id);
  void ResolvePromiseWithKeyStatus(uint32_t promise_id,
                                   CdmKeyInformation::KeyStatus key_status);
  void RejectPromise(uint32_t promise_id,
                     CdmPromise::Exception exception_code,
                     MediaDrmSystemCode system_code,
                     const std::string& error_message);

  // Registers a callback which will be called when MediaCrypto is ready.
  // Can be called on any thread. Only one callback should be registered.
  // The registered callbacks will be fired on |task_runner_|. The caller
  // should make sure that the callbacks are posted to the correct thread.
  void SetMediaCryptoReadyCB(MediaCryptoReadyCB media_crypto_ready_cb);

  // Completes initialization by setting the security origin and triggering
  // MediaCrypto creation. `media_crypto_ready_cb` will be called asynchronously
  // on `task_runner_` once MediaCrypto is created or initialization fails.
  void CompleteInitialization(const std::string& origin_id,
                              MediaCryptoReadyCB media_crypto_ready_cb);

  // Sets 'property_name' with 'property_value' in MediaDrm. This can
  // potentially throw exceptions if the property_name does not exist for the
  // key system, or if there is an issue with the property_value.
  bool SetPropertyStringForTesting(const std::string& property_name,
                                   const std::string& property_value);

  // Makes the next security origin update in Java fail, so tests can drive
  // CompleteInitialization() down its failure path.
  void SetFailSetOriginForTesting(bool fail);

  // All the OnXxx functions below are called from Java on |task_runner_|. The
  // implementation must only do minimal work and then post tasks to
  // |task_runner_| to avoid synchronous reentrancy and ensure session events
  // posted by MediaDrm listeners run after preceding promise resolutions.

  // Called by Java after a MediaCrypto object is created.
  void OnMediaCryptoReady(JNIEnv* env,
                          jni_zero::JavaRef<JMediaCrypto> j_media_crypto);

  // Called by Java when we need to send a provisioning request,
  void OnProvisionRequest(JNIEnv* env,
                          jni_zero::JavaRef<jstring> j_default_url,
                          jni_zero::JavaRef<jbyteArray> j_request_data);

  // Called by Java when provisioning is complete. This is only in response to a
  // provision() request.
  void OnProvisioningComplete(
      JNIEnv* env,
      bool success);

  // Callbacks to resolve the promise for |promise_id|.
  void OnPromiseResolved(JNIEnv* env, int32_t j_promise_id);
  void OnPromiseResolvedWithSession(JNIEnv* env,
                                    int32_t j_promise_id,
                                    jni_zero::JavaRef<jbyteArray> j_session_id);

  // Callback to reject the promise for |promise_id| with |error_message|.
  // Note: No |system_error| is available from MediaDrm.
  // TODO(xhwang): Implement Exception code.
  void OnPromiseRejected(JNIEnv* env,
                         int32_t j_promise_id,
                         int32_t j_system_code,
                         jni_zero::JavaRef<jstring> j_error_message);

  // Session event callbacks.

  void OnSessionMessage(JNIEnv* env,
                        jni_zero::JavaRef<jbyteArray> j_session_id,
                        int32_t j_message_type,
                        jni_zero::JavaRef<jbyteArray> j_message);
  void OnSessionClosed(JNIEnv* env,
                       jni_zero::JavaRef<jbyteArray> j_session_id,
                       int32_t j_reason);

  // Called when key statuses of session are changed. |is_key_release| is set to
  // true when releasing keys. Some of the MediaDrm key status codes should be
  // mapped to CDM key status differently (e.g. EXPIRE -> RELEASED).
  void OnSessionKeysChange(JNIEnv* env,
                           jni_zero::JavaRef<jbyteArray> j_session_id,
                           // List<KeyStatus>
                           jni_zero::JavaRef<jobjectArray> j_keys_info,
                           bool has_additional_usable_key,
                           bool is_key_release);

  // |expiry_time_ms| is the new expiration time for the keys in the session.
  // The time is in milliseconds, relative to the Unix epoch. A time of 0
  // indicates that the keys never expire.
  void OnSessionExpirationUpdate(JNIEnv* env,
                                 jni_zero::JavaRef<jbyteArray> j_session_id,
                                 int64_t expiry_time_ms);

  // Called when an error happens during creation of the MediaDrmBridge Java
  // object.
  void OnCreateError(JNIEnv* env, int32_t j_error_code);

  // Posts a Java Runnable to |task_runner_| for MediaDrm listener callbacks.
  // May be called on any thread.
  void PostToTaskRunner(JNIEnv* env, base::OnceClosure runnable);

 private:
  friend class MediaDrmBridgeFactory;
  friend class MediaDrmBridgeFactoryTest;
  FRIEND_TEST_ALL_PREFIXES(MediaDrmBridgeTest, MaybeParseCdmVersion);
  FRIEND_TEST_ALL_PREFIXES(MediaDrmBridgeTest,
                           ProvisionAfterDestroyedWhileProvisioning_Widevine);
  FRIEND_TEST_ALL_PREFIXES(MediaDrmBridgeTest,
                           PsshUpdate_RejectedBeforeKeysLoaded);
  FRIEND_TEST_ALL_PREFIXES(MediaDrmBridgeTest,
                           PsshUpdate_NotifiesAdditionalUsableKeyOnlyOnResolve);
  FRIEND_TEST_ALL_PREFIXES(MediaDrmBridgeTest,
                           SupportsRawCencInitData_CachesPerInstance);
  FRIEND_TEST_ALL_PREFIXES(
      MediaDrmBridgeTest,
      SupportsRawCencInitData_FeatureFlagDisabledAndDefaultDelegate);
  FRIEND_TEST_ALL_PREFIXES(
      MediaDrmBridgeTest,
      UpdateSession_ClearKey_DeliversListenerCallbacksOnTaskRunner);
  // For DeleteSoon() in DeleteOnCorrectThread().
  friend class base::DeleteHelper<MediaDrmBridge>;

  static CdmCreationResult CreateInternal(
      const std::vector<uint8_t>& scheme_uuid,
      const std::string& origin_id,
      SecurityLevel security_level,
      const std::string& message,
      bool requires_media_crypto,
      std::unique_ptr<MediaDrmStorageBridge> storage,
      CreateFetcherCB create_fetcher_cb,
      const SessionMessageCB& session_message_cb,
      const SessionClosedCB& session_closed_cb,
      const SessionKeysChangeCB& session_keys_change_cb,
      const SessionExpirationUpdateCB& session_expiration_update_cb);

  ~MediaDrmBridge() override;

  // Parses a version string, handling potential non-numeric suffixes.
  // This returns an invalid version to be handled by the caller if the
  // version string cannot be parsed.
  static base::Version MaybeParseCdmVersion(std::string_view version_str);

  // Get the security level of the media. Only valid for Widevine.
  SecurityLevel GetSecurityLevel();

  // Returns the version of the CDM.
  std::string GetVersionInternal();

  // Returns whether raw CENC initData (concatenated 'pssh' boxes) should be
  // passed to MediaDrm based on |delegate| and this instance's CDM version.
  bool SupportsRawCencInitData(const MediaDrmBridgeDelegate* delegate);

  // Get the Current HDCP level of the device.
  HdcpVersion GetCurrentHdcpLevel();

  // A helper method that is called when MediaCrypto is ready.
  void NotifyMediaCryptoReady(
      jni_zero::ScopedJavaGlobalRef<JMediaCrypto> j_media_crypto);

  // Sends HTTP provisioning request to a provisioning server.
  void SendProvisioningRequest(const GURL& default_url,
                               const std::string& request_data);

  // Process the data received by provisioning server.
  void ProcessProvisionResponse(bool success, const std::string& response);

  // Called on the |task_runner_| when there is additional usable key.
  void OnHasAdditionalUsableKey();

  // Routes UpdateSession() using |delegate| (when present), handling raw PSSH
  // updates via MediaDrm.getKeyRequest().
  void UpdateSessionInternal(const MediaDrmBridgeDelegate* delegate,
                             const std::string& session_id,
                             const std::vector<uint8_t>& response,
                             std::unique_ptr<SimpleCdmPromise> promise);

  // Converts `last_create_error_` to `CreateCdmStatus` using
  // `security_level_`. Returns `CreateCdmStatus::kSuccess` if no create error
  // was recorded.
  CreateCdmStatus GetLastCreateErrorStatus() const;

  // UUID of the key system.
  std::vector<uint8_t> scheme_uuid_;

  // Persistent storage for session ID map.
  std::unique_ptr<MediaDrmStorageBridge> storage_;

  // Java MediaDrm instance.
  jni_zero::ScopedJavaGlobalRef<JMediaDrmBridge> j_media_drm_;

  // Java MediaCrypto instance. Possible values are:
  // `!j_media_crypto_.has_value()`:
  //   MediaCrypto creation has not been notified via
  //   `NotifyMediaCryptoReady()`.
  // `j_media_crypto_.has_value() && j_media_crypto_->is_null()`:
  //   MediaCrypto creation failed and it has been notified.
  // `j_media_crypto_.has_value() && !j_media_crypto_->is_null()`:
  //   MediaCrypto creation succeeded and it has been notified.
  std::optional<jni_zero::ScopedJavaGlobalRef<JMediaCrypto>> j_media_crypto_;

  // The callback to create a ProvisionFetcher.
  CreateFetcherCB create_fetcher_cb_;

  // The ProvisionFetcher that requests and receives provisioning data.
  // Non-null iff when a provision request is pending.
  std::unique_ptr<ProvisionFetcher> provision_fetcher_;

  // The callback to be called when provisioning is complete.
  base::OnceCallback<void(bool)> provisioning_complete_cb_;

  // Callbacks for firing session events.
  SessionMessageCB session_message_cb_;
  SessionClosedCB session_closed_cb_;
  SessionKeysChangeCB session_keys_change_cb_;
  SessionExpirationUpdateCB session_expiration_update_cb_;

  MediaCryptoReadyCB media_crypto_ready_cb_;

  CallbackRegistry<EventCB::RunType> event_callbacks_;

  CdmPromiseAdapter cdm_promise_adapter_;

  // Default task runner.
  const scoped_refptr<base::SingleThreadTaskRunner> task_runner_;

  // The security level of the MediaDrmBridge.
  const SecurityLevel security_level_;

  MediaCryptoContextImpl media_crypto_context_;

  // Cached result of SupportsRawCencInitData() for this MediaDrm instance.
  std::optional<bool> supports_raw_cenc_init_data_;

  // Sessions whose keys MediaDrm has reported as usable. PSSH updates before
  // a session's initial license loads are rejected with INVALID_STATE_ERROR.
  base::flat_set<std::string> sessions_with_keys_;

  // Promise IDs for in-flight PSSH UpdateSession() calls. MediaDrm doesn't
  // fire a key status change when a PSSH update loads embedded keys, so
  // ResolvePromise() notifies waiting decoders via OnHasAdditionalUsableKey().
  base::flat_set<uint32_t> pending_pssh_update_promises_;

  // Error recorded when creating MediaDrmBridge Java object or completing its
  // initialization. Only set on failure.
  MediaDrmCreateError last_create_error_ = MediaDrmCreateError::SUCCESS;

  // NOTE: Weak pointers must be invalidated before all other member variables.
  base::WeakPtrFactory<MediaDrmBridge> weak_factory_{this};
};

}  // namespace media

#endif  // MEDIA_BASE_ANDROID_MEDIA_DRM_BRIDGE_H_

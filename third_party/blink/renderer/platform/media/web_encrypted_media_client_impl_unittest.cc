// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/public/platform/media/web_encrypted_media_client_impl.h"

#include <memory>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "build/build_config.h"
#include "media/base/cdm_config.h"
#include "media/base/cdm_factory.h"
#include "media/base/content_decryption_module.h"
#include "media/base/key_systems_impl.h"
#include "media/base/media_permission.h"
#include "media/base/mock_filters.h"
#include "media/cdm/clear_key_cdm_common.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/media/key_system_config_selector.h"
#include "third_party/blink/public/platform/web_content_decryption_module_result.h"
#include "third_party/blink/public/platform/web_security_origin.h"

namespace blink {

namespace {

// Holds the creation callback so that the test decides when creation finishes.
class PendingCdmFactory : public media::CdmFactory {
 public:
  void Create(const media::CdmConfig&,
              const media::SessionMessageCB&,
              const media::SessionClosedCB&,
              const media::SessionKeysChangeCB&,
              const media::SessionExpirationUpdateCB&,
              media::CdmCreatedCB cdm_created_cb) override {
    cdm_created_cb_ = std::move(cdm_created_cb);
  }

  void FinishCreation(
      const scoped_refptr<media::ContentDecryptionModule>& cdm) {
    std::move(cdm_created_cb_).Run(cdm, media::CreateCdmStatus::kSuccess);
  }

 private:
  media::CdmCreatedCB cdm_created_cb_;
};

// The client's constructor needs these two. CreateCdm() never calls them.
class StubMediaPermission : public media::MediaPermission {
 public:
  void HasPermission(Type, PermissionStatusCB) override {}
  void RequestPermission(Type, PermissionStatusCB) override {}
  bool IsEncryptedMediaEnabled() override { return true; }
#if BUILDFLAG(IS_WIN)
  void IsHardwareSecureDecryptionAllowed(
      IsHardwareSecureDecryptionAllowedCB) override {}
#endif  // BUILDFLAG(IS_WIN)
};

class StubWebLocalFrameDelegate
    : public KeySystemConfigSelector::WebLocalFrameDelegate {
 public:
  bool IsCrossOriginToOutermostMainFrame() override { return false; }
  bool AllowStorageAccessSync(WebContentSettingsClient::StorageType) override {
    return true;
  }
};

}  // namespace

TEST(WebEncryptedMediaClientImplTest,
     CreateCdmDropsResultAfterClientDestroyed) {
  auto key_systems =
      std::make_unique<media::KeySystemsImpl>(base::NullCallback());
  PendingCdmFactory cdm_factory;
  StubMediaPermission media_permission;
  auto client = std::make_unique<WebEncryptedMediaClientImpl>(
      key_systems.get(), &cdm_factory, &media_permission,
      std::make_unique<StubWebLocalFrameDelegate>());

  // No result is passed because a dropped creation must not complete it.
  client->CreateCdm(WebSecurityOrigin::CreateFromString("https://example.com"),
                    {.key_system = media::kClearKeyKeySystem},
                    /*result=*/nullptr);

  // A frame that goes away destroys the client and then KeySystems, possibly
  // while the CDM is still being created.
  client.reset();
  key_systems.reset();

  auto cdm = base::MakeRefCounted<media::MockCdm>();
  cdm_factory.FinishCreation(cdm);

  // Nothing kept the CDM.
  EXPECT_TRUE(cdm->HasOneRef());
}

}  // namespace blink

// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SAFE_BROWSING_MODEL_TAILORED_SECURITY_CHROME_TAILORED_SECURITY_SERVICE_H_
#define IOS_CHROME_BROWSER_SAFE_BROWSING_MODEL_TAILORED_SECURITY_CHROME_TAILORED_SECURITY_SERVICE_H_

#import "base/memory/ref_counted.h"
#import "base/memory/weak_ptr.h"
#import "components/safe_browsing/core/browser/tailored_security_service/tailored_security_service.h"

class PrefService;

namespace network {
class SharedURLLoaderFactory;
}

namespace signin {
class IdentityManager;
}

namespace syncer {
class SyncService;
}

namespace safe_browsing {

// TailoredSecurityService for iOS. This class is used to bridge
// communication between Account-level Enhanced Safe Browsing and Chrome-level
// Enhanced Safe Browsing. It also provides functionality to sync these two
// features.
class ChromeTailoredSecurityService : public TailoredSecurityService {
 public:
  ChromeTailoredSecurityService(
      signin::IdentityManager* identity_manager,
      syncer::SyncService* sync_service,
      PrefService* pref_service,
      const scoped_refptr<network::SharedURLLoaderFactory>& url_loader_factory);
  ~ChromeTailoredSecurityService() override;

  // KeyedService implementation.
  void Shutdown() override;

 protected:
  // TailoredSecurityService implementation.
  scoped_refptr<network::SharedURLLoaderFactory> GetURLLoaderFactory() override;

 private:
  scoped_refptr<network::SharedURLLoaderFactory> shared_url_loader_factory_;

  // Observers for NSNotificationCenter notifications.
  id application_backgrounding_observer_;
  id application_foregrounding_observer_;

  base::WeakPtrFactory<ChromeTailoredSecurityService> weak_ptr_factory_{this};
};

}  // namespace safe_browsing

#endif  // IOS_CHROME_BROWSER_SAFE_BROWSING_MODEL_TAILORED_SECURITY_CHROME_TAILORED_SECURITY_SERVICE_H_

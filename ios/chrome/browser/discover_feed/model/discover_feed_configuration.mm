// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/discover_feed/model/discover_feed_configuration.h"

#import "base/memory/raw_ptr.h"

@implementation DiscoverFeedConfiguration {
  raw_ptr<AuthenticationService> _authService;
  raw_ptr<PrefService> _profilePrefService;
  raw_ptr<PrefService> _localStatePrefService;
  raw_ptr<signin::IdentityManager> _identityManager;
  raw_ptr<TemplateURLService> _templateURLService;
  raw_ptr<syncer::SyncService> _syncService;
}

- (AuthenticationService*)authService {
  return _authService.get();
}

- (void)setAuthService:(AuthenticationService*)authService {
  _authService = authService;
}

- (PrefService*)profilePrefService {
  return _profilePrefService.get();
}

- (void)setProfilePrefService:(PrefService*)profilePrefService {
  _profilePrefService = profilePrefService;
}

- (PrefService*)localStatePrefService {
  return _localStatePrefService.get();
}

- (void)setLocalStatePrefService:(PrefService*)localStatePrefService {
  _localStatePrefService = localStatePrefService;
}

- (signin::IdentityManager*)identityManager {
  return _identityManager.get();
}

- (void)setIdentityManager:(signin::IdentityManager*)identityManager {
  _identityManager = identityManager;
}

- (TemplateURLService*)templateURLService {
  return _templateURLService.get();
}

- (void)setTemplateURLService:(TemplateURLService*)templateURLService {
  _templateURLService = templateURLService;
}

- (syncer::SyncService*)syncService {
  return _syncService.get();
}

- (void)setSyncService:(syncer::SyncService*)syncService {
  _syncService = syncService;
}

@end

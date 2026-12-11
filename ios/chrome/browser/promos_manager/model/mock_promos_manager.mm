// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/promos_manager/model/mock_promos_manager.h"

#pragma mark - Constructor/Destructor

MockPromosManager::MockPromosManager() {}
MockPromosManager::~MockPromosManager() {}

base::WeakPtr<PromosManager> MockPromosManager::AsWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

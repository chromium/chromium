// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/public/provider/chrome/browser/lens/lens_configuration.h"

#import "base/memory/raw_ptr.h"

@implementation LensConfiguration {
  raw_ptr<PrefService> _localState;
}

- (PrefService*)localState {
  return _localState.get();
}

- (void)setLocalState:(PrefService*)localState {
  _localState = localState;
}

@end

// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/test/providers/lens/test_lens.h"

#import <UIKit/UIKit.h>

#import <optional>
#import <ostream>

#import "base/functional/bind.h"
#import "base/notreached.h"
#import "ios/chrome/test/providers/lens/test_lens_overlay_controller.h"
#import "ios/public/provider/chrome/browser/lens/lens_api.h"
#import "ios/public/provider/chrome/browser/lens/lens_configuration.h"
#import "ios/public/provider/chrome/browser/lens/lens_overlay_api.h"
#import "url/url_constants.h"

namespace ios {
namespace provider {
namespace {

// The domain for NSErrors.
NSErrorDomain const kTestLensProviderErrorDomain =
    @"kTestLensProviderErrorDomain";

// The error codes for kTestLensProviderErrorDomain.
enum TestLensProviderErrors : NSInteger {
  kTestLensProviderErrorNotImplemented,
};

}  // namespace

using LensWebParamsCallback =
    base::OnceCallback<void(web::NavigationManager::WebLoadParams)>;

id<ChromeLensController> NewChromeLensController(LensConfiguration* config) {
  // Lens is not supported for tests.
  return nil;
}

UIViewController<ChromeLensViewFinderController>*
NewChromeLensViewFinderController(LensConfiguration* config) {
  // Lens is not supported for tests.
  return nil;
}

UIViewController<ChromeLensOverlay>* NewChromeLensOverlay(
    LensImageSource* imageSource,
    LensConfiguration* config,
    NSArray<UIAction*>* precedingMenuItems,
    NSArray<UIAction*>* additionalMenuItems) {
  return [[TestLensOverlayController alloc] init];
}

namespace test {
namespace {

// Whether Lens is reported as supported in tests.
bool g_lens_supported = false;

}  // namespace

ScopedLensSupported::ScopedLensSupported(bool supported)
    : previous_supported_(g_lens_supported) {
  g_lens_supported = supported;
}

ScopedLensSupported::~ScopedLensSupported() {
  g_lens_supported = previous_supported_;
}

}  // namespace test

bool IsLensSupported() {
  // Tests can control whether Lens is supported.
  return test::g_lens_supported;
}

std::optional<std::string> GenerateLensSapisidHash(
    const std::string& email,
    const std::string& sapisid_cookie,
    const std::string& origin,
    base::Time timestamp) {
  // Lens identity delegation is not supported for tests.
  return std::nullopt;
}

bool IsLensWebResultsURL(const GURL& url) {
  // Lens is not supported for tests.
  return false;
}

std::optional<LensEntrypoint> GetLensEntryPointFromURL(const GURL& url) {
  return std::nullopt;
}

void GenerateLensLoadParamsAsync(LensQuery* query,
                                 LensWebParamsCallback completion) {
  NOTREACHED() << "Lens is not supported.";
}
}  // namespace provider
}  // namespace ios

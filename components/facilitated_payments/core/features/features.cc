// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/facilitated_payments/core/features/features.h"

#include "base/metrics/field_trial_params.h"
#include "build/build_config.h"

namespace payments::facilitated {

// When enabled, Chrome defers fetching the GMSCore client token and checking
// Pix account linking eligibility until the user returns to Chrome, avoiding
// Android background network restrictions and unnecessary requests if the user
// never returns.
BASE_FEATURE(kDeferPixAccountLinkingTokenFetch,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, the check for matching the main frame domain with the
// allowlisted domains will be disabled.
BASE_FEATURE(kDisableFacilitatedPaymentsMerchantAllowlist,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, QR code detection for facilitated payments will be supported on
// Desktop.
BASE_FEATURE(kEnableDesktopQrCodeDetection, base::FEATURE_DISABLED_BY_DEFAULT);

// Regional tokens (e.g. for PromptPay or QRIS) are added via Finch rather than
// a binary update.
const base::FeatureParam<std::string> kQrCodeDetectionKeywords{
    &kEnableDesktopQrCodeDetection, "keywords",
    "checkout,pagamento,pix,payment"};

// Excludes favicons, avatars and icons, which would otherwise make the square
// candidate signal fire on nearly every page.
const base::FeatureParam<int> kQrCodeDetectionMinImageSize{
    &kEnableDesktopQrCodeDetection, "min_image_size", 50};

// A QR code is square; the tolerance absorbs padding, borders and captions
// that merchants often render around it.
const base::FeatureParam<double> kQrCodeDetectionMaxAspectRatio{
    &kEnableDesktopQrCodeDetection, "max_aspect_ratio", 1.2};

// Off by default, so that any square candidate on a page without a facilitated
// payment link is decoded. A Finch arm can turn it on to compare the stricter
// rule, using `FacilitatedPayments.QrCode.HeuristicSignals`.
const base::FeatureParam<bool> kQrCodeDetectionRequireKeywordMatch{
    &kEnableDesktopQrCodeDetection, "require_keyword_match", false};

// When enabled, Chrome will receive and cache eWallet creation options from
// Chrome Sync.
BASE_FEATURE(kEnableEwalletNewAccountLinking,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT);
#else
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif

// When enabled, Chrome will offer a native Pix account linking flow for
// users on Chrome, removing the Wallet app dependency.
BASE_FEATURE(kEnablePixAccountLinkingNative, base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<int> kPixAccountLinkingNativeTriggerDelaySeconds{
    &kEnablePixAccountLinkingNative, "trigger_delay_seconds", 7};

#if BUILDFLAG(IS_ANDROID)
const base::FeatureParam<std::string> kPixAccountLinkingNativePromptVariant{
    &kEnablePixAccountLinkingNative, "prompt_variant", "VariationB"};

const base::FeatureParam<std::string> kVideoUrlOnPrompt{
    &kEnablePixAccountLinkingNative, "video_url_on_prompt",
    "https://www.youtube.com/watch?v=zXMuvna_X4c"};
#endif  // BUILDFLAG(IS_ANDROID)

// When enabled, Pix code detection will be supported in Chrome Custom Tabs.
BASE_FEATURE(kEnablePixInCct, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, Chrome will delegate the Pix payment flow to the GMSCore Pay
// module.
BASE_FEATURE(kEnablePixPayflowInGmsCore, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, Chrome will offer to pay with accounts supporting Pix to users
// using their devices in landscape mode. Chrome always offers to pay with Pix
// accounts for users using their devices in portrait mode.
BASE_FEATURE(kEnablePixPaymentsInLandscapeMode,
             base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
// When enabled, Chrome will offer to pay with eWallet accounts if a payment
// link is detected.
BASE_FEATURE(kEwalletPayments, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace payments::facilitated

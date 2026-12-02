// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/loader/frame_client_hints_preferences_context.h"

#include "base/notreached.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"

namespace blink {

namespace {

// Mapping from WebClientHintsType to WebFeature. The ordering should match
// the ordering of enums in WebClientHintsType for readability.
WebFeature ClientHintToWebFeature(network::mojom::WebClientHintsType type) {
  switch (type) {
    case network::mojom::WebClientHintsType::kDeviceMemory_DEPRECATED:
      return WebFeature::kClientHintsDeviceMemory_DEPRECATED;
    case network::mojom::WebClientHintsType::kDpr_DEPRECATED:
      return WebFeature::kClientHintsDPR_DEPRECATED;
    case network::mojom::WebClientHintsType::kResourceWidth_DEPRECATED:
      return WebFeature::kClientHintsResourceWidth_DEPRECATED;
    case network::mojom::WebClientHintsType::kViewportWidth_DEPRECATED:
      return WebFeature::kClientHintsViewportWidth_DEPRECATED;
    case network::mojom::WebClientHintsType::kRtt_DEPRECATED:
      return WebFeature::kClientHintsRtt_DEPRECATED;
    case network::mojom::WebClientHintsType::kDownlink_DEPRECATED:
      return WebFeature::kClientHintsDownlink_DEPRECATED;
    case network::mojom::WebClientHintsType::kEct_DEPRECATED:
      return WebFeature::kClientHintsEct_DEPRECATED;
    case network::mojom::WebClientHintsType::kUA:
      return WebFeature::kClientHintsUA;
    case network::mojom::WebClientHintsType::kUAArch:
      return WebFeature::kClientHintsUAArch;
    case network::mojom::WebClientHintsType::kUAPlatform:
      return WebFeature::kClientHintsUAPlatform;
    case network::mojom::WebClientHintsType::kUAModel:
      return WebFeature::kClientHintsUAModel;
    case network::mojom::WebClientHintsType::kUAMobile:
      return WebFeature::kClientHintsUAMobile;
    case network::mojom::WebClientHintsType::kUAFullVersion:
      return WebFeature::kClientHintsUAFullVersion;
    case network::mojom::WebClientHintsType::kUAPlatformVersion:
      return WebFeature::kClientHintsUAPlatformVersion;
    case network::mojom::WebClientHintsType::kPrefersColorScheme:
      return WebFeature::kClientHintsPrefersColorScheme;
    case network::mojom::WebClientHintsType::kUABitness:
      return WebFeature::kClientHintsUABitness;
    case network::mojom::WebClientHintsType::kViewportHeight:
      return WebFeature::kClientHintsViewportHeight;
    case network::mojom::WebClientHintsType::kDeviceMemory:
      return WebFeature::kClientHintsDeviceMemory;
    case network::mojom::WebClientHintsType::kDpr:
      return WebFeature::kClientHintsDPR;
    case network::mojom::WebClientHintsType::kResourceWidth:
      return WebFeature::kClientHintsResourceWidth;
    case network::mojom::WebClientHintsType::kViewportWidth:
      return WebFeature::kClientHintsViewportWidth;
    case network::mojom::WebClientHintsType::kUAFullVersionList:
      return WebFeature::kClientHintsUAFullVersionList;
    case network::mojom::WebClientHintsType::kUAWoW64:
      return WebFeature::kClientHintsUAWoW64;
    case network::mojom::WebClientHintsType::kSaveData:
      return WebFeature::kClientHintsSaveData;
    case network::mojom::WebClientHintsType::kPrefersReducedMotion:
      return WebFeature::kClientHintsPrefersReducedMotion;
    case network::mojom::WebClientHintsType::kUAFormFactors:
      return WebFeature::kClientHintsUAFormFactors;
    case network::mojom::WebClientHintsType::kPrefersReducedTransparency:
      return WebFeature::kClientHintsPrefersReducedTransparency;
  }
  NOTREACHED();
}

}  // namespace

FrameClientHintsPreferencesContext::FrameClientHintsPreferencesContext(
    LocalFrame* frame)
    : frame_(frame) {}

ukm::SourceId FrameClientHintsPreferencesContext::GetUkmSourceId() {
  return frame_->GetDocument()->UkmSourceID();
}

ukm::UkmRecorder* FrameClientHintsPreferencesContext::GetUkmRecorder() {
  return frame_->GetDocument()->UkmRecorder();
}

void FrameClientHintsPreferencesContext::CountClientHints(
    network::mojom::WebClientHintsType type) {
  UseCounter::Count(*frame_->GetDocument(), ClientHintToWebFeature(type));
}

}  // namespace blink

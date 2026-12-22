// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_PUBLIC_WEB_WEB_INITIATOR_NAVIGATION_STATE_PARAMS_H_
#define THIRD_PARTY_BLINK_PUBLIC_WEB_WEB_INITIATOR_NAVIGATION_STATE_PARAMS_H_

#include <utility>

#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/navigation/initiator_navigation_state.mojom-shared.h"
#include "third_party/blink/public/platform/cross_variant_mojo_util.h"
#include "third_party/blink/public/platform/web_common.h"

namespace blink {

// Represents blink::mojom::InitiatorNavigationStateParams across the Blink
// public API boundary, allowing conversion between Blink and non-Blink Mojo
// variants.
struct BLINK_EXPORT WebInitiatorNavigationStateParams {
  WebInitiatorNavigationStateParams() = default;
  WebInitiatorNavigationStateParams(
      const InitiatorStateToken& initiator_state_token,
      const DocumentToken& initiator_document_token,
      CrossVariantMojoRemote<mojom::NavigationStateKeepAliveHandleInterfaceBase>
          keep_alive_ref)
      : initiator_state_token(initiator_state_token),
        initiator_document_token(initiator_document_token),
        keep_alive_ref(std::move(keep_alive_ref)) {}
  WebInitiatorNavigationStateParams(const WebInitiatorNavigationStateParams&) =
      delete;
  WebInitiatorNavigationStateParams& operator=(
      const WebInitiatorNavigationStateParams&) = delete;
  WebInitiatorNavigationStateParams(WebInitiatorNavigationStateParams&&) =
      default;
  WebInitiatorNavigationStateParams& operator=(
      WebInitiatorNavigationStateParams&&) = default;
  ~WebInitiatorNavigationStateParams() = default;

  InitiatorStateToken initiator_state_token;
  DocumentToken initiator_document_token;
  CrossVariantMojoRemote<mojom::NavigationStateKeepAliveHandleInterfaceBase>
      keep_alive_ref;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_PUBLIC_WEB_WEB_INITIATOR_NAVIGATION_STATE_PARAMS_H_

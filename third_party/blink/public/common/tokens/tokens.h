// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_PUBLIC_COMMON_TOKENS_TOKENS_H_
#define THIRD_PARTY_BLINK_PUBLIC_COMMON_TOKENS_TOKENS_H_

#include <cstdint>
#include <limits>
#include <string>

#include "base/types/strong_alias.h"
#include "base/types/token_type.h"
#include "base/unguessable_token.h"
#include "base/uuid.h"
#include "third_party/blink/public/common/tokens/multi_token.h"
#include "ui/base/clipboard/clipboard_sequence_number_token.h"

namespace blink {

// Various token types. These are used as cross-layer and cross-process
// identifiers for objects that exist in blink, but which have representations
// in the browser process. They should not be used to identify objects in
// browser-to-renderer control messages; rather, such messages should exist as
// methods on the interface bound to the object itself. They are fine to use
// for informational messages that cross over other interfaces, in both
// directions.
//
// A token should NEVER be sent to a renderer that is not supposed to be aware
// of it, because that could give a compromised renderer an actual token from a
// different process that it could potentially use to spoof browser-side
// checks. For example, don't send a LocalFrameToken to a renderer for which
// that frame is remote, and don't send a RemoteFrameToken to the wrong
// renderer (see below).
//
// See README.md for more details.

////////////////////////////////////////////////////////////////////////////////
// DOCUMENT TOKENS
using DocumentToken = base::TokenType<class DocumentTokenTypeMarker>;

////////////////////////////////////////////////////////////////////////////////
// INITIATOR STATE TOKENS
using InitiatorStateToken =
    base::TokenType<class InitiatorStateTokenTypeMarker>;

////////////////////////////////////////////////////////////////////////////////
// FRAME TOKENS

// Uniquely identifies a blink::LocalFrame / blink::WebLocalFrame /
// content::RenderFrame in a renderer process, and its content::RenderFrameHost
// counterpart in the browser.
using LocalFrameToken = base::TokenType<class LocalFrameTokenTypeMarker>;

// Uniquely identifies a blink::RemoteFrame / blink::WebRemoteFrame /
// content::RenderFrameProxy in a renderer process, and its
// content::RenderFrameProxyHost counterpart in the browser.
//
// RemoteFrameToken is the token that a specific renderer process knows for a
// frame that is in a different process. There can be multiple RemoteFrames
// corresponding to a single LocalFrame, and each renderer that is aware of
// that frame has a different RemoteFrameToken for it.
//
// In the browser process, RemoteFrameToken must always be paired with a
// process ID to keep track of which renderer knows that token. Always send a
// renderer the correct RemoteFrameToken for its process, to prevent
// information leaks.
using RemoteFrameToken = base::TokenType<class RemoteFrameTokenTypeMarker>;

// Can represent either type of FrameToken.
using FrameToken = MultiToken<LocalFrameToken, RemoteFrameToken>;

////////////////////////////////////////////////////////////////////////////////
// WORKER TOKENS

// Identifies a blink::DedicatedWorkerGlobalScope in the renderer and a
// content::DedicatedWorkerHost in the browser.
using DedicatedWorkerToken =
    base::TokenType<class DedicatedWorkerTokenTypeMarker>;

// Identifies a blink::ServiceWorkerGlobalScope in the renderer and a
// content::ServiceWorkerVersion in the browser.
using ServiceWorkerToken = base::TokenType<class ServiceWorkerTokenTypeMarker>;

// Identifies a blink::SharedWorkerGlobalScope in the renderer and a
// content::SharedWorkerHost in the browser.
using SharedWorkerToken = base::TokenType<class SharedWorkerTokenTypeMarker>;

// Can represent any type of WorkerToken.
using WorkerToken =
    MultiToken<DedicatedWorkerToken, ServiceWorkerToken, SharedWorkerToken>;

////////////////////////////////////////////////////////////////////////////////
// WORKLET TOKENS

// Identifies an animation worklet.
using AnimationWorkletToken =
    base::TokenType<class AnimationWorkletTokenTypeMarker>;

// Identifies an audio worklet.
using AudioWorkletToken = base::TokenType<class AudioWorkletTokenTypeMarker>;

// Identifies a layout worklet.
using LayoutWorkletToken = base::TokenType<class LayoutWorkletTokenTypeMarker>;

// Identifies a paint worklet.
using PaintWorkletToken = base::TokenType<class PaintWorkletTokenTypeMarker>;

// Can represent any type of WorkletToken.
using WorkletToken = MultiToken<AnimationWorkletToken,
                                AudioWorkletToken,
                                LayoutWorkletToken,
                                PaintWorkletToken>;

////////////////////////////////////////////////////////////////////////////////
// SHADOW REALM TOKENS
using ShadowRealmToken = base::TokenType<class ShadowRealmTokenTypeMarker>;

////////////////////////////////////////////////////////////////////////////////
// OTHER TOKENS
//
// Keep this section last.
//
// If you have multiple tokens that make a thematic group, please lift them to
// their own section, in alphabetical order. If adding a new token here, please
// keep the following list in alphabetic order.

// Identifies a unique clipboard state.
using ClipboardSequenceNumberToken = ui::ClipboardSequenceNumberToken;

// Identifies a continuation token for a WebMCP script tool execution.
using ContinuationToken =
    base::StrongAlias<class ContinuationTokenTag, base::Uuid>;

// Returns true if `token` holds a valid continuation token.
//
// Continuation tokens are valid RFC 4122 v4 UUIDs, of the form
// `xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx`, where `y` is one of `8`, `9`, `a`, or
// `b`.
inline bool IsValidContinuationToken(const ContinuationToken& token) {
  const std::string& lowercase = token.value().AsLowercaseString();
  return token.value().is_valid() && lowercase[14] == '4' &&
         (lowercase[19] == '8' || lowercase[19] == '9' ||
          lowercase[19] == 'a' || lowercase[19] == 'b');
}

// Identifies a worker or a worklet to DevTools. The string form of this token
// is the ID of the content::DevToolsAgentHost of the worker or worklet. A
// DevTools client sees that ID as the target ID.
//
// The process that creates the token depends on the type of the target:
//  - Dedicated worker, shared worker and service worker: the browser creates
//    the token and sends it to the renderer that runs the worker. The renderer
//    cannot choose the value.
//  - Worklet: the renderer creates the token and sends it to the browser in
//    blink.mojom.DevToolsAgentHost.ChildTargetCreated(). The browser must not
//    assume that the value is unique.
//
// A worker or a worklet has two identifiers that are not related:
//  - Its WorkerToken or WorkletToken (see above) identifies the global scope
//    for all uses that are not DevTools. For example, the browser finds a
//    DedicatedWorkerHost from a DedicatedWorkerToken. The renderer creates the
//    DedicatedWorkerToken.
//  - Its DevToolsWorkerToken identifies it only to DevTools.
// The two tokens of one worker have different values. Do not create a
// DevToolsWorkerToken from the value of a WorkerToken or a WorkletToken, and
// do not use a WorkerToken or a WorkletToken to find a DevTools agent host.
using DevToolsWorkerToken =
    base::TokenType<class DevToolsWorkerTokenTypeMarker>;

// Identifies an arbitrary ExecutionContext. Each concrete implementation of an
// ExecutionContext has a distinct token type that can be represented here.
using ExecutionContextToken = MultiToken<LocalFrameToken,
                                         DedicatedWorkerToken,
                                         ServiceWorkerToken,
                                         SharedWorkerToken,
                                         AnimationWorkletToken,
                                         AudioWorkletToken,
                                         LayoutWorkletToken,
                                         PaintWorkletToken,
                                         ShadowRealmToken>;

// Identifies the destination of a screenshot for a same-document navigation.
using SameDocNavigationScreenshotDestinationToken = base::TokenType<
    class SameDocNavigationScreenshotDestinationTokenTypeMarker>;

// Identifies a WebMCP tool registered by a document, in the registering
// renderer and in the browser. Minted by the registering renderer.
using ScriptToolToken = base::TokenType<class ScriptToolTokenTypeMarker>;

// Identifies an invocation of a WebMCP script tool.
using ToolInvocationToken =
    base::TokenType<class ToolInvocationTokenTypeMarker>;

// Identifies a v8::Context / blink::ScriptState.
using V8ContextToken = base::TokenType<class V8ContextTokenTypeMarker>;

using ViewTransitionToken =
    base::TokenType<class ViewTransitionTokenTypeMarker>;

// Identifies possible contexts used for WebGPU. Used in cross-process mojo
// interfaces for isolation key coordination.
// TODO(dawn:549) Might be able to eventually swap this out to use
//     ExecutionContextToken from above with DocumentToken gets encapsulated
//     there later on.
using WebGPUExecutionContextToken = MultiToken<DocumentToken,
                                               DedicatedWorkerToken,
                                               SharedWorkerToken,
                                               ServiceWorkerToken>;

// Identify various WebNN types in a renderer process and the WebNN service.
using WebNNContextToken = base::TokenType<class WebNNContextTokenTypeMarker>;
using WebNNPendingConstantToken =
    base::TokenType<class WebNNPendingConstantTokenTypeMarker>;
using WebNNTensorToken = base::TokenType<class WebNNTensorTokenTypeMarker>;
using WebNNGraphToken = base::TokenType<class WebNNGraphTokenTypeMarker>;

// Returns the all-ones `base::UnguessableToken` value reserved by
// `blink::HashTraits<base::UnguessableToken>::DeletedValue()` for deleted hash
// table buckets.
inline base::UnguessableToken DeletedUnguessableTokenSentinel() {
  return base::UnguessableToken::Deserialize(
             std::numeric_limits<uint64_t>::max(),
             std::numeric_limits<uint64_t>::max())
      .value();
}

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_PUBLIC_COMMON_TOKENS_TOKENS_H_

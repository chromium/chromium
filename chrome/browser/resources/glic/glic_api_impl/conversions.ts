// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Utility functions for converting between mojom types and client API types.
// Most struct/union converters are generated at build time into
// `../struct_conversions.js` by `generate_impl/gen_struct_conversions.ts`.
// This file re-exports those alongside leaf helpers (`conversion_helpers.ts`),
// thin wrappers around `*Base` helpers (for structs with `@glic_ts_field`
// members or non-generated fields), and the few structurally custom converters.

import {enumToClient} from '../enum_conversions.js';
import type {                                                      //
             ActuationLocalityState as ActuationLocalityStateMojo, //
             AdditionalContext as AdditionalContextMojo,           //
             AdditionalContextPart as AdditionalContextPartMojo,   //
             ConversationStatus as ConversationStatusMojo,         //
             FileUploadPolicyState as FileUploadPolicyStateMojo,   //
             FocusedTabData as FocusedTabDataMojo,                 //
             HostCapability as HostCapabilityMojo,                 //
             ImageBytesResult as ImageBytesResultMojo,             //
             InvokeOptions as InvokeOptionsMojo,                   //
             PanelOpeningData as PanelOpeningDataMojo,             //
             PinCandidate as PinCandidateMojo,                     //
             TabContextResult as TabContextResultMojo,             //
             TabData as TabDataMojo,                               //
} from '../glic.mojom-webui.js';
import {MicrophoneStatus as MicrophoneStatusMojo, WebClientMode as WebClientModeMojo} from '../glic.mojom-webui.js';
import type {                                                   //
             ActuationLocalityState,                            //
             AdditionalContext,                                 //
             AdditionalContextPart,                             //
             ConversationStatus,                                //
             FileUploadPolicyState as FileUploadPolicyStateApi, //
             FocusedTabData,                                    //
             HostCapability,                                    //
             ImageBytesResult,                                  //
             InvokeOptions,                                     //
             PanelOpeningData,                                  //
             PinCandidate,                                      //
             TabContextOptions,                                 //
             TabContextResult,                                  //
             TabData,                                           //
} from '../glic_api/glic_api.js';
import {ActuationLocality, MicrophoneStatus, WebClientMode} from '../glic_api/glic_api.js';
import {                               //
  additionalContextToClientBase,       //
  annotatedPageDataToClient,           //
  capturedRegionToClient,              //
  conversationStatusFromClient,        //
  imageBytesResultToClientBase,        //
  invokeOptionsToClientBase,           //
  panelOpeningDataToClientBase,        //
  parentConversationMetadataToClient,  //
  pdfDocumentDataToClient,             //
  pendingCapturedRegionToClient,       //
  screenshotToClient,                  //
  tabContextResultToClientBase,        //
  tabDataToClientBase,                 //
  webPageDataToClient,                 //
} from '../struct_conversions.js';

import {                        //
  bitmapN32ToRGBAImage,         //
  conversionSettings,           //
  getArrayBufferFromBigBuffer,  //
  idToClient,                   //
  optionalToClient,             //
} from './conversion_helpers.js';
import type {RgbaImage} from './image_utils.js';
import {rgbaImageToBlob} from './image_utils.js';

export * from './conversion_helpers.js';
export * from '../struct_conversions.js';

// Thin wrappers around generated `*Base` converters.

export function tabDataToClient(tabData: TabDataMojo): TabData;
export function tabDataToClient(tabData: TabDataMojo|null): TabData|undefined;
export function tabDataToClient(tabData: TabDataMojo|null): TabData|undefined {
  if (!tabData) {
    return undefined;
  }

  let favicon: RgbaImage|undefined = undefined;
  if (tabData.favicon && !conversionSettings.omitFaviconInTabData) {
    favicon = bitmapN32ToRGBAImage(tabData.favicon);
  }
  let faviconResult: Promise<Blob>|undefined;
  async function getFavicon() {
    if (favicon && !faviconResult) {
      faviconResult = Promise.resolve(rgbaImageToBlob(favicon));
      favicon = undefined;
    }
    return faviconResult;
  }

  return {
    ...tabDataToClientBase(tabData),
    favicon: favicon && getFavicon,
  };
}

export function pinCandidateToClient(candidate: PinCandidateMojo):
    PinCandidate {
  return {
    tabData: tabDataToClient(candidate.tabData),
  };
}

export function panelOpeningDataToClient(
    panelOpeningData: PanelOpeningDataMojo): PanelOpeningData {
  const base = panelOpeningDataToClientBase(panelOpeningData);
  return {
    ...base,
    conversationId: base.conversationInfo?.conversationId || undefined,
  };
}

export function tabContextToClient(tabContext: TabContextResultMojo):
    TabContextResult {
  return {
    ...tabContextResultToClientBase(tabContext),
    tabData: tabDataToClient(tabContext.tabData),
  };
}

// Clamps pdfSizeLimit to Number.MAX_SAFE_INTEGER before Mojo uint32
// serialization so Infinity maps to 0xFFFFFFFF instead of wrapping to 0.
export function clampPdfSizeLimit(options: TabContextOptions):
    TabContextOptions {
  if (options.pdfSizeLimit === undefined) {
    return options;
  }
  return {
    ...options,
    pdfSizeLimit: Math.min(Number.MAX_SAFE_INTEGER, options.pdfSizeLimit),
  };
}

export function invokeOptionsToClient(options: InvokeOptionsMojo):
    InvokeOptions {
  return {
    ...invokeOptionsToClientBase(options),
    context: options.context ? additionalContextToClient(options.context) :
                               undefined,
  };
}

export function additionalContextToClient(context: AdditionalContextMojo):
    AdditionalContext {
  const parts = context.parts ?
      context.parts.map(p => additionalContextPartToClient(p)) :
      [];
  // Filter out undefined parts if any.
  const validParts: AdditionalContextPart[] = [];
  for (const p of parts) {
    if (p) {
      validParts.push(p);
    }
  }

  return {
    ...additionalContextToClientBase(context),
    parts: validParts,
  };
}

// Fallible BigBuffer conversion cannot be auto-generated.
export function imageBytesResultToClient(result: ImageBytesResultMojo):
    ImageBytesResult|null {
  const buffer = getArrayBufferFromBigBuffer(result.bytes);
  if (!buffer) {
    return null;
  }
  return {
    ...imageBytesResultToClientBase(result),
    bytes: buffer,
  };
}

export function conversationStatusToMojo(status: ConversationStatus):
    ConversationStatusMojo {
  const converted = conversationStatusFromClient(status);
  if (converted) {
    return converted;
  }
  console.error('Invalid ConversationStatus', status);
  return {idle: {}};
}

// Legacy enum helper functions.

export function hostCapabilitiesToClient(capabilities: HostCapabilityMojo[]):
    HostCapability[] {
  return capabilities.map(capability => enumToClient(capability));
}

export function fileUploadPolicyStateToClient(state: FileUploadPolicyStateMojo):
    FileUploadPolicyStateApi {
  return enumToClient(state);
}

export function webClientModeToMojo(mode: WebClientMode|undefined):
    WebClientModeMojo {
  switch (mode) {
    case WebClientMode.AUDIO:
      return WebClientModeMojo.kAudio;
    case WebClientMode.TEXT:
      return WebClientModeMojo.kText;
    default:
      return WebClientModeMojo.kUnknown;
  }
}

export function microphoneStatusToMojo(status: MicrophoneStatus):
    MicrophoneStatusMojo {
  switch (status) {
    case MicrophoneStatus.LISTENING:
      return MicrophoneStatusMojo.kListening;
    case MicrophoneStatus.NOT_LISTENING:
      return MicrophoneStatusMojo.kNotListening;
    case MicrophoneStatus.UNKNOWN:
    default:
      return MicrophoneStatusMojo.kUnknown;
  }
}

// Structurally custom converters (non-generated API types).

export function focusedTabDataToClient(focusedTabData: FocusedTabDataMojo):
    FocusedTabData {
  if (focusedTabData.focusedTab) {
    return {
      hasFocus: {tabData: tabDataToClient(focusedTabData.focusedTab)},
    };
  }
  if (focusedTabData.noFocusedTabData) {
    return {
      hasNoFocus: {
        tabFocusCandidateData:
            tabDataToClient(focusedTabData.noFocusedTabData.activeTabData),
        noFocusReason: focusedTabData.noFocusedTabData.noFocusReason,
      },
    };
  }
  console.error('Invalid FocusedTabDataMojo');
  return {};
}

export function additionalContextPartToClient(part: AdditionalContextPartMojo):
    AdditionalContextPart|undefined {
  const result: AdditionalContextPart = {};
  if (part.data) {
    const buffer = getArrayBufferFromBigBuffer(part.data.data)!;
    result.data = new Blob([buffer], {type: part.data.mimeType});
    result.filename = optionalToClient(part.data.filename);
  } else if (part.screenshot) {
    result.screenshot = screenshotToClient(part.screenshot);
  } else if (part.webPageData) {
    result.webPageData = webPageDataToClient(part.webPageData);
  } else if (part.annotatedPageData) {
    result.annotatedPageData =
        annotatedPageDataToClient(part.annotatedPageData);
  } else if (part.pdfDocumentData) {
    result.pdf = pdfDocumentDataToClient(part.pdfDocumentData);
  } else if (part.tabContext) {
    result.tabContext = tabContextToClient(part.tabContext);
  } else if (part.region) {
    return {region: capturedRegionToClient(part.region)};
  } else if (part.pendingRegion) {
    return {pendingRegion: pendingCapturedRegionToClient(part.pendingRegion)};
  } else if (part.parentConversationMetadata) {
    result.parentConversationMetadata =
        parentConversationMetadataToClient(part.parentConversationMetadata);
  }
  return result;
}

export function actuationLocalityStateToClient(
    state: ActuationLocalityStateMojo): ActuationLocalityState {
  if (state.localTab) {
    return {
      locality: state.localTab.isAdjacent ? ActuationLocality.ADJACENT_TAB :
                                            ActuationLocality.OTHER_LOCAL_TAB,
      actuationTabId: idToClient(state.localTab.tabId),
    };
  }
  if (!state.notLocal) {
    console.error('Invalid ActuationLocalityStateMojo');
  }
  return {locality: ActuationLocality.NOT_LOCAL};
}

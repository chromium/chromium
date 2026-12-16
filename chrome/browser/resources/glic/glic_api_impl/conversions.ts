// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Utility functions for converting between mojom types and client API types.
// Most struct/union converters are generated at build time into
// `../struct_conversions.js` by `generate_impl/gen_struct_conversions.ts`.
// This file re-exports those alongside leaf helpers (`conversion_helpers.ts`),
// thin wrappers around `*Base` helpers (for structs with `@glic_ts_field`
// members or non-generated fields), and the few structurally custom converters.

import type {                                                      //
             ActuationLocalityState as ActuationLocalityStateMojo, //
             AdditionalContext as AdditionalContextMojo,           //
             AdditionalContextPart as AdditionalContextPartMojo,   //
             ConversationStatus as ConversationStatusMojo,         //
             FocusedTabData as FocusedTabDataMojo,                 //
             ImageBytesResult as ImageBytesResultMojo,             //
             InvokeOptions as InvokeOptionsMojo,                   //
             PanelOpeningData as PanelOpeningDataMojo,             //
             PinCandidate as PinCandidateMojo,                     //
             TabContextResult as TabContextResultMojo,             //
             TabData as TabDataMojo,                               //
} from '../glic.mojom-webui.js';
import {WebClientMode as WebClientModeMojo} from '../glic.mojom-webui.js';
import type {                        //
             ActuationLocalityState, //
             AdditionalContext,      //
             AdditionalContextPart,  //
             ConversationStatus,     //
             FocusedTabData,         //
             ImageBytesResult,       //
             InvokeOptions,          //
             PanelOpeningData,       //
             PinCandidate,           //
             TabContextOptions,      //
             TabContextResult,       //
             TabData,                //
} from '../glic_api/glic_api.js';
import {ActuationLocality, WebClientMode} from '../glic_api/glic_api.js';
import {                              //
  additionalContextPartToClientBase,  //
  additionalContextToClientBase,      //
  conversationStatusFromClient,       //
  imageBytesResultToClientBase,       //
  invokeOptionsToClientBase,          //
  panelOpeningDataToClientBase,       //
  tabContextResultToClientBase,       //
  tabDataToClientBase,                //
} from '../struct_conversions.js';

import {                        //
  bitmapN32ToRGBAImage,         //
  conversionSettings,           //
  getArrayBufferFromBigBuffer,  //
  idToClient,                   //
  optionalToClient,             //
} from './conversion_helpers.js';
import {assertNever} from './glic_client_common.js';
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

export function additionalContextPartToClient(part: AdditionalContextPartMojo):
    AdditionalContextPart|undefined {
  assertNever<Exclude<
      keyof AdditionalContextPartMojo,
      keyof NonNullable<ReturnType<typeof additionalContextPartToClientBase>>|
      'data'|'tabContext'>>();
  if (part.data) {
    const buffer = getArrayBufferFromBigBuffer(part.data.data)!;
    return {
      data: new Blob([buffer], {type: part.data.mimeType}),
      filename: optionalToClient(part.data.filename),
    };
  }
  if (part.tabContext) {
    return {tabContext: tabContextToClient(part.tabContext)};
  }
  return additionalContextPartToClientBase(part);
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

// Legacy enum helper.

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

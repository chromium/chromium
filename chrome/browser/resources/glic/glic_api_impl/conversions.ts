// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Utility functions for converting between mojom types and client API types.
// Most struct/union converters are generated at build time into
// `../struct_conversions.js` by `generate_impl/gen_struct_conversions.ts`.
// This file re-exports those alongside leaf helpers (`conversion_helpers.ts`),
// thin wrappers around `*Base` helpers (see `CONVERSION_ERRATA` in
// `gen_struct_conversions.ts` for removal plans), and the few structurally
// custom converters.

import {enumFromClient, enumToClient} from '../enum_conversions.js';
import type {                                                                //
             ActuationLocalityState as ActuationLocalityStateMojo,           //
             AdditionalContext as AdditionalContextMojo,                     //
             AdditionalContextPart as AdditionalContextPartMojo,             //
             ConversationInfo as ConversationInfoMojo,                       //
             ConversationStatus as ConversationStatusMojo,                   //
             DrivePickerOptions as DrivePickerOptionsMojo,                   //
             FileUploadPolicyState as FileUploadPolicyStateMojo,             //
             FocusedTabData as FocusedTabDataMojo,                           //
             HostCapability as HostCapabilityMojo,                           //
             ImageBytesResult as ImageBytesResultMojo,                       //
             InvokeOptions as InvokeOptionsMojo,                             //
             PanelOpeningData as PanelOpeningDataMojo,                       //
             PinCandidate as PinCandidateMojo,                               //
             ScreenshotCollectionOptions as ScreenshotCollectionOptionsMojo, //
             ScriptToolRejection as ScriptToolRejectionMojo,                 //
             ScriptToolRejectionDocument as ScriptToolRejectionDocumentMojo, //
             SendTabToSelfRequest as SendTabToSelfRequestMojo,               //
             TabContextOptions as TabContextOptionsMojo,                     //
             TabContextResult as TabContextResultMojo,                       //
             TabData as TabDataMojo,                                         //
             ZssConfig as ZssConfigMojo,                                     //
} from '../glic.mojom-webui.js';
import {                                                             //
  MicrophoneStatus as MicrophoneStatusMojo,                          //
  ScreenshotCompressionQuality as ScreenshotCompressionQualityMojo,  //
  ScreenshotImageFormat as ScreenshotImageFormatMojo,                //
  WebClientMode as WebClientModeMojo,                                //
} from '../glic.mojom-webui.js';
import type {                                                   //
             ActuationLocalityState,                            //
             AdditionalContext,                                 //
             AdditionalContextPart,                             //
             ConversationInfo,                                  //
             ConversationStatus,                                //
             DrivePickerOptions,                                //
             FileUploadPolicyState as FileUploadPolicyStateApi, //
             FocusedTabData,                                    //
             HostCapability,                                    //
             ImageBytesResult,                                  //
             InvokeOptions,                                     //
             PanelOpeningData,                                  //
             PinCandidate,                                      //
             ScreenshotCollectionOptions,                       //
             ScriptToolRejection,                               //
             SendTabToSelfRequest,                              //
             TabContextOptions,                                 //
             TabContextResult,                                  //
             TabData,                                           //
             ZssConfig,                                         //
} from '../glic_api/glic_api.js';
import {                           //
  ActuationLocality,               //
  DEFAULT_INNER_TEXT_BYTES_LIMIT,  //
  DEFAULT_PDF_SIZE_LIMIT,          //
  MicrophoneStatus,                //
  WebClientMode,                   //
} from '../glic_api/glic_api.js';
import {                                      //
  additionalContextToClientBase,              //
  annotatedPageDataToClient,                  //
  capturedRegionToClient,                     //
  conversationInfoFromClientBase,             //
  conversationStatusFromClient,               //
  imageBytesResultToClientBase,               //
  invokeOptionsToClientBase,                  //
  panelOpeningDataToClientBase,               //
  parentConversationMetadataToClient,         //
  pdfDocumentDataToClient,                    //
  pendingCapturedRegionToClient,              //
  screenshotCollectionOptionsFromClientBase,  //
  screenshotToClient,                         //
  sendTabToSelfRequestFromClientBase,         //
  tabContextOptionsFromClientBase,            //
  tabContextResultToClientBase,               //
  tabDataToClientBase,                        //
  webPageDataToClient,                        //
} from '../struct_conversions.js';

import {                        //
  bitmapN32ToRGBAImage,         //
  conversionSettings,           //
  getArrayBufferFromBigBuffer,  //
  idFromClient,                 //
  idToClient,                   //
  optionalToClient,             //
  urlFromClient,                //
  urlToClient,                  //
} from './conversion_helpers.js';
import type {RgbaImage} from './image_utils.js';
import {rgbaImageToBlob} from './image_utils.js';

export * from './conversion_helpers.js';
export * from '../struct_conversions.js';

// Thin wrappers around generated `*Base` converters (corresponding entries are
// listed in `CONVERSION_ERRATA` in `generate_impl/gen_struct_conversions.ts`).

export function sendTabToSelfRequestFromClient(request: SendTabToSelfRequest):
    SendTabToSelfRequestMojo {
  return {
    ...sendTabToSelfRequestFromClientBase(request),
    url: request.url !== undefined ?
        (URL.canParse(request.url) ? urlFromClient(request.url) : '') :
        null,
  };
}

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
    autoSend: panelOpeningData.autoSend && !!panelOpeningData.promptSuggestion,
  };
}

export function conversationInfoFromClient(conversationInfo: ConversationInfo):
    ConversationInfoMojo {
  return {
    ...conversationInfoFromClientBase(conversationInfo),
    clientData: conversationInfo.clientData ? {
      data: Array.from(new TextEncoder().encode(conversationInfo.clientData)),
    } :
                                              null,
  };
}

export function tabContextToClient(tabContext: TabContextResultMojo):
    TabContextResult {
  return {
    ...tabContextResultToClientBase(tabContext),
    tabData: tabDataToClient(tabContext.tabData),
  };
}

export function screenshotCollectionOptionsFromClient(
    options: ScreenshotCollectionOptions|
    undefined): ScreenshotCollectionOptionsMojo {
  return {
    ...screenshotCollectionOptionsFromClientBase(options ?? {}),
    screenshotImageFormat: options?.screenshotImageFormat ?
        enumFromClient(options.screenshotImageFormat) :
        ScreenshotImageFormatMojo.kJpeg,
    screenshotCompressionQuality: options?.screenshotCompressionQuality ?
        enumFromClient(options.screenshotCompressionQuality) :
        ScreenshotCompressionQualityMojo.kMedium,
  };
}

export function tabContextOptionsFromClient(options: TabContextOptions):
    TabContextOptionsMojo {
  return {
    ...tabContextOptionsFromClientBase(options),
    innerTextBytesLimit:
        options.innerTextBytesLimit ?? DEFAULT_INNER_TEXT_BYTES_LIMIT,
    viewportScreenshot: options.viewportScreenshot === true ||
        options.screenshotCollectionOptions !== undefined,
    pdfSizeLimit: options.pdfSizeLimit === undefined ?
        DEFAULT_PDF_SIZE_LIMIT :
        Math.min(Number.MAX_SAFE_INTEGER, options.pdfSizeLimit),
    screenshotCollectionOptions: screenshotCollectionOptionsFromClient(
        options.screenshotCollectionOptions),
  };
}

export function zssConfigToClient(zssConfig: ZssConfigMojo): ZssConfig {
  return {
    additionalContent: zssConfig.additionalContent || undefined,
  };
}

export function invokeOptionsToClient(options: InvokeOptionsMojo):
    InvokeOptions {
  return {
    ...invokeOptionsToClientBase(options),
    context: options.context ? additionalContextToClient(options.context) :
                               undefined,
    skillId: options.skillId || undefined,
    zssConfig: options.zssConfig ? zssConfigToClient(options.zssConfig) :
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
    name: context.name || undefined,
    frameUrl: context.frameUrl ? urlToClient(context.frameUrl) : undefined,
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

export function drivePickerOptionsFromClient(
    options: DrivePickerOptions|undefined): DrivePickerOptionsMojo {
  return {
    accountId: options?.accountId ?? '',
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

const UNGUESSABLE_TOKEN_REGEX = /^[0-9A-F]{32}$/;
const ZERO_UNGUESSABLE_TOKEN = '0'.repeat(32);
const MAX_INT32 = 0x7fffffff;

// Validates and normalizes an UnguessableToken hex string before Mojo
// serialization. `UnguessableTokenConverter` throws on non-uppercase / invalid
// tokens, and an all-zero token fails C++ StructTraits::Read and disconnects
// the Mojo pipe.
function normalizeUnguessableToken(token: unknown): string|null {
  if (typeof token !== 'string' || token.length !== 32) {
    return null;
  }
  const normalized = token.toUpperCase();
  if (!UNGUESSABLE_TOKEN_REGEX.test(normalized) ||
      normalized === ZERO_UNGUESSABLE_TOKEN) {
    return null;
  }
  return normalized;
}

export function scriptToolRejectionsFromClient(
    rejections: ScriptToolRejection[]): ScriptToolRejectionMojo[] {
  const result: ScriptToolRejectionMojo[] = [];
  for (const rejection of rejections) {
    if (!rejection || typeof rejection !== 'object' ||
        typeof rejection.reason !== 'number' ||
        !Number.isInteger(rejection.reason) || rejection.reason < 0 ||
        rejection.reason > MAX_INT32 || !Array.isArray(rejection.documents)) {
      continue;
    }
    const documents: ScriptToolRejectionDocumentMojo[] = [];
    for (const doc of rejection.documents) {
      if (!doc || typeof doc !== 'object' || !Array.isArray(doc.toolNames)) {
        continue;
      }
      const documentId = normalizeUnguessableToken(doc.documentId);
      if (documentId === null) {
        continue;
      }
      const toolNames = doc.toolNames.filter(
          (name): name is string => typeof name === 'string');
      if (toolNames.length === 0) {
        continue;
      }
      documents.push({
        tabId: typeof doc.tabId === 'string' ? idFromClient(doc.tabId) : null,
        documentId,
        toolNames,
      });
    }
    if (documents.length === 0) {
      continue;
    }
    result.push({
      reason: enumFromClient(rejection.reason),
      documents,
    });
  }
  return result;
}

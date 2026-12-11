// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {isGeminiWebOrigin} from './gemini_origins.js';
import {                          //
  arrayBufferToPngDataUrl,        //
  createBrowserContext,           //
  evictTabUploadCache,            //
  preuploadBrowserContext,        //
  resetUploaderStateForDocument,  //
} from './glic_context_uploader.js';

// General `glicPrivate` messages (e.g. `getState`, `invoke`) are reachable from
// any externally-connectable `*.google.com` page (`search.google.com`,
// `shopping.google.com`, `www.google.com`, `gemini.google.com`, etc.).
const ALLOWED_URL_PATTERN = new URLPattern('https://*.google.com/*');

const TAB_SHARING_PORT_NAME = 'glicPrivate.tabSharing';
const portsByDocumentId = new Map<string, Set<chrome.runtime.Port>>();
const lastPinnedTabIdsByDocumentId = new Map<string, Set<string>>();
const webPickerConfirmedDocumentIds = new Set<string>();
const webPickerInFlightCountByDocumentId = new Map<string, number>();
const webPickerEpochByDocumentId = new Map<string, number>();
let cachedTabPickerMode: chrome.glicPrivate.TabPickerMode|undefined;
let pinCandidatesListenerRegistered = false;
const pendingTabPickerModeByDocumentId =
    new Map<string, Promise<chrome.glicPrivate.TabPickerMode|undefined>>();

function onPinCandidatesChangedListener(documentId: string): void {
  if (!portsByDocumentId.has(documentId) ||
      !webPickerConfirmedDocumentIds.has(documentId) ||
      cachedTabPickerMode !== 'web') {
    return;
  }
  broadcastToDocumentPorts(documentId, {
    type: 'pinCandidatesChanged',
  });
}

function syncPinCandidatesListener(): void {
  const onPinCandidatesChanged = chrome.glicPrivate?.onPinCandidatesChanged;
  if (!onPinCandidatesChanged) {
    return;
  }
  const shouldListen = cachedTabPickerMode === 'web' &&
      portsByDocumentId.size > 0 &&
      (webPickerConfirmedDocumentIds.size > 0 ||
       webPickerInFlightCountByDocumentId.size > 0);
  if (shouldListen && !pinCandidatesListenerRegistered) {
    onPinCandidatesChanged.addListener(onPinCandidatesChangedListener);
    pinCandidatesListenerRegistered = true;
  } else if (!shouldListen && pinCandidatesListenerRegistered) {
    onPinCandidatesChanged.removeListener(onPinCandidatesChangedListener);
    pinCandidatesListenerRegistered = false;
  }
}

function resetWebPickerForDocument(documentId: string): void {
  webPickerEpochByDocumentId.set(
      documentId, (webPickerEpochByDocumentId.get(documentId) ?? 0) + 1);
  webPickerConfirmedDocumentIds.delete(documentId);
  syncPinCandidatesListener();
}

function updateCachedTabPickerMode(state: chrome.glicPrivate.ProfileState):
    void {
  cachedTabPickerMode =
      state.tabSharingAllowed ? state.tabPickerMode : undefined;
  if (cachedTabPickerMode !== 'web') {
    webPickerConfirmedDocumentIds.clear();
  }
  syncPinCandidatesListener();
}

function clearCachedTabPickerMode(): void {
  cachedTabPickerMode = undefined;
  webPickerConfirmedDocumentIds.clear();
  syncPinCandidatesListener();
}

function maybeClearCachedModeOnError(err: unknown): void {
  const message = err instanceof Error ? err.message : String(err);
  if (message.includes('local-glic-')) {
    clearCachedTabPickerMode();
  }
}

async function isWebTabPickerMode(documentId: string): Promise<boolean> {
  if (cachedTabPickerMode !== undefined) {
    return cachedTabPickerMode === 'web';
  }
  let pending = pendingTabPickerModeByDocumentId.get(documentId);
  if (!pending) {
    // Let structured `getState` errors (e.g. `local-account-mismatch`,
    // `local-invalid-document-id`) propagate rather than masking them into
    // `Unhandled message` on a cold service worker.
    pending =
        chrome.glicPrivate.getState(documentId)
            .then((state) => {
              updateCachedTabPickerMode(state);
              return state.tabSharingAllowed ? state.tabPickerMode : undefined;
            })
            .finally(() => {
              pendingTabPickerModeByDocumentId.delete(documentId);
            });
    pendingTabPickerModeByDocumentId.set(documentId, pending);
  }
  return (await pending) === 'web';
}

function urlMatchesAllowList(url: string): boolean {
  return ALLOWED_URL_PATTERN.test(url);
}

type GeminiWebMainFrameSender = chrome.runtime.MessageSender&{
  origin: string,
  documentId: string,
};

function isGeminiWebMainFrameSender(
    sender: chrome.runtime.MessageSender|
    undefined): sender is GeminiWebMainFrameSender {
  return Boolean(
      sender && sender.tab && !sender.tab.incognito &&
      typeof sender.origin === 'string' && isGeminiWebOrigin(sender.origin) &&
      typeof sender.documentId === 'string' && sender.documentId.length > 0 &&
      sender.frameId === 0);
}

function assertTabSharingAvailable(): void {
  if (!chrome.glicPrivate?.getPinnedTabs) {
    throw new Error('glicPrivate.tabSharing is not enabled');
  }
}

function cleanupDisconnectedDocument(documentId: string): void {
  portsByDocumentId.delete(documentId);
  lastPinnedTabIdsByDocumentId.delete(documentId);
  resetWebPickerForDocument(documentId);
  void resetUploaderStateForDocument(documentId);
}

function broadcastToDocumentPorts(documentId: string, payload: unknown): void {
  const ports = portsByDocumentId.get(documentId);
  if (!ports) {
    return;
  }
  for (const port of Array.from(ports)) {
    try {
      port.postMessage(payload);
    } catch {
      ports.delete(port);
    }
  }
  if (ports.size === 0) {
    cleanupDisconnectedDocument(documentId);
  }
}

if (chrome.glicPrivate?.onPinnedTabsChanged &&
    chrome.glicPrivate?.onTabFaviconChanged) {
  chrome.glicPrivate.onPinnedTabsChanged.addListener(
      (documentId: string, tabs: chrome.glicPrivate.TabData[]) => {
        const nextTabIds = new Set(tabs.map(tab => tab.tabId));
        const prevTabIds = lastPinnedTabIdsByDocumentId.get(documentId);
        if (prevTabIds) {
          const removedTabIds: string[] = [];
          for (const prevTabId of prevTabIds) {
            if (!nextTabIds.has(prevTabId)) {
              removedTabIds.push(prevTabId);
            }
          }
          if (removedTabIds.length > 0) {
            void evictTabUploadCache(documentId, removedTabIds);
          }
        }
        const hasConnectedPort =
            (portsByDocumentId.get(documentId)?.size ?? 0) > 0;
        if (hasConnectedPort && nextTabIds.size > 0) {
          lastPinnedTabIdsByDocumentId.set(documentId, nextTabIds);
        } else {
          lastPinnedTabIdsByDocumentId.delete(documentId);
        }
        broadcastToDocumentPorts(documentId, {
          type: 'pinnedTabsChanged',
          tabs,
        });
      });

  chrome.glicPrivate.onTabFaviconChanged.addListener(
      (documentId: string, tabId: string, favicon?: ArrayBuffer) => {
        const faviconDataUrl = favicon && favicon.byteLength > 0 ?
            arrayBufferToPngDataUrl(favicon) :
            undefined;
        broadcastToDocumentPorts(documentId, {
          type: 'tabFaviconChanged',
          tabId,
          ...(faviconDataUrl ? {faviconDataUrl} : {}),
        });
      });

  chrome.runtime.onConnectExternal.addListener((port: chrome.runtime.Port) => {
    if (port.name !== TAB_SHARING_PORT_NAME ||
        !isGeminiWebMainFrameSender(port.sender)) {
      port.disconnect();
      return;
    }

    const documentId = port.sender.documentId;
    let docPorts = portsByDocumentId.get(documentId);
    if (!docPorts) {
      docPorts = new Set();
      portsByDocumentId.set(documentId, docPorts);
    }
    docPorts.add(port);

    port.onDisconnect.addListener(() => {
      const existing = portsByDocumentId.get(documentId);
      if (!existing) {
        return;
      }
      existing.delete(port);
      if (existing.size === 0) {
        cleanupDisconnectedDocument(documentId);
      }
    });
  });
}

function isRecord(val: unknown): val is Record<string, unknown> {
  return typeof val === 'object' && val !== null && !Array.isArray(val);
}

function isUnpinTrigger(val: unknown): val is chrome.glicPrivate.UnpinTrigger {
  return val === 'web-client-unknown' || val === 'candidates-toggle' ||
      val === 'chip' || val === 'actuation';
}

chrome.runtime.onMessageExternal.addListener(
    async (rawMessage: unknown, sender: chrome.runtime.MessageSender) => {
      if (sender.tab?.incognito) {
        throw new Error('incognito not supported');
      }
      if (!sender.origin || !URL.parse(sender.origin) ||
          !urlMatchesAllowList(sender.origin)) {
        throw new Error('bad sender origin');
      }

      if (!sender.documentId) {
        throw new Error('missing documentId');
      }

      if (!isRecord(rawMessage) || typeof rawMessage['type'] !== 'string') {
        throw new Error(`Unhandled message: ${JSON.stringify(rawMessage)}`);
      }
      const messageType = rawMessage['type'];
      const rawArgs = rawMessage['args'];

      // Advertise extension-level forwarding capabilities so Gemini Web can
      // detect older Chrome builds whose `background.ts` would otherwise drop
      // `targetUrl` silently before WebIDL schema validation.
      if (messageType === 'glicPrivate.getCapabilities') {
        return {supportsInvokeTargetUrl: true};
      }

      if (messageType === 'glicPrivate.getState') {
        const state = await chrome.glicPrivate.getState(
            sender.documentId,
            isRecord(rawArgs) ? (rawArgs as chrome.glicPrivate.GetStateParams) :
                                undefined);
        updateCachedTabPickerMode(state);
        return {state};
      }

      if (messageType === 'glicPrivate.invoke' && rawArgs !== undefined) {
        let detailsCandidate: unknown = rawArgs;
        // Support old format where args was an array of arguments.
        if (Array.isArray(rawArgs)) {
          if (rawArgs.length === 0) {
            throw new Error('missing invoke details');
          }
          detailsCandidate = rawArgs[0];
        }

        if (!isRecord(detailsCandidate) ||
            typeof detailsCandidate['invocationSource'] !== 'string') {
          throw new Error('missing invocationSource');
        }
        // Keep zero `await` points before calling `chrome.glicPrivate.invoke()`
        // so `ScopedWorkerInteraction` in `DeliverMessageToWorker` stays on the
        // stack and preserves `ExtensionFunction::user_gesture()`.
        return await chrome.glicPrivate.invoke({
          promptId: typeof detailsCandidate['promptId'] === 'string' ?
              detailsCandidate['promptId'] :
              undefined,
          invocationSource: detailsCandidate['invocationSource'] as
              chrome.glicPrivate.InvocationSource,
          documentId: sender.documentId,
          inNewTab: typeof detailsCandidate['inNewTab'] === 'boolean' ?
              detailsCandidate['inNewTab'] :
              undefined,
          conversationId:
              typeof detailsCandidate['conversationId'] === 'string' ?
              detailsCandidate['conversationId'] :
              undefined,
          turnId: typeof detailsCandidate['turnId'] === 'string' ?
              detailsCandidate['turnId'] :
              undefined,
          targetUrl: typeof detailsCandidate['targetUrl'] === 'string' ?
              detailsCandidate['targetUrl'] :
              undefined,
        });
      }

      if (messageType === 'glicPrivate.hasConversation') {
        if (!isRecord(rawArgs) ||
            typeof rawArgs['conversationId'] !== 'string' ||
            rawArgs['conversationId'].length === 0) {
          return {error: 'missing conversationId'};
        }
        const isPresent =
            await chrome.glicPrivate.hasConversation(rawArgs['conversationId']);
        return {isPresent};
      }

      if (messageType === 'glicPrivate.hasActiveActuationTab') {
        if (!isRecord(rawArgs) ||
            typeof rawArgs['conversationId'] !== 'string' ||
            rawArgs['conversationId'].length === 0) {
          return {error: 'missing conversationId'};
        }
        const isPresent = await chrome.glicPrivate.hasActiveActuationTab(
            rawArgs['conversationId']);
        return {isPresent};
      }

      if (messageType === 'glicPrivate.activateTabWithConversation') {
        if (!isRecord(rawArgs) ||
            typeof rawArgs['conversationId'] !== 'string' ||
            rawArgs['conversationId'].length === 0) {
          return {error: 'missing conversationId'};
        }
        await chrome.glicPrivate.activateTabWithConversation(
            rawArgs['conversationId']);
        return;
      }

      // All conversation-binding and tab-sharing methods require a verified
      // Gemini Web primary main-frame sender and kApiGlicPrivateTabSharing.
      if (messageType === 'glicPrivate.switchConversation' ||
          messageType === 'glicPrivate.registerConversation' ||
          messageType.startsWith('glicPrivate.tabSharing.')) {
        if (!isGeminiWebMainFrameSender(sender)) {
          throw new Error('bad sender origin');
        }
        assertTabSharingAvailable();
      }

      if (messageType === 'glicPrivate.switchConversation') {
        // Reset uploader state BEFORE calling C++ switchConversation so that
        // synchronous onPinnedTabsChanged events dispatched during switching
        // never race with a post-switch cache wipe.
        lastPinnedTabIdsByDocumentId.delete(sender.documentId);
        resetWebPickerForDocument(sender.documentId);
        await resetUploaderStateForDocument(sender.documentId);
        const switchInfo: chrome.glicPrivate.SwitchConversationInfo|undefined =
            isRecord(rawArgs) ? {
              ...(typeof rawArgs['conversationId'] === 'string' ?
                      {conversationId: rawArgs['conversationId']} :
                      {}),
              ...(typeof rawArgs['conversationTitle'] === 'string' ?
                      {conversationTitle: rawArgs['conversationTitle']} :
                      {}),
              ...(typeof rawArgs['turnId'] === 'string' ?
                      {turnId: rawArgs['turnId']} :
                      {}),
            } :
                                undefined;
        await chrome.glicPrivate.switchConversation(
            sender.documentId, switchInfo);
        return {ok: true};
      }

      if (messageType === 'glicPrivate.registerConversation') {
        if (!isRecord(rawArgs) ||
            typeof rawArgs['conversationId'] !== 'string' ||
            rawArgs['conversationId'].length === 0) {
          throw new Error('missing conversationId');
        }
        await chrome.glicPrivate.registerConversation(sender.documentId, {
          conversationId: rawArgs['conversationId'],
          ...(typeof rawArgs['conversationTitle'] === 'string' ?
                  {conversationTitle: rawArgs['conversationTitle']} :
                  {}),
          ...(typeof rawArgs['turnId'] === 'string' ?
                  {turnId: rawArgs['turnId']} :
                  {}),
        });
        return {ok: true};
      }

      if (messageType === 'glicPrivate.tabSharing.openPinnedTabPicker') {
        await chrome.glicPrivate.openPinnedTabPicker(sender.documentId);
        return {ok: true};
      }

      if (messageType === 'glicPrivate.tabSharing.getPinCandidates' &&
          await isWebTabPickerMode(sender.documentId)) {
        const opts: chrome.glicPrivate.GetPinCandidatesOptions = {};
        if (isRecord(rawArgs)) {
          if (typeof rawArgs['query'] === 'string') {
            opts.query = rawArgs['query'];
          }
          if (typeof rawArgs['maxCandidates'] === 'number' &&
              Number.isFinite(rawArgs['maxCandidates'])) {
            opts.maxCandidates = Math.min(
                Math.max(1, Math.floor(rawArgs['maxCandidates'])), 2147483647);
          }
        }
        const epoch = webPickerEpochByDocumentId.get(sender.documentId) ?? 0;
        const hadPort = portsByDocumentId.has(sender.documentId);
        if (hadPort) {
          webPickerInFlightCountByDocumentId.set(
              sender.documentId,
              (webPickerInFlightCountByDocumentId.get(sender.documentId) ?? 0) +
                  1);
          syncPinCandidatesListener();
        }
        let snapshot: chrome.glicPrivate.PinCandidatesSnapshot;
        try {
          snapshot = await chrome.glicPrivate.getPinCandidates(
              sender.documentId, opts);
          if ((webPickerEpochByDocumentId.get(sender.documentId) ?? 0) ===
                  epoch &&
              portsByDocumentId.has(sender.documentId) &&
              cachedTabPickerMode === 'web') {
            webPickerConfirmedDocumentIds.add(sender.documentId);
          }
        } catch (err) {
          maybeClearCachedModeOnError(err);
          throw err;
        } finally {
          if (hadPort) {
            const remaining =
                (webPickerInFlightCountByDocumentId.get(sender.documentId) ??
                 1) -
                1;
            if (remaining <= 0) {
              webPickerInFlightCountByDocumentId.delete(sender.documentId);
            } else {
              webPickerInFlightCountByDocumentId.set(
                  sender.documentId, remaining);
            }
            syncPinCandidatesListener();
          }
        }
        return {
          tabs: snapshot.windows.flatMap(
              (w) => w.tabs.map((tab) => ({
                                  tabId: tab.tabId,
                                  title: tab.title,
                                  ...(tab.faviconDataUrl ?
                                          {faviconDataUrl: tab.faviconDataUrl} :
                                          {}),
                                  isPinned: tab.isPinned,
                                }))),
          maxSelectableTabs: snapshot.maxSelectableTabs,
        };
      }

      if (messageType === 'glicPrivate.tabSharing.pinTabs' &&
          await isWebTabPickerMode(sender.documentId)) {
        if (!isRecord(rawArgs) || !Array.isArray(rawArgs['tabIds']) ||
            !rawArgs['tabIds'].every(id => typeof id === 'string')) {
          throw new Error('missing tabIds');
        }
        try {
          const ok = await chrome.glicPrivate.pinTabs(
              sender.documentId, rawArgs['tabIds'] as string[]);
          return {ok};
        } catch (err) {
          maybeClearCachedModeOnError(err);
          throw err;
        }
      }

      if (messageType === 'glicPrivate.tabSharing.getPinnedTabs') {
        const tabs = await chrome.glicPrivate.getPinnedTabs(sender.documentId);
        return {tabs};
      }

      if (messageType === 'glicPrivate.tabSharing.getTabFaviconById') {
        if (!isRecord(rawArgs) || typeof rawArgs['tabId'] !== 'string' ||
            rawArgs['tabId'].length === 0) {
          throw new Error('missing tabId');
        }
        const faviconBuf = await chrome.glicPrivate.getTabFaviconById(
            sender.documentId, rawArgs['tabId']);
        if (!faviconBuf || faviconBuf.byteLength === 0) {
          return {};
        }
        return {faviconDataUrl: arrayBufferToPngDataUrl(faviconBuf)};
      }

      if (messageType === 'glicPrivate.tabSharing.unpinTabs') {
        if (!isRecord(rawArgs) || !Array.isArray(rawArgs['tabIds']) ||
            !rawArgs['tabIds'].every(id => typeof id === 'string')) {
          throw new Error('missing tabIds');
        }
        const tabIds = rawArgs['tabIds'] as string[];
        const ok = await chrome.glicPrivate.unpinTabs(
            sender.documentId, tabIds,
            isUnpinTrigger(rawArgs['unpinTrigger']) ?
                {unpinTrigger: rawArgs['unpinTrigger']} :
                undefined);
        await evictTabUploadCache(sender.documentId, tabIds);
        return {ok};
      }

      if (messageType === 'glicPrivate.tabSharing.unpinAllTabs') {
        const trigger =
            isRecord(rawArgs) && isUnpinTrigger(rawArgs['unpinTrigger']) ?
            {unpinTrigger: rawArgs['unpinTrigger']} :
            undefined;
        await chrome.glicPrivate.unpinAllTabs(sender.documentId, trigger);
        lastPinnedTabIdsByDocumentId.delete(sender.documentId);
        await resetUploaderStateForDocument(sender.documentId);
        return {ok: true};
      }

      if (messageType === 'glicPrivate.tabSharing.preuploadBrowserContext') {
        return await preuploadBrowserContext(
            sender.documentId,
            Boolean(isRecord(rawArgs) && rawArgs['forceUpload']));
      }

      if (messageType === 'glicPrivate.tabSharing.createBrowserContext') {
        return await createBrowserContext(sender.documentId);
      }

      if (messageType === 'glicPrivate.tabSharing.resetState') {
        lastPinnedTabIdsByDocumentId.delete(sender.documentId);
        resetWebPickerForDocument(sender.documentId);
        await resetUploaderStateForDocument(sender.documentId);
        return {ok: true};
      }

      throw new Error(`Unhandled message: ${JSON.stringify(rawMessage)}`);
    });

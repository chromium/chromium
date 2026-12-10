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
        await resetUploaderStateForDocument(sender.documentId);
        return {ok: true};
      }

      throw new Error(`Unhandled message: ${JSON.stringify(rawMessage)}`);
    });

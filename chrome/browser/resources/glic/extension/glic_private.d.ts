// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Ambient TypeScript definitions for the chrome.glicPrivate API.
 */

declare namespace chrome {
  export namespace runtime {
    export const onConnectExternal: PortEvent;
  }

  export namespace glicPrivate {
    export enum ProfileReadyState {
      ERROR = 'error',
      SIGN_IN_REQUIRED = 'sign-in-required',
      READY = 'ready',
      DISABLED_BY_ADMIN = 'disabled-by-admin',
      INELIGIBLE = 'ineligible',
      LOCATION_MISMATCH = 'location-mismatch',
      INELIGIBLE_ACCOUNT = 'ineligible-account',
    }

    export type TabPickerMode = 'modal'|'iframe'|'web';

    export interface ProfileState {
      isEnabled: boolean;
      isEnabledAndConsented: boolean;
      readyState: ProfileReadyState;
      liveAllowed: boolean;
      shareImageAllowed: boolean;
      actuationAllowed: boolean;
      userEnableActuationOnWeb: boolean;
      invocationSourceEnabled: boolean;
      tabSharingAllowed: boolean;
      tabPickerMode?: TabPickerMode;
    }

    export enum InvocationSource {
      UNKNOWN = 'unknown',
      UNIVERSAL_CART = 'universal-cart',
      PROMOTION_PAGE = 'promotion-page',
      WEB_CONTINUITY = 'web-continuity',
    }

    export interface GetStateParams {
      invocationSource?: InvocationSource;
    }

    export interface InvokeDetails {
      promptId?: string;
      invocationSource: InvocationSource;
      documentId: string;
      inNewTab?: boolean;
      conversationId?: string;
      turnId?: string;
      targetUrl?: string;
    }

    export interface SwitchConversationInfo {
      conversationId?: string;
      conversationTitle?: string;
      turnId?: string;
    }

    export interface RegisterConversationInfo {
      conversationId: string;
      conversationTitle?: string;
      turnId?: string;
    }

    export interface ContextUploadConfig {
      uploadGrpcUrl?: string;
      uploadScottyUrl: string;
      authToken: string;
    }

    export enum ErrorCode {
      LOCAL_INVALID_INVOCATION_SOURCE = 'local-invalid-invocation-source',
      LOCAL_MISSING_PROMPT_ID = 'local-missing-prompt-id',
      SERVER_MISSING_PROMPT = 'server-missing-prompt',
      HTTP_ERROR = 'http-error',
      PARSE_ERROR = 'parse-error',
      LOCAL_NO_ACTIVE_TAB = 'local-no-active-tab',
      LOCAL_GLIC_NOT_ENABLED = 'local-glic-not-enabled',
      LOCAL_GLIC_NOT_READY = 'local-glic-not-ready',
      LOCAL_GLIC_ACTUATION_NOT_ALLOWED = 'local-glic-actuation-not-allowed',
      LOCAL_GLIC_NOT_ENABLED_AND_CONSENTED =
          'local-glic-not-enabled-and-consented',
      LOCAL_ACCOUNT_MISMATCH = 'local-account-mismatch',
      LOCAL_INVALID_DOCUMENT_ID = 'local-invalid-document-id',
      LOCAL_CONVERSATION_NOT_FOUND = 'local-conversation-not-found',
      LOCAL_NO_BOUND_TABS = 'local-no-bound-tabs',
      LOCAL_TAB_NOT_IN_WINDOW = 'local-tab-not-in-window',
      LOCAL_GLIC_ACCESS_FROM_PAGE_DISABLED =
          'local-glic-access-from-page-disabled',
      LOCAL_MISSING_USER_GESTURE = 'local-missing-user-gesture',
      LOCAL_INVALID_TARGET_URL = 'local-invalid-target-url',
      TAB_NOT_PINNED = 'tab-not-pinned',
      TAB_NOT_ELIGIBLE = 'tab-not-eligible',
      TAB_ELIGIBILITY_UNKNOWN = 'tab-eligibility-unknown',
      LOCAL_TAB_PICKER_MODAL_DISABLED = 'local-tab-picker-modal-disabled',
      LOCAL_TAB_PICKER_IFRAME_DISABLED = 'local-tab-picker-iframe-disabled',
      LOCAL_INVALID_TAB_PICKER_SUBFRAME = 'local-invalid-tab-picker-subframe',
      LOCAL_INVALID_TAB_PICKER_CALLER = 'local-invalid-tab-picker-caller',
      LOCAL_SERVICE_WORKER_REQUIRED = 'local-service-worker-required',
      LOCAL_RATE_LIMITED = 'local-rate-limited',
    }

    export function getState(documentId: string, params?: GetStateParams):
        Promise<ProfileState>;

    export function invoke(details: InvokeDetails): Promise<void>;

    export function hasConversation(conversationId: string): Promise<boolean>;

    export function hasActiveActuationTab(conversationId: string):
        Promise<boolean>;

    export function activateTabWithConversation(conversationId: string):
        Promise<void>;

    export function switchConversation(
        documentId: string, info?: SwitchConversationInfo): Promise<void>;

    export function registerConversation(
        documentId: string, info: RegisterConversationInfo): Promise<void>;

    export function getModelQualityClientId(documentId: string):
        Promise<string>;

    export function getContextUploadConfig(
        documentId: string,
        invalidatedToken?: string): Promise<ContextUploadConfig>;

    export type UnpinTrigger =
        'web-client-unknown'|'candidates-toggle'|'chip'|'actuation';

    export interface TabData {
      tabId: string;
      title?: string;
    }

    export interface UnpinTabsOptions {
      unpinTrigger?: UnpinTrigger;
    }

    export interface TabContextOptions {
      annotatedPageContent?: boolean;
      maxMetaTags?: number;
    }

    export interface AnnotatedPageData {
      annotatedPageContent?: ArrayBuffer;
    }

    export interface TabContextResult {
      tabData: TabData;
      annotatedPageData?: AnnotatedPageData;
    }

    export interface GetPinCandidatesOptions {
      maxCandidates?: number;
      query?: string;
    }

    export interface PinCandidateTab {
      tabId: string;
      title: string;
      domain: string;
      faviconDataUrl?: string;
      isPinned: boolean;
    }

    export interface PinCandidateWindow {
      windowId: string;
      windowLabel: string;
      isCurrentWindow: boolean;
      tabs: PinCandidateTab[];
    }

    export interface PinCandidatesSnapshot {
      windows: PinCandidateWindow[];
      maxSelectableTabs: number;
    }

    export interface TabSharingEvent<T> {
      addListener(callback: T): void;
      removeListener(callback: T): void;
      hasListener(callback: T): boolean;
    }

    export function openPinnedTabPicker(documentId: string): Promise<void>;

    export function getEmbedderDocumentId(): Promise<string>;

    export function getPinCandidates(
        documentId: string,
        options?: GetPinCandidatesOptions): Promise<PinCandidatesSnapshot>;

    export function pinTabs(documentId: string, tabIds: string[]):
        Promise<boolean>;

    export function getPinnedTabs(documentId: string): Promise<TabData[]>;

    export function getTabFaviconById(documentId: string, tabId: string):
        Promise<ArrayBuffer|null|undefined>;

    export function unpinTabs(
        documentId: string, tabIds: string[],
        options?: UnpinTabsOptions): Promise<boolean>;

    export function unpinAllTabs(
        documentId: string, options?: UnpinTabsOptions): Promise<void>;

    export function getContextFromTab(
        documentId: string, tabId: string,
        options?: TabContextOptions): Promise<TabContextResult>;

    export const onPinnedTabsChanged:
        TabSharingEvent<(documentId: string, tabs: TabData[]) => void>;

    export const onTabFaviconChanged: TabSharingEvent<
        (documentId: string, tabId: string, favicon?: ArrayBuffer) => void>;

    export const onPinCandidatesChanged:
        TabSharingEvent<(documentId: string) => void>;
  }
}

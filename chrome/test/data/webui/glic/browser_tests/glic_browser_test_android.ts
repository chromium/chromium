// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {GlicBrowserHost, GlicWebClient, InvokeOptions, OpenPanelInfo, PanelOpeningData, PanelState, TabData, WebClientMode} from '/glic/glic_api/glic_api.js';

import {createGlicHostRegistryOnLoad} from '../api_boot.js';

const kWebClientModeText = 0 as WebClientMode;

interface InvocationRecord {
  invocationSource: InvokeOptions['invocationSource'];
  prompts: string[];
}

declare global {
  interface Window {
    glicTestClient?: GlicTestWebClient;
  }
}

export class GlicTestWebClient implements GlicWebClient {
  browserHost: GlicBrowserHost|null = null;
  lastPrompt: string = '';
  focusedTabUrl: string = '';
  private invocationCount: number = 0;
  private lastInvocation: InvocationRecord|null = null;
  private lastPanelOpenInvocationSource: number|null = null;
  private promptResolve?: (prompt: string) => void;
  private promptPromise: Promise<string> = new Promise((resolve) => {
    this.promptResolve = resolve;
  });
  private invocationResolve?: (invocation: InvocationRecord) => void;
  private invocationPromise: Promise<InvocationRecord> =
      new Promise((resolve) => {
        this.invocationResolve = resolve;
      });
  private panelOpenResolve?: (invocationSource: number) => void;
  private panelOpenPromise: Promise<number> = new Promise((resolve) => {
    this.panelOpenResolve = resolve;
  });

  async initialize(browser: GlicBrowserHost): Promise<void> {
    this.browserHost = browser;
  }

  async notifyPanelWillOpen(panelOpeningData: PanelOpeningData&PanelState):
      Promise<OpenPanelInfo> {
    if (panelOpeningData.invocationSource !== undefined) {
      const source = panelOpeningData.invocationSource as number;
      this.lastPanelOpenInvocationSource = source;
      if (this.panelOpenResolve) {
        this.panelOpenResolve(source);
      }
    }
    return {startingMode: kWebClientModeText};
  }

  async invoke(options: InvokeOptions): Promise<void> {
    this.invocationCount += 1;
    const prompts = options.prompts ? [...options.prompts] : [];
    this.lastPrompt = prompts[0] || '';
    this.lastInvocation = {
      invocationSource: options.invocationSource,
      prompts,
    };
    if (this.promptResolve) {
      this.promptResolve(this.lastPrompt);
    }
    if (this.invocationResolve) {
      this.invocationResolve(this.lastInvocation);
    }
  }

  getInvocationCount(): number {
    return this.invocationCount;
  }

  async waitForPanelOpenInvocationSource(): Promise<number> {
    if (this.lastPanelOpenInvocationSource !== null) {
      return this.lastPanelOpenInvocationSource;
    }
    return this.panelOpenPromise;
  }

  async waitForInvocation(): Promise<InvocationRecord> {
    if (this.lastInvocation) {
      return this.lastInvocation;
    }
    return this.invocationPromise;
  }

  async waitForPrompt(): Promise<string> {
    if (this.lastPrompt) {
      return this.lastPrompt;
    }
    return this.promptPromise;
  }

  async getContextFromFocusedTabUrl(): Promise<string> {
    if (!this.browserHost) {
      return 'error: no browserHost';
    }
    if (!this.browserHost.getContextFromFocusedTab) {
      return 'error: getContextFromFocusedTab is not supported';
    }
    try {
      const result = await this.browserHost.getContextFromFocusedTab(
          {viewportScreenshot: false});
      const tabData: TabData|undefined = result?.tabData;
      this.focusedTabUrl = tabData?.url || 'null result';
      return this.focusedTabUrl;
    } catch (e) {
      this.focusedTabUrl = `error: ${e}`;
      return this.focusedTabUrl;
    }
  }
}

const client = new GlicTestWebClient();
window.glicTestClient = client;

createGlicHostRegistryOnLoad().then((registry) => {
  registry.registerWebClient(client);
});

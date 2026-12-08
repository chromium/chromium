// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// cc_file_path: chrome/browser/glic/host/glic_focus_browsertest.cc

import {ApiTestFixtureBase, assertEquals, assertFalse, runUntil, testMain} from './browser_test_base.js';

class GlicFocusBrowserTest extends ApiTestFixtureBase {
  override async setUpTest() {
    await this.client.waitForFirstOpen();
  }

  async testFocusOnSidePanelOpen() {
    await runUntil(() => document.activeElement?.id === 'inputBox');
    await runUntil(() => document.hasFocus());
  }

  async testFocusOnInvoke() {
    await runUntil(() => document.activeElement?.id === 'inputBox');
    await runUntil(() => document.hasFocus());
  }

  async testBlurOnOmniboxFocus() {
    await runUntil(() => document.hasFocus());
    // Pass control to C++ to request focus on omnibox. This should trigger
    // blur on the side panel.
    await this.advanceToNextStep();
    await runUntil(() => !document.hasFocus());
  }

  async testFocusRestoredOnTabSwitchBack() {
    await runUntil(() => document.activeElement?.id === 'inputBox');
    await runUntil(() => document.hasFocus());
    // Pass control to C++ to switch to another tab and back. The side panel
    // should have focus again.
    await this.advanceToNextStep();
    await runUntil(() => document.hasFocus());
    assertEquals(document.activeElement?.id, 'inputBox');
  }

  async testFocusRestoredWhenEmbedderAlreadyActive() {
    await runUntil(() => document.activeElement?.id === 'inputBox');
    await runUntil(() => document.hasFocus());
    // Pass control to C++ to switch away, return to this tab, and activate
    // its embedder without focus before the async reshow runs. Focus should
    // still return to this tab's side panel.
    await this.advanceToNextStep();
    await runUntil(() => document.hasFocus());
    assertEquals(document.activeElement?.id, 'inputBox');
  }

  async testFocusNotStolenOnTabSwitchBack() {
    await runUntil(() => document.hasFocus());
    // Pass control to C++ to focus the omnibox, then switch to another tab and
    // back. The side panel should not have taken focus.
    await this.advanceToNextStep();
    assertFalse(document.hasFocus());
  }

  async testFocusNotStolenInInactiveWindow() {
    await runUntil(() => document.activeElement?.id === 'inputBox');
    await runUntil(() => document.hasFocus());
    // Pass control to C++ to deactivate the window, then reactivate this tab in
    // the inactive window. The side panel should not take focus.
    await this.advanceToNextStep();
    assertFalse(document.hasFocus());
  }

  async testFocusNotStolenInSplitView() {
    await runUntil(() => document.activeElement?.id === 'inputBox');
    await runUntil(() => document.hasFocus());
    // Pass control to C++ to switch between Split View tabs. Returning to this
    // tab in a split should not pull focus back to the side panel.
    await this.advanceToNextStep();
    assertFalse(document.hasFocus());
  }

  async testFocusPreservedOnReload() {
    await runUntil(() => document.activeElement?.id === 'inputBox');
    await runUntil(() => document.hasFocus());
  }

  async testFocusPreservedOnDetachedReload() {
    await runUntil(() => document.activeElement?.id === 'inputBox');
    await runUntil(() => document.hasFocus());
  }
}

const TEST_FIXTURES = [
  GlicFocusBrowserTest,
];

testMain(TEST_FIXTURES);

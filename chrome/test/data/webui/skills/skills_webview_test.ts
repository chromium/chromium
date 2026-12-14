// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://skills/loading_page.js';

import {loadTimeData} from '//resources/js/load_time_data.js';
import {ErrorType} from 'chrome://skills/error_page.js';
import {SkillsDialogType} from 'chrome://skills/skill.mojom-webui.js';
import {setAutosizeLimits} from 'chrome://skills/v2/skills_dialog_autosize.js';
import {SkillsWebview} from 'chrome://skills/v2/skills_webview.js';
import type {SkillsWebviewBridge} from 'chrome://skills/v2/skills_webview_bridge.js';
import {IS_SAVING_GEMINI_QUERY_PARAMETER, SkillSource, SOURCE_QUERY_PARAMETER} from 'chrome://skills/v2/skills_webview_bridge_constants.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNull, assertTrue} from 'chrome://webui-test/chai_assert.js';

class TestSkillsWebview extends SkillsWebview {
  getRemoteUrlForTesting(): string {
    return this.remoteUrl;
  }
}

suite('SkillsWebviewTest', () => {
  setup(() => {
    if (!loadTimeData.isInitialized()) {
      loadTimeData.data = {};
    }
    loadTimeData.overrideValues({
      isSkillsSupported: true,
      isSkillsEnabled: true,
    });
  });

  test('SkillsWebview_SavingGeminiQuery', () => {
    loadTimeData.overrideValues({
      devMode: true,
      isSkillsWebViewV2Enabled: true,
      dialogType: SkillsDialogType.kAdd,
      skillId: '',
      skillPrompt: 'save this prompt',
    });

    const webviewApp = new TestSkillsWebview();
    const url = new URL(webviewApp.getRemoteUrlForTesting());
    assertEquals(
        'true', url.searchParams.get(IS_SAVING_GEMINI_QUERY_PARAMETER));
    assertEquals(null, url.searchParams.get(SOURCE_QUERY_PARAMETER));
  });

  test('SkillsWebview_AddWithId_FirstPartySkill', () => {
    loadTimeData.overrideValues({
      devMode: true,
      isSkillsWebViewV2Enabled: true,
      dialogType: SkillsDialogType.kAdd,
      skillId: 'some_id',
    });

    const webviewApp = new TestSkillsWebview();
    const url = new URL(webviewApp.getRemoteUrlForTesting());
    assertEquals('some_id', url.searchParams.get('id'));
    assertEquals(
        SkillSource.FIRST_PARTY, url.searchParams.get(SOURCE_QUERY_PARAMETER));
  });

  test('SkillsWebview_EditWithId_UserSkill', () => {
    loadTimeData.overrideValues({
      devMode: true,
      isSkillsWebViewV2Enabled: true,
      dialogType: SkillsDialogType.kEdit,
      skillId: 'some_id',
    });

    const webviewApp = new TestSkillsWebview();
    const url = new URL(webviewApp.getRemoteUrlForTesting());
    assertEquals('some_id', url.searchParams.get('id'));
    assertEquals(
        SkillSource.USER, url.searchParams.get(SOURCE_QUERY_PARAMETER));
  });

  test('SkillsWebview_LanguageCode', () => {
    loadTimeData.overrideValues({
      devMode: true,
      isSkillsWebViewV2Enabled: true,
      languageCode: 'es',
    });

    const webviewApp = new TestSkillsWebview();
    const url = new URL(webviewApp.getRemoteUrlForTesting());
    assertEquals('es', url.searchParams.get('hl'));
  });

  test('SkillsWebview_EmptyLanguageCode_OmitHl', () => {
    loadTimeData.overrideValues({
      devMode: true,
      isSkillsWebViewV2Enabled: true,
      languageCode: '',
    });

    const webviewApp = new TestSkillsWebview();
    const url = new URL(webviewApp.getRemoteUrlForTesting());
    assertEquals(null, url.searchParams.get('hl'));
  });

  test('SkillsWebview_NullLanguageCode_OmitHl', () => {
    loadTimeData.overrideValues({
      devMode: true,
      isSkillsWebViewV2Enabled: true,
      languageCode: null,
    });

    const webviewApp = new TestSkillsWebview();
    const url = new URL(webviewApp.getRemoteUrlForTesting());
    assertEquals(null, url.searchParams.get('hl'));
  });

  test('SkillsWebview_ShowsLoadingPageUntilHandshake', () => {
    loadTimeData.overrideValues({
      devMode: true,
      isSkillsWebViewV2Enabled: true,
      isSkillsEnabled: true,
    });
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const webview = document.createElement('webview');
    webview.id = 'webview';
    webview.setAttribute('hidden', '');
    webview.setAttribute('autosize', 'on');
    webview.setAttribute('minheight', '200');
    webview.setAttribute('maxheight', '710');
    const loadingPage = document.createElement('loading-page');
    loadingPage.id = 'loading-page';
    const errorPage = document.createElement('error-page');
    errorPage.id = 'error-page';
    errorPage.setAttribute('hidden', '');
    document.body.appendChild(webview);
    document.body.appendChild(loadingPage);
    document.body.appendChild(errorPage);

    new SkillsWebview();
    assertFalse(loadingPage.hasAttribute('hidden'));
    assertTrue(errorPage.hasAttribute('hidden'));
    assertTrue(webview.hasAttribute('hidden'));
  });

  test('SkillsWebview_Disabled_ShowsErrorPage', async () => {
    loadTimeData.overrideValues({
      devMode: true,
      isSkillsWebViewV2Enabled: true,
      isSkillsEnabled: false,
    });
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const webview = document.createElement('webview');
    webview.id = 'webview';
    webview.setAttribute('autosize', 'on');
    webview.setAttribute('minwidth', '512');
    webview.setAttribute('minheight', '200');
    webview.setAttribute('maxwidth', '512');
    webview.setAttribute('maxheight', '710');
    const loadingPage = document.createElement('loading-page');
    loadingPage.id = 'loading-page';
    const errorPage = document.createElement('error-page');
    errorPage.id = 'error-page';
    errorPage.setAttribute('hidden', '');
    document.body.appendChild(webview);
    document.body.appendChild(loadingPage);
    document.body.appendChild(errorPage);

    const webviewApp = new SkillsWebview();
    await webviewApp.init();

    assertTrue(loadingPage.hasAttribute('hidden'));
    assertFalse(errorPage.hasAttribute('hidden'));
    assertEquals(ErrorType.SKILLS_DISABLED, errorPage.errorType);
    assertEquals('true', webview.getAttribute('hidden'));
  });

  test('SkillsWebview_Unsupported_ShowsErrorPage', async () => {
    loadTimeData.overrideValues({
      devMode: true,
      isSkillsWebViewV2Enabled: true,
      isSkillsSupported: false,
      isSkillsEnabled: true,
    });
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const webview = document.createElement('webview');
    webview.id = 'webview';
    const loadingPage = document.createElement('loading-page');
    loadingPage.id = 'loading-page';
    const errorPage = document.createElement('error-page');
    errorPage.id = 'error-page';
    errorPage.setAttribute('hidden', '');
    document.body.appendChild(webview);
    document.body.appendChild(loadingPage);
    document.body.appendChild(errorPage);

    const webviewApp = new SkillsWebview();
    await webviewApp.init();

    assertTrue(loadingPage.hasAttribute('hidden'));
    assertFalse(errorPage.hasAttribute('hidden'));
    assertEquals(ErrorType.SKILLS_UNSUPPORTED, errorPage.errorType);
    await errorPage.updateComplete;
    assertEquals(
        loadTimeData.getString('unsupportedErrorPageTitle'),
        errorPage.shadowRoot?.querySelector('#errorTitle')?.textContent);
    assertEquals('true', webview.getAttribute('hidden'));
  });

  test('LoadingPage_RendersPageSkeletonByDefault', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const loadingPage = document.createElement('loading-page');
    document.body.appendChild(loadingPage);
    await loadingPage.updateComplete;

    assertTrue(!!loadingPage.shadowRoot?.querySelector('.app-layout'));
    assertEquals(null, loadingPage.shadowRoot?.querySelector('.dialog-layout'));
  });

  test('LoadingPage_RendersDialogSkeletonWhenDialogIsTrue', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const loadingPage = document.createElement('loading-page');
    loadingPage.dialog = true;
    document.body.appendChild(loadingPage);
    await loadingPage.updateComplete;

    assertTrue(!!loadingPage.shadowRoot?.querySelector('.dialog-layout'));
  });

  test('LoadingPage_RendersEditorSkeletonWhenEditorIsTrue', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const loadingPage = document.createElement('loading-page');
    loadingPage.editor = true;
    document.body.appendChild(loadingPage);
    await loadingPage.updateComplete;

    // Look for an editor specific element.
    assertTrue(
        !!loadingPage.shadowRoot?.querySelector('.skeleton-editor-card'));
  });

  test('SkillsWebview_OnUserSkillsUpdated_CallsBridge', () => {
    class BridgeMockSkillsWebview extends SkillsWebview {
      sentSkillsUpdated = false;
      override bridge = {
        sendSkillsUpdated: () => {
          this.sentSkillsUpdated = true;
        },
      } as unknown as SkillsWebviewBridge;
    }

    const webviewApp = new BridgeMockSkillsWebview();
    webviewApp.onUserSkillsUpdated();
    assertTrue(webviewApp.sentSkillsUpdated);
  });

  test('ErrorPage_DoesNotRenderCancelButtonByDefault', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const errorPage = document.createElement('error-page');
    document.body.appendChild(errorPage);
    await errorPage.updateComplete;

    assertNull(errorPage.shadowRoot?.querySelector('#cancelButton'));
  });

  test('ErrorPage_RendersCancelButtonWhenDialogIsTrue', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const errorPage = document.createElement('error-page');
    errorPage.dialog = true;
    document.body.appendChild(errorPage);
    await errorPage.updateComplete;

    assertTrue(!!errorPage.shadowRoot?.querySelector('#cancelButton'));
  });

  test('ErrorPage_RendersSignInButtonWhenDialogAndGlicNotEnabled', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const errorPage = document.createElement('error-page');
    errorPage.dialog = true;
    errorPage.errorType = ErrorType.GLIC_NOT_ENABLED;
    document.body.appendChild(errorPage);
    await errorPage.updateComplete;

    assertTrue(!!errorPage.shadowRoot?.querySelector('#signInButton'));
  });

  test(
      'ErrorPage_DoesNotRenderSignInButtonWhenDialogAndSkillsDisabled',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        const errorPage = document.createElement('error-page');
        errorPage.dialog = true;
        errorPage.errorType = ErrorType.SKILLS_DISABLED;
        document.body.appendChild(errorPage);
        await errorPage.updateComplete;

        assertNull(errorPage.shadowRoot?.querySelector('#signInButton'));
      });
});

suite('SkillsDialogAutosizeTest', () => {
  let webview: HTMLElement;

  setup(() => {
    webview = document.createElement('webview');
  });

  function assertLimits(width: number, minHeight: number, maxHeight: number) {
    assertEquals(String(width), webview.getAttribute('minwidth'));
    assertEquals(String(width), webview.getAttribute('maxwidth'));
    assertEquals(String(minHeight), webview.getAttribute('minheight'));
    assertEquals(String(maxHeight), webview.getAttribute('maxheight'));
  }

  test('UsesDialogSizeAtDefaultZoom', () => {
    setAutosizeLimits(webview, 512);
    assertLimits(512, 200, 710);
  });

  test('ShrinksLimitsWhenZoomedIn', () => {
    // At 200% zoom, the 512 DIP wide dialog is 256 CSS pixels wide.
    setAutosizeLimits(webview, 256);
    assertLimits(256, 100, 355);
  });

  test('RoundsLimitsDown', () => {
    // At 175% zoom, the dialog is 512 / 1.75 = 292.57 CSS pixels wide.
    // 200 / 1.75 = 114.29 and 710 / 1.75 = 405.71.
    setAutosizeLimits(webview, 512 / 1.75);
    assertLimits(292, 114, 405);
  });

  test('GrowsLimitsWhenZoomedOut', () => {
    // At 50% zoom, the dialog is 1024 CSS pixels wide.
    setAutosizeLimits(webview, 1024);
    assertLimits(1024, 400, 1420);
  });

  test('FallsBackToDefaultZoomWithoutViewportWidth', () => {
    setAutosizeLimits(webview, 0);
    assertLimits(512, 200, 710);
  });

  test('SetsOnlyChangedLimits', () => {
    setAutosizeLimits(webview, 256);
    const observer = new MutationObserver(() => {});
    observer.observe(webview, {attributes: true});

    setAutosizeLimits(webview, 256);
    assertDeepEquals([], observer.takeRecords());

    // 200 * 257 / 512 = 100.39 rounds down to the same minheight as before.
    setAutosizeLimits(webview, 257);
    assertDeepEquals(
        ['minwidth', 'maxwidth', 'maxheight'],
        observer.takeRecords().map(record => record.attributeName));
    observer.disconnect();
  });
});

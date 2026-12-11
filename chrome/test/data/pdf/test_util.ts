// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Utilities that are used in multiple tests.

// clang-format off
import './test_bookmarks.js';

import type {DocumentDimensions, LayoutOptions, PdfViewerElement, SaveMessage, ViewerToolbarElement, TextAnnotation} from 'chrome-extension://mhjfbmdgcfjbbpaeojofohoefgiehjai/pdf_viewer_wrapper.js';
import {PostMessageDataType, resetForTesting as resetMetricsForTesting, UserAction, Viewport} from 'chrome-extension://mhjfbmdgcfjbbpaeojofohoefgiehjai/pdf_viewer_wrapper.js';
// <if expr="enable_pdf_ink2">
import type {AnnotationBrush, AnnotationBrushMessage, InkBrushSelectorElement, InkColorSelectorElement, InkSizeSelectorElement, SelectableIconButtonElement, ViewerBottomToolbarDropdownElement, InkTextBoxElement, InkTextAnnotationsElement} from 'chrome-extension://mhjfbmdgcfjbbpaeojofohoefgiehjai/pdf_viewer_wrapper.js';
import {AnnotationBrushType, DEFAULT_TEXTBOX_WIDTH, MIN_TEXTBOX_SIZE_PX, hexToColor, Ink2Manager, TEXT_COLORS, TextAlignment, PluginController, PluginControllerEventType, TextTypeface} from 'chrome-extension://mhjfbmdgcfjbbpaeojofohoefgiehjai/pdf_viewer_wrapper.js';
// </if>
// <if expr="enable_pdf_save_to_drive">
import {SaveToDriveBubbleAction, SaveToDriveBubbleState, SaveToDriveSaveType } from 'chrome-extension://mhjfbmdgcfjbbpaeojofohoefgiehjai/pdf_viewer_wrapper.js';
// </if>
// <if expr="enable_pdf_ink2">
import {assertDeepEquals as chaiAssertDeepEquals} from 'chrome://webui-test/chai_assert.js';

import type {TestPdfViewerPrivateProxy} from './test_pdf_viewer_private_proxy.js';
// </if>
import type {TestBookmarksElement} from './test_bookmarks.js';

import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';
// clang-format on

const SaveRequestType = chrome.pdfViewerPrivate.SaveRequestType;
type SaveRequestType = chrome.pdfViewerPrivate.SaveRequestType;

export class MockElement {
  dir: string = '';
  offsetWidth: number;
  offsetHeight: number;
  sizer: MockSizer|null;
  scrollLeft: number = 0;
  scrollTop: number = 0;
  scrollCallback: (() => void)|null = null;
  resizeCallback: (() => void)|null = null;

  constructor(width: number, height: number, sizer: MockSizer|null) {
    this.offsetWidth = width;
    this.offsetHeight = height;
    this.sizer = sizer;

    if (sizer) {
      sizer.resizeCallbackImpl = () =>
          this.scrollTo(this.scrollLeft, this.scrollTop);
    }
  }

  get clientWidth(): number {
    return this.offsetWidth;
  }

  get clientHeight(): number {
    return this.offsetHeight;
  }

  addEventListener(e: string, f: () => void) {
    if (e === 'scroll') {
      this.scrollCallback = f;
    }
  }

  setSize(width: number, height: number) {
    this.offsetWidth = width;
    this.offsetHeight = height;
    this.resizeCallback!();
  }

  scrollTo(x: number, y: number) {
    if (this.sizer) {
      x = Math.min(x, parseInt(this.sizer.style.width, 10) - this.offsetWidth);
      y = Math.min(
          y, parseInt(this.sizer.style.height, 10) - this.offsetHeight);
    }
    this.scrollLeft = Math.max(0, x);
    this.scrollTop = Math.max(0, y);
    this.scrollCallback!();
  }

  dispatchEvent(event: Event): boolean {
    if (event.type === 'scroll') {
      if (this.scrollCallback) {
        this.scrollCallback();
      }
      window.dispatchEvent(new Event('scroll'));
    }
    return true;
  }
}

export class MockSizer {
  private width_: string = '0px';
  private height_: string = '0px';

  resizeCallbackImpl: (() => void)|null = null;
  style: {
    height: string,
    width: string,
    display?: string,
  };

  constructor() {
    const sizer = this;

    this.style = {
      get height() {
        return sizer.height_;
      },

      set height(height: string) {
        sizer.height_ = height;
        if (sizer.resizeCallbackImpl) {
          sizer.resizeCallbackImpl();
        }
      },

      get width() {
        return sizer.width_;
      },

      set width(width: string) {
        sizer.width_ = width;
        if (sizer.resizeCallbackImpl) {
          sizer.resizeCallbackImpl();
        }
      },
    };
  }
}

export class MockViewportChangedCallback {
  wasCalled: boolean = false;
  callback: () => void;

  constructor() {
    this.callback = this.callback_.bind(this);
  }

  private callback_() {
    this.wasCalled = true;
  }

  reset() {
    this.wasCalled = false;
  }
}

interface PageDimensions {
  x: number;
  y: number;
  width: number;
  height: number;
}

export class MockDocumentDimensions implements DocumentDimensions {
  width: number;
  height: number;
  layoutOptions?: LayoutOptions;
  pageDimensions: PageDimensions[] = [];

  constructor(width?: number, height?: number, layoutOptions?: LayoutOptions) {
    this.width = width || 0;
    this.height = height || 0;
    this.layoutOptions = layoutOptions;
  }

  addPage(w: number, h: number) {
    let y = 0;
    if (this.pageDimensions.length !== 0) {
      y = this.pageDimensions[this.pageDimensions.length - 1]!.y +
          this.pageDimensions[this.pageDimensions.length - 1]!.height;
    }
    this.width = Math.max(this.width, w);
    this.height += h;
    this.pageDimensions.push({x: 0, y: y, width: w, height: h});
  }

  addPageForTwoUpView(x: number, y: number, w: number, h: number) {
    this.width = Math.max(this.width, 2 * w);
    this.height = Math.max(this.height, y + h);
    this.pageDimensions.push({x: x, y: y, width: w, height: h});
  }

  reset() {
    this.width = 0;
    this.height = 0;
    this.pageDimensions = [];
  }
}

interface MockMessage extends Record<string, unknown> {
  type: string;
  messageId?: string;
  token?: string;
}

export class MockPdfPluginElement extends HTMLEmbedElement {
  viewport: Viewport|null = null;
  private messages_: MockMessage[] = [];
  // <if expr="enable_pdf_ink2">
  private messageReplies_: Map<string, Object> = new Map();
  private replyToSave_: boolean = false;
  // </if>

  get messages(): MockMessage[] {
    return this.messages_;
  }

  clearMessages() {
    this.messages_.length = 0;
  }

  findMessage<T = MockMessage>(type: string): T|undefined {
    return this.messages_.find(element => element.type === type) as unknown as
        T |
        undefined;
  }

  postMessage(message: MockMessage, _transfer: Transferable[]) {
    chrome.test.assertTrue(!!message.type);
    // <if expr="enable_pdf_ink2">
    if (message.type === 'save' && this.replyToSave_) {
      this.replyToSaveMessage_(message as unknown as SaveMessage);
    } else if (message.type === 'syncScrollToRemote' && this.viewport) {
      this.viewport.ackScrollToRemote({
        x: message['x'] as number,
        y: message['y'] as number,
      });
    } else if (this.messageReplies_.has(message.type)) {
      const reply = this.messageReplies_.get(message.type);
      chrome.test.assertTrue(!!reply);
      chrome.test.assertTrue(!!message.messageId);
      this.dispatchEvent(new MessageEvent('message', {
        data: {
          messageId: message.messageId,
          type: message.type + 'Reply',
          ...reply,
        },
        origin: '*',
      }));
    }
    // </if>
    this.messages_.push(message);
  }

  // <if expr="enable_pdf_ink2">
  /**
   * Sets what the plugin's reply should be to a message posted using
   * postMessage() with `type`.
   * @param type The message type that should receive a reply.
   * @param reply The reply to the message.
   */
  setMessageReply(type: string, reply: Object) {
    this.messageReplies_.set(type, reply);
  }

  /**
   * Tells the plugin to respond to a "save" event by firing a 'saveData'
   * or 'consumeSaveToken' message.
   */
  setReplyToSave(reply: boolean) {
    this.replyToSave_ = reply;
  }

  private replyToSaveMessage_(message: SaveMessage) {
    chrome.test.assertTrue(!!message.token);
    if (message.saveRequestType === SaveRequestType.ORIGINAL) {
      this.dispatchEvent(new MessageEvent('message', {
        data: {
          type: 'consumeSaveToken',
          token: message.token,
        },
        origin: '*',
      }));
      return;
    }
    chrome.test.assertEq(SaveRequestType.ANNOTATION, message.saveRequestType);
    const testData = '%PDF1.0 Hello World';
    const buffer = new ArrayBuffer(testData.length);
    // Encode the same way chrome/browser/resources/pdf/controller.ts decodes.
    const view = new Uint8Array(buffer);
    for (let i = 0; i < testData.length; i++) {
      view[i] = testData.charCodeAt(i);
    }
    this.dispatchEvent(new MessageEvent('message', {
      data: {
        type: 'saveData',
        token: message.token,
        dataToSave: buffer,
        fileName: 'test.pdf',
        bypassSaveFileForTesting: true,
      },
      origin: '*',
    }));
  }
  // </if>
}
customElements.define(
    'mock-pdf-plugin', MockPdfPluginElement, {extends: 'embed'});

/**
 * Creates a fake element simulating the PDF plugin.
 */
export function createMockPdfPluginForTest(): MockPdfPluginElement {
  return document.createElement('embed', {is: 'mock-pdf-plugin'}) as
      MockPdfPluginElement;
}


/**
 * @return An element containing a dom-repeat of bookmarks, for
 *     testing the bookmarks outside of the toolbar.
 */
export function createBookmarksForTest(): TestBookmarksElement {
  return document.createElement('test-bookmarks');
}

export class MockMetricsPrivate {
  actionCounter: Map<UserAction, number> = new Map();
  // <if expr="enable_pdf_save_to_drive">
  enumerationCounter: Map<string, Map<number, number>> = new Map();
  metricsEnumSize = new Map<string, number>([
    ['PDF.PostMessageDataType', PostMessageDataType.COUNT],
    ['PDF.SaveToDrive.BubbleAction', SaveToDriveBubbleAction.COUNT],
    ['PDF.SaveToDrive.BubbleState', SaveToDriveBubbleState.COUNT],
    ['PDF.SaveToDrive.RetrySaveType', SaveToDriveSaveType.COUNT],
    ['PDF.SaveToDrive.SaveType', SaveToDriveSaveType.COUNT],
  ]);
  // </if> enable_pdf_save_to_drive

  recordValue(metric: chrome.metricsPrivate.MetricType, value: number) {
    chrome.test.assertEq('PDF.Actions', metric.metricName);
    chrome.test.assertEq(
        chrome.metricsPrivate.MetricTypeType.HISTOGRAM_LOG, metric.type);
    chrome.test.assertEq(1, metric.min);
    chrome.test.assertEq(UserAction.NUMBER_OF_ACTIONS, metric.max);
    chrome.test.assertEq(UserAction.NUMBER_OF_ACTIONS + 1, metric.buckets);

    const counter = this.actionCounter.get(value) || 0;
    this.actionCounter.set(value, counter + 1);
  }

  assertCount(action: UserAction, count: number) {
    chrome.test.assertEq(count, this.actionCounter.get(action) || 0);
  }

  // <if expr="enable_pdf_save_to_drive">
  recordEnumerationValue(metricName: string, value: number, enumSize: number) {
    if (this.metricsEnumSize.has(metricName)) {
      chrome.test.assertEq(this.metricsEnumSize.get(metricName), enumSize);
    } else {
      chrome.test.fail(`Unexpected metric name: ${metricName}`);
    }

    if (!this.enumerationCounter.has(metricName)) {
      this.enumerationCounter.set(metricName, new Map());
    }
    const metricMap = this.enumerationCounter.get(metricName);
    chrome.test.assertTrue(!!metricMap);
    const counter = metricMap.get(value) ?? 0;
    metricMap.set(value, counter + 1);
  }

  assertEnumerationCount(metricName: string, value: number, count: number) {
    const metricMap = this.enumerationCounter.get(metricName);
    if (metricMap === undefined) {
      chrome.test.assertEq(count, 0);
      return;
    }
    chrome.test.assertEq(count, metricMap.get(value) ?? 0);
  }
  // </if> enable_pdf_save_to_drive

  reset() {
    resetMetricsForTesting();
    this.actionCounter.clear();
    // <if expr="enable_pdf_save_to_drive">
    this.enumerationCounter.clear();
    // </if> enable_pdf_save_to_drive
  }
}

export function setupMockMetricsPrivate(): MockMetricsPrivate {
  resetMetricsForTesting();
  const mockMetricsPrivate = new MockMetricsPrivate();
  chrome.metricsPrivate.recordValue =
      mockMetricsPrivate.recordValue.bind(mockMetricsPrivate);
  // <if expr="enable_pdf_save_to_drive">
  chrome.metricsPrivate.recordEnumerationValue =
      mockMetricsPrivate.recordEnumerationValue.bind(mockMetricsPrivate);
  // </if> enable_pdf_save_to_drive
  return mockMetricsPrivate;
}

/**
 * Checks if the PDF title matches the expected title.
 * @param expectedTitle The expected title of the PDF.
 * @return True if the PDF title matches the expected title, false otherwise.
 */
export function checkPdfTitleIsExpectedTitle(expectedTitle: string): boolean {
  const viewer = document.body.querySelector<PdfViewerElement>('#viewer')!;
  return expectedTitle === viewer.pdfTitle;
}

/**
 * Create a viewport with basic default zoom values.
 * @param sizer The element which represents the size of the document in the
 *     viewport.
 * @param scrollbarWidth The width of scrollbars on the page
 * @param defaultZoom The default zoom level.
 * @return The viewport object with zoom values set.
 */
export function getZoomableViewport(
    scrollParent: MockElement, sizer: MockSizer, scrollbarWidth: number,
    defaultZoom: number): Viewport {
  document.body.innerHTML = '';
  const dummyContent = document.createElement('div');
  document.body.appendChild(dummyContent);

  const viewport = new Viewport(
      scrollParent as unknown as HTMLElement, sizer as unknown as HTMLElement,
      dummyContent, scrollbarWidth, defaultZoom);
  viewport.setZoomFactorRange([0.25, 0.4, 0.5, 1, 2]);

  const dummyPlugin = document.createElement('embed');
  dummyPlugin.id = 'plugin';
  viewport.setContent(dummyPlugin);
  return viewport;
}

/**
 * Async spin until predicate() returns true.
 */
export function waitFor(predicate: () => boolean): Promise<void> {
  if (predicate()) {
    return Promise.resolve();
  }
  return new Promise(resolve => setTimeout(() => {
                       resolve(waitFor(predicate));
                     }, 0));
}

export function createWheelEvent(
    deltaY: number, position: {clientX: number, clientY: number},
    ctrlKey: boolean): WheelEvent {
  return new WheelEvent('wheel', {
    deltaY,
    clientX: position.clientX,
    clientY: position.clientY,
    ctrlKey,
    bubbles: true,
    composed: true,
    // Necessary for preventDefault() to work.
    cancelable: true,
  });
}

/**
 * Helper to always get a non-null child element of `parent`. The element must
 * exist.
 * @param parent The parent to get the child element from.
 * @param query  The query to get the child element.
 * @returns A non-null element that matches `query`.
 */
export function getRequiredElement<K extends keyof HTMLElementTagNameMap>(
    parent: HTMLElement, query: K): HTMLElementTagNameMap[K];
export function getRequiredElement<E extends HTMLElement = HTMLElement>(
    parent: HTMLElement, query: string): E;
export function getRequiredElement(parent: HTMLElement, query: string) {
  const element = parent.shadowRoot!.querySelector(query);
  chrome.test.assertTrue(!!element);
  return element;
}

/**
 * Open the toolbar menu. Does nothing if the menu is already open.
 * @param toolbar The toolbar containing the menu to open.
 */
export async function openToolbarMenu(toolbar: ViewerToolbarElement) {
  const menu = toolbar.$.menu;
  if (menu.open) {
    return;
  }

  getRequiredElement(toolbar, '#more').click();
  await microtasksFinished();
  chrome.test.assertTrue(menu.open);
}

/**
 * Check that the checkbox menu `button` in `toolbar` matches the `checked`
 * state.
 */
export function assertCheckboxMenuButton(
    toolbar: ViewerToolbarElement, button: HTMLElement, checked: boolean) {
  chrome.test.assertTrue(toolbar.$.menu.open);

  // Check that the check mark visibility matches `checked`.
  chrome.test.assertEq(String(checked), button.getAttribute('aria-checked'));
  chrome.test.assertEq(
      checked, isVisible(button.querySelector('.check-container cr-icon')));
}

export async function ensureFullscreen(): Promise<void> {
  const viewer = document.body.querySelector('pdf-viewer');
  chrome.test.assertTrue(!!viewer);

  if (document.fullscreenElement !== null) {
    return;
  }

  const toolbar = viewer.shadowRoot.querySelector('viewer-toolbar');
  chrome.test.assertTrue(!!toolbar);
  toolbar.dispatchEvent(new CustomEvent('present-click'));
  await eventToPromise('fullscreenchange', viewer.$.scroller);
}

// Subsequent calls to requestFullScreen() fail with an "API can only be
// initiated by a user gesture" error, so we need to run with user
// gesture.
export function enterFullscreenWithUserGesture(): Promise<void> {
  return new Promise(res => {
    chrome.test.runWithUserGesture(() => {
      ensureFullscreen().then(res);
    });
  });
}

/**
 * @returns The most visible page.
 */
export function getCurrentPage(): number {
  const viewer = document.body.querySelector('pdf-viewer');
  chrome.test.assertTrue(!!viewer);
  return viewer.viewport.getMostVisiblePage();
}

// <if expr="enable_pdf_ink2">
/**
 * Convenience function to start stroking, and then modify some Ink stroke
 * before finishing.
 */
export function startFinishModifiedInkStroke(controller: PluginController) {
  startInkStroke(controller);
  finishInkStroke(controller, true);
}

/**
 * Helper to simulate the PDF content sending a message to the PDF extension
 * to indicate that a new ink stroke has been started.
 */
export function startInkStroke(controller: PluginController) {
  const eventTarget = controller.getEventTarget();
  const message = {type: 'startInkStroke'};

  eventTarget.dispatchEvent(new CustomEvent(
      PluginControllerEventType.PLUGIN_MESSAGE, {detail: message}));
}

/**
 * Helper to simulate the PDF content sending a message to the PDF extension
 * to indicate that Ink stroking has occurred.
 */
export function finishInkStroke(
    controller: PluginController, modified: boolean) {
  const eventTarget = controller.getEventTarget();
  const message = {type: 'finishInkStroke', modified};

  eventTarget.dispatchEvent(new CustomEvent(
      PluginControllerEventType.PLUGIN_MESSAGE, {detail: message}));
}

export function setupTestMockPluginForInk(): MockPdfPluginElement {
  const controller = PluginController.getInstance();
  const mockPlugin = createMockPdfPluginForTest();
  controller.setPluginForTesting(mockPlugin);
  mockPlugin.setMessageReply('getAnnotationBrush', {
    data: {
      type: AnnotationBrushType.PEN,
      size: 3,
      color: {r: 0, g: 0, b: 0},
    },
  });
  mockPlugin.setMessageReply('getAllTextAnnotations', {
    annotations: [],
  });
  mockPlugin.setMessageReply('getSuggestedFileName', {
    fileName: 'test.pdf',
    bypassSaveFileForTesting: true,
  });
  return mockPlugin;
}

// Sets up zoomable viewport and a dummy plugin for Ink. This combines the
// functionality of getZoomableViewport() and setupTestMockPluginForInk(), which
// are mutually exclusive since they both attempt to call setContent() on the
// viewport. Returns a reference to the new viewport and mock plugin.
export function setUpInkTestContext(scrollbarWidth: number = 5): {
  viewport: Viewport,
  mockPlugin: MockPdfPluginElement,
  mockWindow: MockElement,
} {
  // Clear the DOM and create dummy content.
  document.body.innerHTML = '';
  const dummyContent = document.createElement('div');
  document.body.appendChild(dummyContent);

  // Create the viewport.
  const mockWindow = new MockElement(500, 500, null);
  const mockSizer = new MockSizer();
  const viewport = new Viewport(
      mockWindow as unknown as HTMLElement, mockSizer as unknown as HTMLElement,
      dummyContent, scrollbarWidth, /*defaultZoom=*/ 1);
  viewport.setZoomFactorRange([0.25, 0.4, 0.5, 1, 2]);
  const documentDimensions = new MockDocumentDimensions(0, 0);
  documentDimensions.addPage(400, 500);
  viewport.setDocumentDimensions(documentDimensions);

  // Create mock plugin.
  const mockPlugin = createMockPdfPluginForTest();
  mockPlugin.viewport = viewport;
  mockPlugin.id = 'plugin';
  mockPlugin.setMessageReply('getAnnotationBrush', {
    data: {
      type: AnnotationBrushType.PEN,
      size: 3,
      color: {r: 0, g: 0, b: 0},
    },
  });
  mockPlugin.setMessageReply('getAllTextAnnotations', {
    annotations: [],
  });

  // Initialize controller. This also calls setContent() on the viewport.
  const controller = PluginController.getInstance();
  controller.init(mockPlugin, viewport, () => false);

  // Initialize the ink manager and update its viewport parameters with the
  // new dummy viewport.
  const manager = Ink2Manager.getInstance();
  manager.setViewport(viewport);

  return {viewport, mockPlugin, mockWindow};
}

/**
 * Sets the reply to any getAnnotationBrush messages to `mockPlugin`.
 * @param mockPlugin The mock plugin receiving and replying to messages.
 * @param type The brush type in the reply message.
 * @param size The brush size in the reply message.
 * @param color The brush color in the reply message.
 */
export function setGetAnnotationBrushReply(
    mockPlugin: MockPdfPluginElement, type: AnnotationBrushType, size?: number,
    color?: {r: number, g: number, b: number}) {
  mockPlugin.setMessageReply('getAnnotationBrush', {data: {type, size, color}});
}

/**
 * Tests that the current annotation brush matches `expectedBrush`. Clears all
 * messages from `mockPlugin` after, otherwise subsequent calls would continue
 * to find and use the same message.
 * @param mockPlugin The mock plugin receiving messages.
 * @param expectedBrush The expected brush that the current annotation brush
 * should match.
 */
export function assertAnnotationBrush(
    mockPlugin: MockPdfPluginElement, expectedBrush: AnnotationBrush) {
  const setAnnotationBrushMessage =
      mockPlugin.findMessage<AnnotationBrushMessage>('setAnnotationBrush');
  chrome.test.assertTrue(setAnnotationBrushMessage !== undefined);
  const message = setAnnotationBrushMessage;
  chrome.test.assertEq('setAnnotationBrush', message.type);
  chrome.test.assertEq(expectedBrush.type, message.data.type);
  const hasColor = expectedBrush.color !== undefined;
  chrome.test.assertEq(hasColor, message.data.color !== undefined);
  if (hasColor) {
    const color = message.data.color!;
    chrome.test.assertEq(expectedBrush.color!.r, color.r);
    chrome.test.assertEq(expectedBrush.color!.g, color.g);
    chrome.test.assertEq(expectedBrush.color!.b, color.b);
  }
  chrome.test.assertEq(expectedBrush.size, message.data.size);

  mockPlugin.clearMessages();
}

/**
 * @param parentElement The parent element containing the
 *     InkBrushSelectorElement.
 * @returns The non-null brush type selector.
 */
export function getBrushSelector(parentElement: HTMLElement):
    InkBrushSelectorElement {
  return getRequiredElement(parentElement, 'ink-brush-selector');
}

export function getBrush(
    selector: InkBrushSelectorElement,
    type: AnnotationBrushType): SelectableIconButtonElement {
  const brush = selector.shadowRoot.querySelector<SelectableIconButtonElement>(
      `#${type}`);
  chrome.test.assertTrue(!!brush);
  return brush;
}


/**
 * Helper to get a non-empty list of brush size buttons.
 * @param selector The ink size selector element.
 * @returns A list of exactly 5 size buttons.
 */
export function getSizeButtons(selector: InkSizeSelectorElement):
    NodeListOf<SelectableIconButtonElement> {
  const sizeButtons =
      selector.shadowRoot.querySelectorAll('selectable-icon-button');
  chrome.test.assertEq(5, sizeButtons.length);
  return sizeButtons;
}

/**
 * Tests that the ink size options have correct values for the selected
 * attribute. The size button with index `buttonIndex` should be selected.
 * @sizeButtons A list of ink size buttons.
 * @param buttonIndex The expected selected size button.
 */
export function assertSelectedSize(
    sizeButtons: NodeListOf<SelectableIconButtonElement>, buttonIndex: number) {
  for (let i = 0; i < sizeButtons.length; ++i) {
    const buttonSelected = sizeButtons[i]!.checked;
    chrome.test.assertEq(i === buttonIndex, buttonSelected);
  }
}

/**
 * Helper to get a non-empty list of brush color buttons.
 * @param selector The ink color selector element.
 * @returns A list of color buttons.
 */
export function getColorButtons(selector: InkColorSelectorElement):
    NodeListOf<HTMLElement> {
  const colorButtons = selector.shadowRoot.querySelectorAll('input');
  chrome.test.assertTrue(colorButtons.length > 0);
  return colorButtons;
}

/**
 * Tests that the color options have corrected values for the selected
 * attribute. The color button with index `buttonIndex` should be selected.
 * @param colorButtons A list of ink color buttons.
 * @param buttonIndex The expected selected color button.
 */
export function assertSelectedColor(
    colorButtons: NodeListOf<HTMLElement>, buttonIndex: number) {
  for (let i = 0; i < colorButtons.length; ++i) {
    chrome.test.assertEq(
        i === buttonIndex, colorButtons[i]!.hasAttribute('checked'));
  }
}

/**
 * Tests that `element` have the correct tooltip and aria labels.
 * @param element The element that has labels.
 * @param label The expected tooltip and aria label.
 */
export function assertLabels(element: HTMLElement, label: string) {
  chrome.test.assertEq(label, element.ariaLabel);
  chrome.test.assertEq(label, element.title);
}

export async function clickDropdownButton(
    dropdown: ViewerBottomToolbarDropdownElement) {
  const dropdownButton = getRequiredElement(dropdown, 'cr-button');
  dropdownButton.click();
  await microtasksFinished();
}

export function assertDeepEquals(
    value1: object|unknown[]|undefined|null,
    value2: object|unknown[]|undefined|null) {
  chrome.test.assertTrue(chrome.test.checkDeepEq(value1, value2));
}

// Simulates initializing a textbox. To make this usable from tests that do
// not use a mock viewport, directly dispatch the event from the
// Ink2Manager. Otherwise, the real viewport and page layout can vary, and
// a textbox may not actually be created if a click event is simulated in a part
// of the viewport that doesn't contain a page.
export function createTextBox() {
  const annotation = getTestAnnotation(0);
  annotation.text = '';
  annotation.textAttributes.color = hexToColor(TEXT_COLORS[0]!.color);
  annotation.textBoxRect = {
    height: MIN_TEXTBOX_SIZE_PX,
    locationX: 50,
    locationY: 50,
    width: DEFAULT_TEXTBOX_WIDTH,
  };
  Ink2Manager.getInstance().dispatchEvent(
      new CustomEvent('initialize-text-box', {
        detail: {
          annotation,
          pageDimensions: {x: 10, y: 3, width: 390, height: 490},
        },
      }));
}

export function getTextBox(viewer: PdfViewerElement): InkTextBoxElement|null {
  const annotations =
      viewer.shadowRoot.querySelector<InkTextAnnotationsElement>(
          'ink-text-annotations');
  return annotations ? annotations.$.textBox : null;
}

export function getTestAnnotation(id: number): TextAnnotation {
  return {
    id: id,
    mojoTextInfo: new ArrayBuffer(0),
    pageIndex: 0,
    pdfZoom: 1.0,
    text: 'Hello World',
    textAttributes: {
      typeface: TextTypeface.SANS_SERIF,
      size: 12,
      color: {r: 0, g: 100, b: 0},
      alignment: TextAlignment.LEFT,
      styles: {
        bold: false,
        italic: false,
        strikethrough: false,
        underline: false,
      },
    },
    textBoxRect: {
      height: 35,
      locationX: 60,
      locationY: 25,
      width: 50,
    },
    textOrientation: 0,
    viewportOrientation: 0,
  };
}

export function assertCujEvents(
    privateProxy: TestPdfViewerPrivateProxy,
    expected: chrome.pdfViewerPrivate.EditPdfCujEvent[]) {
  chaiAssertDeepEquals(expected, privateProxy.getArgs('reportEditPdfCujEvent'));
  privateProxy.resetResolver('reportEditPdfCujEvent');
}
// </if>

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {String16} from 'chrome://resources/mojo/mojo/public/mojom/base/string16.mojom-webui.js';
import type {DragEventSource} from 'chrome://resources/mojo/ui/base/dragdrop/mojom/drag_drop_types.mojom-webui.js';
import type {MenuSourceType} from 'chrome://resources/mojo/ui/base/mojom/menu_source_type.mojom-webui.js';
import type {PointF, RectF} from 'chrome://resources/mojo/ui/gfx/geometry/mojom/geometry.mojom-webui.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';
import {InitialStateReader, INVALID_FOCUS_REQUEST_HANDLE, INVALID_SHOW_SPLIT_TABS_ACTION_MENU_HANDLE, INVALID_TOOLBAR_STATE_LISTENER_HANDLE} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';
import type {AdjustOmniboxTextForCopyResult, BrowserProxy, ContentSettingImageType, ContextMenuType, EventDispositionFlag, ExtensionActionId, ExtensionHoverCardUpdateType, FocusRequestHandle, FocusRequestListener, InitialState, LhsChipIdentifier, OmniboxAction, PageActionId, PageActionTrigger, PinnedToolbarAction, ShowSplitTabsActionMenuHandle, ShowSplitTabsActionMenuListener, ToolbarFlatStateSchema, ToolbarStateListener, ToolbarStateListenerHandle, ToolbarUIServiceInterface} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

// The values that WebUIToolbarUI sets in the initial state of each frame from
// the user profile, so that the Glic and avatar buttons can be shown by
// default.
const DEFAULT_INITIAL_STATE: Partial<ToolbarFlatStateSchema> = {
  isProfileEligibleForGlic: true,
  canShowAvatarForProfile: true,
};

export class TestToolbarUiHandler extends TestBrowserProxy implements
    ToolbarUIServiceInterface {
  constructor() {
    super([
      'adjustOmniboxTextForCopy',
      'executeExtensionAction',
      'focusOut',
      'getInitialState',
      'invokePinnedToolbarAction',
      'moveExtensionAction',
      'moveExtensionActionBy',
      'movePinnedToolbarAction',
      'movePinnedToolbarActionBy',
      'onAppMenuFocusChanged',
      'onContentSettingImageAnimationEnded',
      'onContentSettingImagePointerDown',
      'onGlicActorTaskIconClicked',
      'onGlicButtonClicked',
      'onHomeButtonDropFile',
      'onHomeButtonDropText',
      'onHomeButtonDropUrl',
      'onLhsChipClicked',
      'onLhsChipCollapseAnimationEnded',
      'onLhsChipDrag',
      'onLhsChipExpandAnimationEnded',
      'onLhsChipFocusChanged',
      'onLhsChipMousePressed',
      'onLhsChipPointerEntered',
      'onLhsChipPointerExited',
      'onLocationBarFocusWithinChanged',
      'onMediaButtonClicked',
      'onOmniboxAction',
      'onPageActionChipShowingChanged',
      'onPageActionClick',
      'onPageInitialized',
      'onPerformanceInterventionButtonClicked',
      'onToolbarDropFile',
      'onToolbarDropText',
      'onToolbarDropUrl',
      'setAvatarButtonFocused',
      'setAvatarButtonHovered',
      'setAvatarButtonIphPromoShowing',
      'showAvatarMenu',
      'showContentSettingsBubble',
      'showContextMenu',
      'showExtensionContextMenu',
      'showOverflowMenu',
      'updateExtensionHoverCard',
    ]);
  }

  getInitialState(): Promise<InitialState> {
    this.methodCalled('getInitialState');
    return new Promise<never>(() => {});
  }

  focusOut(reverse: boolean) {
    this.methodCalled('focusOut', [reverse]);
  }

  showContextMenu(
      menuType: ContextMenuType, boundsInCssPixels: RectF,
      source: MenuSourceType, showMenuToken: number|null = null) {
    this.methodCalled(
        'showContextMenu',
        [menuType, boundsInCssPixels, source, showMenuToken]);
  }

  showOverflowMenu() {
    this.methodCalled('showOverflowMenu');
    return Promise.resolve({result: {}});
  }

  onOmniboxAction(action: OmniboxAction) {
    this.methodCalled('onOmniboxAction', action);
    return Promise.resolve({result: {}});
  }

  onPageInitialized() {
    this.methodCalled('onPageInitialized');
  }

  onContentSettingImagePointerDown(type: ContentSettingImageType) {
    this.methodCalled('onContentSettingImagePointerDown', type);
  }

  showContentSettingsBubble(
      type: ContentSettingImageType, isPointerInteraction: boolean) {
    this.methodCalled(
        'showContentSettingsBubble', [type, isPointerInteraction]);
    return Promise.resolve({result: {}});
  }

  onPageActionClick(actionId: PageActionId, trigger: PageActionTrigger) {
    this.methodCalled('onPageActionClick', [actionId, trigger]);
    return Promise.resolve({result: {}});
  }

  onPageActionChipShowingChanged(actionId: PageActionId, isShowing: boolean) {
    this.methodCalled('onPageActionChipShowingChanged', [actionId, isShowing]);
    return Promise.resolve({result: {}});
  }

  invokePinnedToolbarAction(actionId: PinnedToolbarAction) {
    this.methodCalled('invokePinnedToolbarAction', actionId);
  }

  movePinnedToolbarAction(actionId: PinnedToolbarAction, targetIndex: number) {
    this.methodCalled('movePinnedToolbarAction', [actionId, targetIndex]);
  }

  movePinnedToolbarActionBy(actionId: PinnedToolbarAction, delta: number) {
    this.methodCalled('movePinnedToolbarActionBy', [actionId, delta]);
  }

  moveExtensionAction(extensionId: string, targetIndex: number) {
    this.methodCalled('moveExtensionAction', [extensionId, targetIndex]);
  }

  moveExtensionActionBy(extensionId: string, delta: number) {
    this.methodCalled('moveExtensionActionBy', [extensionId, delta]);
  }

  onLhsChipMousePressed(identifier: LhsChipIdentifier, isMiddleClick: boolean) {
    this.methodCalled('onLhsChipMousePressed', {identifier, isMiddleClick});
  }

  onLhsChipClicked(
      identifier: LhsChipIdentifier, isMouseInteraction: boolean,
      stateToken: number = 0) {
    this.methodCalled(
        'onLhsChipClicked', {identifier, isMouseInteraction, stateToken});
  }

  onLhsChipPointerEntered(identifier: LhsChipIdentifier) {
    this.methodCalled('onLhsChipPointerEntered', identifier);
  }

  onLhsChipPointerExited(identifier: LhsChipIdentifier) {
    this.methodCalled('onLhsChipPointerExited', identifier);
  }

  onLhsChipFocusChanged(identifier: LhsChipIdentifier, focused: boolean) {
    this.methodCalled('onLhsChipFocusChanged', {identifier, focused});
  }

  onLhsChipExpandAnimationEnded(identifier: LhsChipIdentifier) {
    this.methodCalled('onLhsChipExpandAnimationEnded', identifier);
  }

  onLhsChipCollapseAnimationEnded(identifier: LhsChipIdentifier) {
    this.methodCalled('onLhsChipCollapseAnimationEnded', identifier);
  }

  onLhsChipDrag(identifier: LhsChipIdentifier, source: DragEventSource) {
    this.methodCalled('onLhsChipDrag', [identifier, source]);
  }

  onHomeButtonDropUrl() {
    this.methodCalled('onHomeButtonDropUrl');
  }

  onHomeButtonDropFile(dropPosition: PointF) {
    this.methodCalled('onHomeButtonDropFile', dropPosition);
  }

  onHomeButtonDropText(text: string) {
    this.methodCalled('onHomeButtonDropText', text);
  }

  onToolbarDropFile(dropPosition: PointF) {
    this.methodCalled('onToolbarDropFile', dropPosition);
  }

  onToolbarDropText(text: string) {
    this.methodCalled('onToolbarDropText', text);
  }

  onToolbarDropUrl() {
    this.methodCalled('onToolbarDropUrl');
  }

  showAvatarMenu() {
    this.methodCalled('showAvatarMenu');
    return Promise.resolve({result: {}});
  }

  setAvatarButtonHovered(hovered: boolean) {
    this.methodCalled('setAvatarButtonHovered', hovered);
    return Promise.resolve({result: {}});
  }

  setAvatarButtonFocused(focused: boolean) {
    this.methodCalled('setAvatarButtonFocused', focused);
    return Promise.resolve({result: {}});
  }

  setAvatarButtonIphPromoShowing(showing: boolean) {
    this.methodCalled('setAvatarButtonIphPromoShowing', showing);
    return Promise.resolve({result: {}});
  }

  onAppMenuFocusChanged(focused: boolean) {
    this.methodCalled('onAppMenuFocusChanged', focused);
  }

  executeExtensionAction(id: ExtensionActionId) {
    this.methodCalled('executeExtensionAction', [id]);
  }

  showExtensionContextMenu(id: ExtensionActionId, source: MenuSourceType) {
    this.methodCalled('showExtensionContextMenu', [id, source]);
  }

  updateExtensionHoverCard(
      extensionId: string|null, updateType: ExtensionHoverCardUpdateType) {
    this.methodCalled('updateExtensionHoverCard', [extensionId, updateType]);
  }

  onPerformanceInterventionButtonClicked() {
    this.methodCalled('onPerformanceInterventionButtonClicked');
  }

  onMediaButtonClicked() {
    this.methodCalled('onMediaButtonClicked');
  }

  onGlicButtonClicked() {
    this.methodCalled('onGlicButtonClicked');
  }

  onGlicActorTaskIconClicked() {
    this.methodCalled('onGlicActorTaskIconClicked');
  }

  onLocationBarFocusWithinChanged(focusInside: boolean) {
    this.methodCalled('onLocationBarFocusWithinChanged', focusInside);
  }

  adjustOmniboxTextForCopy(text: String16, selectionStart: number):
      Promise<AdjustOmniboxTextForCopyResult> {
    this.methodCalled('adjustOmniboxTextForCopy', [text, selectionStart]);
    return Promise.resolve({
      adjustedText: text,
      adjustedUrl: null,
      pageTitle: null,
    });
  }
}

type BrowserControlsServiceInterface = BrowserProxy['browserControlsHandler'];

export class TestBrowserControlsHandler extends TestBrowserProxy implements
    BrowserControlsServiceInterface {
  constructor() {
    super([
      'back',
      'backButtonHovered',
      'forward',
      'navigateHome',
      'reloadFromClick',
      'splitActiveTab',
      'stopLoad',
    ]);
  }

  stopLoad() {
    this.methodCalled('stopLoad');
    return Promise.resolve({});
  }

  reloadFromClick(
      ...args: Parameters<BrowserControlsServiceInterface['reloadFromClick']>) {
    this.methodCalled('reloadFromClick', args);
    return Promise.resolve({});
  }

  splitActiveTab() {
    this.methodCalled('splitActiveTab');
    return Promise.resolve({});
  }

  back(flags: EventDispositionFlag[]) {
    this.methodCalled('back', flags);
    return Promise.resolve({});
  }

  forward(flags: EventDispositionFlag[]) {
    this.methodCalled('forward', flags);
    return Promise.resolve({});
  }

  backButtonHovered() {
    this.methodCalled('backButtonHovered');
    return Promise.resolve({});
  }

  navigateHome(clickFlags: EventDispositionFlag[]) {
    this.methodCalled('navigateHome', clickFlags);
    return Promise.resolve({});
  }
}

export class TestToolbarBrowserProxy extends TestBrowserProxy implements
    BrowserProxy {
  toolbarUIHandler: TestToolbarUiHandler;
  browserControlsHandler: TestBrowserControlsHandler;
  private initialState_: InitialStateReader =
      new InitialStateReader({...DEFAULT_INITIAL_STATE});

  constructor() {
    super([
      'addFocusRequestListener',
      'addToolbarStateListener',
      'addShowSplitTabsActionMenuListener',
      'getInitialState',
      'recordInHistogram',
      'removeFocusRequestListener',
      'removeToolbarStateListener',
      'removeShowSplitTabsActionMenuListener',
    ]);
    this.toolbarUIHandler = new TestToolbarUiHandler();
    this.browserControlsHandler = new TestBrowserControlsHandler();
  }

  getInitialState(): InitialStateReader {
    this.methodCalled('getInitialState');
    return this.initialState_;
  }

  setInitialState(state: Partial<ToolbarFlatStateSchema>) {
    this.initialState_ = InitialStateReader.fromJson(
        JSON.stringify({...DEFAULT_INITIAL_STATE, ...state}));
  }

  recordInHistogram(histogramName: string, value: number, maxValue: number) {
    this.methodCalled('recordInHistogram', [histogramName, value, maxValue]);
  }

  addToolbarStateListener(_listener: ToolbarStateListener):
      ToolbarStateListenerHandle {
    return INVALID_TOOLBAR_STATE_LISTENER_HANDLE;
  }

  removeToolbarStateListener(_handle: ToolbarStateListenerHandle) {}

  addFocusRequestListener(_listener: FocusRequestListener): FocusRequestHandle {
    return INVALID_FOCUS_REQUEST_HANDLE;
  }

  removeFocusRequestListener(_handle: FocusRequestHandle) {}

  addShowSplitTabsActionMenuListener(
      _listener: ShowSplitTabsActionMenuListener):
      ShowSplitTabsActionMenuHandle {
    return INVALID_SHOW_SPLIT_TABS_ACTION_MENU_HANDLE;
  }

  removeShowSplitTabsActionMenuListener(
      _handle: ShowSplitTabsActionMenuHandle) {}

  flushBrowserControlsHandlerForTesting(): Promise<void> {
    return Promise.resolve();
  }

  flushToolbarUiHandlerForTesting(): Promise<void> {
    return Promise.resolve();
  }

  onChipClicked(
      id: LhsChipIdentifier, isPointer: boolean, stateToken: number = 0) {
    this.toolbarUIHandler.onLhsChipClicked(id, isPointer, stateToken);
  }

  onChipPointerEntered(id: LhsChipIdentifier) {
    this.toolbarUIHandler.onLhsChipPointerEntered(id);
  }

  onChipPointerExited(id: LhsChipIdentifier) {
    this.toolbarUIHandler.onLhsChipPointerExited(id);
  }

  onChipMousePressed(id: LhsChipIdentifier, isMiddleClick: boolean = false) {
    this.toolbarUIHandler.onLhsChipMousePressed(id, isMiddleClick);
  }

  onChipExpandAnimationEnded(id: LhsChipIdentifier) {
    this.toolbarUIHandler.onLhsChipExpandAnimationEnded(id);
  }

  onChipCollapseAnimationEnded(id: LhsChipIdentifier) {
    this.toolbarUIHandler.onLhsChipCollapseAnimationEnded(id);
  }

  onChipFocusChanged(id: LhsChipIdentifier, focused: boolean) {
    this.toolbarUIHandler.onLhsChipFocusChanged(id, focused);
  }

  showContextMenu(
      menuType: ContextMenuType, boundsInCssPixels: RectF,
      source: MenuSourceType, showMenuToken: number|null = null) {
    this.toolbarUIHandler.showContextMenu(
        menuType, boundsInCssPixels, source, showMenuToken);
  }
}

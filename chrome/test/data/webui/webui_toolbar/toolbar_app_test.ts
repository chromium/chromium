// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import type {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import {browserProxyFactory} from 'chrome://resources/cr_components/help_bubble/help_bubble.mojom-webui.js';
import type {HelpBubbleHandlerInterface} from 'chrome://resources/cr_components/help_bubble/help_bubble.mojom-webui.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import type {TrackedElement, TrackedElementVisibilityChangedEvent} from 'chrome://resources/js/tracked_element/tracked_element_manager.js';
import {getDeepActiveElement} from 'chrome://resources/js/util.js';
import {TrackedElementManagerCallbackRouter} from 'chrome://resources/mojo/ui/webui/resources/js/tracked_element/tracked_element.mojom-webui.js';
import type {TrackedElementHandlerInterface, TrackedElementIdentifier} from 'chrome://resources/mojo/ui/webui/resources/js/tracked_element/tracked_element.mojom-webui.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';
import {AppMenuIconType, AppMenuSeverity, AvatarToolbarButtonState, BrowserProxyImpl, COLOR_PROVIDER_CHANGED, ColorChangeUpdater, ContentSettingImageType, createDefaultLocationBarState, FocusRequestTarget, LocationBarElement, PageActionAnimationStyle, PageActionId, TRACKED_ELEMENT_VISIBILITY_CHANGED_EVENT, TrackedElementManager, TrackedElementProxyImpl} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';
import type {FocusRequestListener, GlicActorTaskIconElement, GlicButtonElement, ToolbarAppElement, ToolbarStateListener} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {TestToolbarBrowserProxy as BaseTestToolbarBrowserProxy} from './test_toolbar_browser_proxy.js';

class TestToolbarBrowserProxy extends BaseTestToolbarBrowserProxy {
  private listener_: ToolbarStateListener|null = null;
  private focusListeners_: Map<number, FocusRequestListener> = new Map();
  private nextFocusListenerHandle_ = 1;

  override addToolbarStateListener(listener: ToolbarStateListener) {
    this.methodCalled('addToolbarStateListener', listener);
    this.listener_ = listener;
    return 1;
  }

  override addFocusRequestListener(listener: FocusRequestListener) {
    this.methodCalled('addFocusRequestListener', listener);
    const handle = this.nextFocusListenerHandle_++;
    this.focusListeners_.set(handle, listener);
    return handle;
  }

  override removeToolbarStateListener(handle: number) {
    this.methodCalled('removeToolbarStateListener', handle);
    this.listener_ = null;
  }

  override removeFocusRequestListener(handle: number) {
    this.methodCalled('removeFocusRequestListener', handle);
    assertTrue(this.focusListeners_.has(handle));
    this.focusListeners_.delete(handle);
  }

  fireToolbarStateListener(iconUpdates: any[], state: any) {
    if (this.listener_) {
      this.listener_(iconUpdates, state);
    }
  }

  fireFocusRequestListeners(target: FocusRequestTarget) {
    for (const listener of this.focusListeners_.values()) {
      listener(target);
    }
  }
}

class TestHelpBubbleHandler extends TestBrowserProxy implements
    HelpBubbleHandlerInterface {
  constructor() {
    super([
      'bindTrackedElementHandler',
      'helpBubbleButtonPressed',
      'helpBubbleClosed',
    ]);
  }

  bindTrackedElementHandler(_handler: any) {
    this.methodCalled('bindTrackedElementHandler');
  }

  helpBubbleButtonPressed(id: TrackedElementIdentifier, button: number) {
    this.methodCalled('helpBubbleButtonPressed', id, button);
  }

  helpBubbleClosed(id: TrackedElementIdentifier, reason: any) {
    this.methodCalled('helpBubbleClosed', id, reason);
  }
}

function createMockToolbarState() {
  return {
    reloadControlState: {
      doubleClickInterval: {microseconds: 500000n},
      canShowMenu: false,
      isNavigationLoading: false,
      isContextMenuVisible: false,
      stateToken: 0,
    },
    splitTabsControlState: {
      isCurrentTabSplit: false,
      location: 0,
      isPinned: false,
      isContextMenuVisible: false,
      isActionMenuVisible: false,
      shouldBeShown: false,
      menuOpenToken: 0,
    },
    backForwardControlState: {
      backButtonState:
          {enabled: false, shouldBeShown: true, isContextMenuVisible: false},
      forwardButtonState:
          {enabled: false, shouldBeShown: true, isContextMenuVisible: false},
      windowIsMaximizedOrFullscreen: false,
    },
    homeControlState: {
      shouldBeShown: false,
      isContextMenuVisible: false,
    },
    batterySaverControlState: {
      shouldBeShown: false,
      preventOverflow: false,
    },
    performanceInterventionControlState: {
      shouldBeShown: false,
    },
    mediaControlState: {
      enabled: true,
      shouldBeShown: false,
      isContextMenuVisible: false,
      preventOverflow: false,
    },
    locationBarState: createDefaultLocationBarState(),
    avatarControlState: {
      state: AvatarToolbarButtonState.kNormal,
      icon: {handleId: 0n},
      hoveredIcon: {handleId: 0n},
      text: '',
      tooltip: '',
      accessibilityName: '',
      accessibilityDescription: '',
      enabled: true,
      hasLinearGradientRing: false,
    },
    appMenuControlState: {
      iconType: AppMenuIconType.kNone,
      severity: AppMenuSeverity.kNone,
      labelText: null as string | null,
      accessibilityText: '',
      tooltip: '',
      isContextMenuVisible: false,
      windowIsMaximizedOrFullscreen: false,
    },
    glicButtonState: {
      open: false,
      shouldShow: false,
      isContextMenuVisible: false,
      shouldMatchToolbarStyle: false,
      useCustomThemeFallback: false,
      nudgeLabel: null as string | null,
      isSplit: false,
      isCollapsed: false,
    },
    glicActorTaskIconState: {
      shouldShow: false,
      nudgeLabel: null as string | null,
      tooltip: '',
      isPressed: false,
      icon: {handleId: 0n},
    },
    overflowButtonControlState: {
      isContextMenuVisible: false,
    },
    layoutConstantsVersion: 0,
    pinnedToolbarActionsState: [],
    extensionsState: [],
    controlsAppearInactive: false,
    keyboardNavigable: false,
  };
}

suite('ToolbarAppTest', () => {
  const defaultEnableGlicButton =
      loadTimeData.valueExists('enableGlicButton') &&
      loadTimeData.getBoolean('enableGlicButton');
  let app: ToolbarAppElement;
  let browserProxy: TestToolbarBrowserProxy;

  let startTrackingCalls: Array<[HTMLElement, string]> = [];
  let stopTrackingCalls: HTMLElement[] = [];
  let activeTracked = new Map<HTMLElement, string>();
  let highlightCallbacks = new Map<string, (highlighted: boolean) => void>();

  const mockManager = {
    startTracking:
        (element: HTMLElement, nativeId: string,
         options?: {onHighlightChanged?: (highlighted: boolean) => void}) => {
          startTrackingCalls.push([element, nativeId]);
          activeTracked.set(element, nativeId);
          if (options?.onHighlightChanged) {
            highlightCallbacks.set(nativeId, options.onHighlightChanged);
          }
        },
    stopTracking: (element: HTMLElement) => {
      stopTrackingCalls.push(element);
      activeTracked.delete(element);
    },
    notifyElementActivated: (_element: HTMLElement) => {},
  };
  let realTrackedElementManager: TrackedElementManager|null = null;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    delete window.__webuiToolbarBoundProfile;

    startTrackingCalls = [];
    stopTrackingCalls = [];
    activeTracked = new Map();
    highlightCallbacks = new Map();
    TrackedElementManager.setInstance(mockManager as any);

    const handler = new TestHelpBubbleHandler();
    const {instance} = browserProxyFactory.createForTest(handler);
    browserProxyFactory.setInstance(instance);

    browserProxy = new TestToolbarBrowserProxy();
    BrowserProxyImpl.setInstance(browserProxy);

    loadTimeData.overrideValues({
      enableReloadButton: true,
      enableSplitTabsButton: true,
      enableHomeButton: true,
      enableLocationBar: true,
      enableBackForwardButtons: true,
      enablePinnedToolbarActions: true,
      enableAvatarButton: true,
      enableGlicButton: defaultEnableGlicButton,
      splitTabsIndicatorWidth: 10,
      splitTabsIndicatorHeight: 10,
      splitTabsIndicatorSpacing: 10,
      enableAppMenuButton: false,
      enableBatterySaverButton: false,
      enableExtensionsContainer: false,
      enableMediaButton: false,
      enablePerformanceInterventionButton: false,
      omniboxResizingPrioritizationEnabled: true,
      webUIToolbarFullyEnabled: false,
    });
  });

  teardown(() => {
    if (realTrackedElementManager) {
      realTrackedElementManager.reset();
      realTrackedElementManager = null;
    }
    document.body.style.margin = '';
    document.body.style.overflow = '';
  });

  test('Sync Disabled (Initial Sync Feature is False)', async () => {
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: false,
    });

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);

    await microtasksFinished();

    assertEquals(
        1, browserProxy.toolbarUIHandler.getCallCount('onPageInitialized'));
    // Top-level anchors wait for the first ToolbarState before registering.
    assertEquals(0, startTrackingCalls.length);

    // Top-level anchors and location bar contents register once the browser's
    // state arrives.
    browserProxy.fireToolbarStateListener([], createMockToolbarState());
    await microtasksFinished();
    assertEquals(9, startTrackingCalls.length);
  });

  test('Sync Enabled (Initial Sync Feature is True)', async () => {
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: true,
      isFallbackPrewarming: true,
    });

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);

    await microtasksFinished();

    // Verify app remains uninitialized
    assertEquals(
        0, browserProxy.toolbarUIHandler.getCallCount('onPageInitialized'));
    assertEquals(0, startTrackingCalls.length);

    // Trigger visual state update (simulate browser sync)
    browserProxy.fireToolbarStateListener([], createMockToolbarState());

    await microtasksFinished();

    // Verify visual update triggered initialization
    assertEquals(
        1, browserProxy.toolbarUIHandler.getCallCount('onPageInitialized'));

    // Assert that elements are tracked. This will fail on unfixed codebase.
    assertEquals(9, startTrackingCalls.length);
  });

  test('Sync Enabled - Synchronous Boot (Initial State Present)', async () => {
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: true,
      isFallbackPrewarming: false,
      isNavigationLoading: false,
      backButtonEnabled: true,
      forwardButtonEnabled: false,
    });

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);

    await microtasksFinished();

    // Verify app initializes synchronously without needing a Mojo update, while
    // top-level anchors wait for the first ToolbarState.
    assertEquals(
        1, browserProxy.toolbarUIHandler.getCallCount('onPageInitialized'));
    assertEquals(0, startTrackingCalls.length);

    // Top-level anchors and location bar contents register once the browser's
    // state arrives.
    browserProxy.fireToolbarStateListener([], createMockToolbarState());
    await microtasksFinished();
    assertEquals(9, startTrackingCalls.length);

    // Verify initial boot snapshot captures the correct values
    const snapshot = app.initialBootSnapshotForTesting;
    assertTrue(snapshot.initializedSync);
    assertFalse(snapshot.isNavigationLoading);
    assertTrue(snapshot.backButtonEnabled);
    assertFalse(snapshot.forwardButtonEnabled);
  });

  test('Sync Enabled - Location Bar Waits For State', async () => {
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: true,
      isFallbackPrewarming: false,
      isNavigationLoading: false,
      backButtonEnabled: true,
      forwardButtonEnabled: false,
    });

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    await microtasksFinished();

    // The toolbar renders and initializes synchronously, but the location bar
    // contents wait for the browser's state.
    const locationBar = app.shadowRoot.querySelector('location-bar');
    assertTrue(!!locationBar);
    assertFalse(!!locationBar.shadowRoot.querySelector('readonly-omnibox'));
    assertEquals(
        1, browserProxy.toolbarUIHandler.getCallCount('onPageInitialized'));

    browserProxy.fireToolbarStateListener([], createMockToolbarState());
    await microtasksFinished();
    assertTrue(!!locationBar.shadowRoot.querySelector('readonly-omnibox'));
  });

  test('Sync Enabled - Synchronous Mojo Update', async () => {
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: true,
      isFallbackPrewarming: true,
    });

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);

    // Fire update synchronously before microtasks finish
    browserProxy.fireToolbarStateListener([], createMockToolbarState());

    await microtasksFinished();

    assertEquals(
        1, browserProxy.toolbarUIHandler.getCallCount('onPageInitialized'));
    assertEquals(9, startTrackingCalls.length);
  });

  test('Sync Enabled - Multiple Rapid Mojo Updates', async () => {
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: true,
      isFallbackPrewarming: true,
    });

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);

    browserProxy.fireToolbarStateListener([], createMockToolbarState());
    browserProxy.fireToolbarStateListener([], createMockToolbarState());
    browserProxy.fireToolbarStateListener([], createMockToolbarState());

    await microtasksFinished();

    assertEquals(
        1, browserProxy.toolbarUIHandler.getCallCount('onPageInitialized'));
    assertEquals(9, startTrackingCalls.length);
  });

  test('Sync Enabled - Synchronous Detach Reattach', async () => {
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: true,
      isFallbackPrewarming: true,
    });

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);

    // Fire Mojo update which schedules initialization
    browserProxy.fireToolbarStateListener([], createMockToolbarState());

    // Detach and re-attach synchronously before microtask runs
    document.body.removeChild(app);
    document.body.appendChild(app);

    // Since it was re-attached, it needs a new Mojo update to initialize
    browserProxy.fireToolbarStateListener([], createMockToolbarState());

    await microtasksFinished();

    assertEquals(
        1, browserProxy.toolbarUIHandler.getCallCount('onPageInitialized'));
    assertEquals(9, startTrackingCalls.length);
  });

  test('Sync Enabled - Asynchronous Detach Reattach', async () => {
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: true,
      isFallbackPrewarming: true,
    });

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);

    // Fire Mojo update
    browserProxy.fireToolbarStateListener([], createMockToolbarState());

    // Let initialization finish
    await microtasksFinished();
    assertEquals(
        1, browserProxy.toolbarUIHandler.getCallCount('onPageInitialized'));
    assertEquals(9, startTrackingCalls.length);

    // Detach and verify cleanup
    document.body.removeChild(app);
    assertEquals(9, stopTrackingCalls.length);

    // Re-attach
    document.body.appendChild(app);
    await microtasksFinished();

    // Verify it is not initialized yet (since it's waiting for Mojo update).
    // Existing location-bar children synchronously re-track on appendChild(app)
    // and stop tracking in the microtask when app renders `nothing`.
    assertEquals(0, startTrackingCalls.length - stopTrackingCalls.length);
    assertEquals(0, activeTracked.size);
    assertEquals(
        1, browserProxy.toolbarUIHandler.getCallCount('onPageInitialized'));

    // Fire Mojo update to trigger initialization on reconnect
    browserProxy.fireToolbarStateListener([], createMockToolbarState());
    await microtasksFinished();

    assertEquals(9, startTrackingCalls.length - stopTrackingCalls.length);
    assertEquals(9, activeTracked.size);
    assertTrue(
        Array.from(activeTracked.values()).includes('kOmniboxElementId'));
    assertEquals(
        2, browserProxy.toolbarUIHandler.getCallCount('onPageInitialized'));
  });

  test(
      'Sync Enabled - Detach Before Child Elements Update Complete',
      async () => {
        browserProxy.setInitialState({
          initialWebUISurfaceSyncEnabled: true,
          isFallbackPrewarming: true,
        });

        app = document.createElement('toolbar-app');
        document.body.appendChild(app);

        // Fire Mojo update which schedules initialization
        browserProxy.fireToolbarStateListener([], createMockToolbarState());

        // Wait for the app's own update to complete, so initializePage_ is
        // called
        await app.updateComplete;

        // Detach immediately, before the child elements' updateComplete
        // promises resolve
        document.body.removeChild(app);

        await microtasksFinished();

        // Verify that onPageInitialized was NOT called and top-level anchors
        // were NOT registered because the element is detached
        assertEquals(
            0, browserProxy.toolbarUIHandler.getCallCount('onPageInitialized'));
        assertEquals(
            0,
            startTrackingCalls
                .filter(([el]) => el.getRootNode() === app.shadowRoot)
                .length);
      });

  test('Event Listener Clean Up on Detach', async () => {
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: true,
      isFallbackPrewarming: true,
    });

    const activeScrollListeners = new Set<Function>();
    const originalAdd = document.addEventListener;
    const originalRemove = document.removeEventListener;

    document.addEventListener = function(
        type: string, listener: any, options?: any) {
      if (type === 'scroll') {
        activeScrollListeners.add(listener);
      }
      originalAdd.call(document, type, listener, options);
    };

    document.removeEventListener = function(
        type: string, listener: any, options?: any) {
      if (type === 'scroll') {
        activeScrollListeners.delete(listener);
      }
      originalRemove.call(document, type, listener, options);
    };

    try {
      const initialListenersCount = activeScrollListeners.size;

      app = document.createElement('toolbar-app');
      document.body.appendChild(app);

      // Fire Mojo update
      browserProxy.fireToolbarStateListener([], createMockToolbarState());
      await microtasksFinished();

      // Verify page is initialized
      assertEquals(
          1, browserProxy.toolbarUIHandler.getCallCount('onPageInitialized'));

      // Detach
      document.body.removeChild(app);
      await microtasksFinished();

      // Verify that all scroll listeners added by the app (via
      // HelpBubbleMixinLit) are cleaned up.
      assertEquals(initialListenersCount, activeScrollListeners.size);
    } finally {
      document.addEventListener = originalAdd;
      document.removeEventListener = originalRemove;
    }
  });

  test('Sync Enabled - Multiple Rapid Reconnects and Updates', async () => {
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: true,
      isFallbackPrewarming: true,
    });

    // We will attach and detach the app multiple times rapidly, interleaved
    // with Mojo updates.
    app = document.createElement('toolbar-app');
    document.body.appendChild(app);

    browserProxy.fireToolbarStateListener([], createMockToolbarState());
    document.body.removeChild(app);

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    browserProxy.fireToolbarStateListener([], createMockToolbarState());
    browserProxy.fireToolbarStateListener([], createMockToolbarState());
    document.body.removeChild(app);

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    browserProxy.fireToolbarStateListener([], createMockToolbarState());

    await microtasksFinished();

    // Verify only the final instance got initialized successfully
    assertEquals(
        1, browserProxy.toolbarUIHandler.getCallCount('onPageInitialized'));
    assertEquals(9, startTrackingCalls.length - stopTrackingCalls.length);
  });

  test('AvatarButtonHighlightClasses', async () => {
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: false,
    });
    const highlightClasses = [
      'highlight-default',
      'highlight-sync-error',
      'highlight-guest',
      'highlight-incognito',
    ];

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    await microtasksFinished();

    const avatarButton = app.shadowRoot.querySelector('avatar-button')!;
    const innerButton = avatarButton.$.button;

    // Helper to update state and check class
    const checkClass = async (state: any, expectedClass: string) => {
      const toolbarState = createMockToolbarState();
      toolbarState.avatarControlState = state;
      browserProxy.fireToolbarStateListener([], toolbarState);
      await microtasksFinished();
      if (expectedClass) {
        assertTrue(
            innerButton.classList.contains(expectedClass),
            `Expected class ${expectedClass} for state ${state.state}`);
        // Ensure other highlight classes are not present
        for (const cls of highlightClasses) {
          if (cls !== expectedClass) {
            assertFalse(
                innerButton.classList.contains(cls),
                `Expected NOT to have class ${cls} for state ${state.state}`);
          }
        }
      } else {
        // Should have no highlight classes
        for (const cls of highlightClasses) {
          assertFalse(
              innerButton.classList.contains(cls),
              `Expected no highlight class for state ${state.state}`);
        }
      }
    };

    // No text -> no highlight
    await checkClass(
        {
          state: AvatarToolbarButtonState.kNormal,
          text: '',
          iconUrl: '',
          tooltip: '',
          accessibilityName: '',
          accessibilityDescription: '',
        },
        '');

    // Normal state with text -> highlight-default
    await checkClass(
        {
          state: AvatarToolbarButtonState.kNormal,
          text: 'Profile',
          iconUrl: '',
          tooltip: '',
          accessibilityName: '',
          accessibilityDescription: '',
        },
        'highlight-default');

    // Sync error with text -> highlight-sync-error
    await checkClass(
        {
          state: AvatarToolbarButtonState.kSyncError,
          text: 'Error',
          iconUrl: '',
          tooltip: '',
          accessibilityName: '',
          accessibilityDescription: '',
        },
        'highlight-sync-error');

    // Guest with text -> highlight-guest
    await checkClass(
        {
          state: AvatarToolbarButtonState.kGuestSession,
          text: 'Guest',
          iconUrl: '',
          tooltip: '',
          accessibilityName: '',
          accessibilityDescription: '',
        },
        'highlight-guest');

    // Incognito with text -> highlight-incognito
    await checkClass(
        {
          state: AvatarToolbarButtonState.kIncognitoProfile,
          text: 'Incognito',
          iconUrl: '',
          tooltip: '',
          accessibilityName: '',
          accessibilityDescription: '',
        },
        'highlight-incognito');
  });

  test('AvatarButtonLinearGradientRing', async () => {
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: false,
    });

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    await microtasksFinished();

    const avatarButton = app.shadowRoot.querySelector('avatar-button')!;
    const innerButton = avatarButton.$.button;

    // Helper to update state and check attribute
    const checkLinearGradientRing = async (hasLinearGradientRing: boolean) => {
      const toolbarState = createMockToolbarState();
      toolbarState.avatarControlState = {
        state: AvatarToolbarButtonState.kNormal,
        text: 'Profile',
        icon: {handleId: 0n},
        hoveredIcon: {handleId: 0n},
        tooltip: '',
        accessibilityName: '',
        accessibilityDescription: '',
        enabled: true,
        hasLinearGradientRing: hasLinearGradientRing,
      };
      browserProxy.fireToolbarStateListener([], toolbarState);
      await microtasksFinished();
      const icon = avatarButton.shadowRoot.querySelector('#icon')!;
      const iconStyle = window.getComputedStyle(icon);
      const actualButton = innerButton.$.button;
      const buttonStyle = window.getComputedStyle(actualButton);

      if (hasLinearGradientRing) {
        assertTrue(innerButton.hasAttribute('has-linear-gradient-ring'));
        assertEquals('28px', iconStyle.width);
        assertEquals('28px', iconStyle.height);
        assertEquals('6px', buttonStyle.paddingLeft);
        assertEquals('8px', buttonStyle.paddingRight);
      } else {
        assertFalse(innerButton.hasAttribute('has-linear-gradient-ring'));
        assertEquals('20px', iconStyle.width);
        assertEquals('20px', iconStyle.height);
        assertEquals('10px', buttonStyle.paddingLeft);
        assertEquals('12px', buttonStyle.paddingRight);
      }
    };

    await checkLinearGradientRing(false);
    await checkLinearGradientRing(true);
  });

  // Tests getAvailableWidth(), toolbarWidthFitsInWindow() and
  // toolbarWidthMatchesWindowWidth() with real element sizes, by adding a
  // spacer of a known width to the toolbar.
  test('AvailableWidth', async () => {
    // These methods are only used when the toolbar is fully enabled, which
    // also sizes the toolbar to its contents, so the spacer's width affects the
    // toolbar's width. Disable all optional controls, so the toolbar's own
    // layout logic only resizes the location bar, which is always present when
    // fully enabled.
    loadTimeData.overrideValues({
      webUIToolbarFullyEnabled: true,
      enableReloadButton: false,
      enableSplitTabsButton: false,
      enableHomeButton: false,
      enableBackForwardButtons: false,
      enablePinnedToolbarActions: false,
      enableAvatarButton: false,
    });
    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    await microtasksFinished();

    // Everything below is synchronous, so the toolbar's own layout logic,
    // which runs asynchronously, can't interfere. It may already have run,
    // sizing the location bar to fill the window, so shrink the location bar
    // to make the toolbar narrower than the window.
    app.shadowRoot.querySelector('location-bar')!.setToMinWidth();

    // Since the spacer is added with no width, the gap before it is included
    // in `initialAvailableWidth`, and changing the spacer's width changes the
    // available width by exactly the same amount.
    const spacer = document.createElement('div');
    spacer.style.flexShrink = '0';
    spacer.style.width = '0px';
    app.shadowRoot.appendChild(spacer);

    const initialAvailableWidth = app.getAvailableWidth();
    assertEquals(
        window.innerWidth - app.getBoundingClientRect().width,
        initialAvailableWidth);
    assertTrue(
        initialAvailableWidth >= 1,
        `Toolbar must be narrower than the window: ${initialAvailableWidth}`);

    // Layout may round widths to a fraction of a pixel (currently 1/64 in
    // Blink, though this test do not depend on that), so the available width
    // may differ slightly from the requested one. Only assume that the rounding
    // error is well under LAYOUT_TOLERANCE_PX, and use values that are either
    // well within or well outside of the tolerance.
    const MAX_ROUNDING_ERROR_PX = 0.02;
    const testCases = [
      {availableWidth: 0, fits: true, matches: true},
      // Well within LAYOUT_TOLERANCE_PX of 0.
      {availableWidth: 0.01, fits: true, matches: true},
      {availableWidth: -0.01, fits: true, matches: true},
      // Well outside LAYOUT_TOLERANCE_PX of 0.
      {availableWidth: 0.25, fits: true, matches: false},
      {availableWidth: -0.25, fits: false, matches: false},
      {availableWidth: 1, fits: true, matches: false},
      {availableWidth: -1, fits: false, matches: false},
    ];
    for (const {availableWidth, fits, matches} of testCases) {
      spacer.style.width = `${initialAvailableWidth - availableWidth}px`;
      const message = `Requested available width: ${availableWidth}`;
      assertTrue(
          Math.abs(app.getAvailableWidth() - availableWidth) <
              MAX_ROUNDING_ERROR_PX,
          `${message}, actual: ${app.getAvailableWidth()}`);
      assertEquals(fits, app.toolbarWidthFitsInWindow(), message);
      assertEquals(matches, app.toolbarWidthMatchesWindowWidth(), message);
    }
  });

  test('AvatarButtonAnchorHighlightDoesNotPulse', async () => {
    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    await microtasksFinished();

    const avatarButton = app.shadowRoot.querySelector('avatar-button')!;
    const innerChip = avatarButton.$.button;
    const visualTarget =
        innerChip.shadowRoot.querySelector('.iph-visual-target')!;
    assertTrue(!!visualTarget);

    avatarButton.classList.add('anchor-highlight');
    await microtasksFinished();

    assertEquals(
        'none',
        window.getComputedStyle(visualTarget, '::before').animationName);
    assertEquals(
        '1',
        getComputedStyle(innerChip)
            .getPropertyValue('--toolbar-chip-highlight-opacity')
            .trim());

    avatarButton.classList.remove('anchor-highlight');
  });

  test('AvatarButtonHelpBubbleActivatesPulseAnimation', async () => {
    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    await microtasksFinished();

    const avatarButton = app.shadowRoot.querySelector('avatar-button')!;
    const innerChip = avatarButton.$.button;
    const visualTarget =
        innerChip.shadowRoot.querySelector('.iph-visual-target')!;
    assertTrue(!!visualTarget);

    avatarButton.hasHelpBubble = true;
    await microtasksFinished();

    const prefersReducedMotion =
        window.matchMedia('(prefers-reduced-motion: reduce)').matches;
    assertTrue(innerChip.classList.contains('help-anchor-highlight'));
    assertEquals(
        prefersReducedMotion ? 'none' : 'pulse',
        window.getComputedStyle(visualTarget, '::before').animationName);
    assertEquals(
        '1', window.getComputedStyle(visualTarget, '::before').opacity);

    avatarButton.hasHelpBubble = false;
    await microtasksFinished();

    assertFalse(innerChip.classList.contains('help-anchor-highlight'));
  });

  test('AvatarButtonClickSuppression', async () => {
    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    browserProxy.fireToolbarStateListener([], createMockToolbarState());
    await microtasksFinished();

    const avatarButton = app.shadowRoot.querySelector('avatar-button')!;
    const innerChip = avatarButton.$.button;
    const setHighlighted =
        highlightCallbacks.get('kToolbarAvatarButtonElementId')!;
    assertTrue(!!setHighlighted);
    const handler = browserProxy.toolbarUIHandler;

    const dispatchMouseClick = () => {
      innerChip.dispatchEvent(new PointerEvent(
          'pointerdown', {bubbles: true, button: 0, pointerType: 'mouse'}));
      innerChip.dispatchEvent(new PointerEvent(
          'click', {bubbles: true, button: 0, pointerType: 'mouse'}));
    };

    // 1. Normal click when not highlighted opens the menu.
    dispatchMouseClick();
    assertEquals(1, handler.getCallCount('showAvatarMenu'));

    // 2. Click while highlighted (profile menu open) is suppressed.
    setHighlighted(true);
    dispatchMouseClick();
    assertEquals(1, handler.getCallCount('showAvatarMenu'));

    // 3. Click right after unhighlighting (< 100ms) is suppressed.
    setHighlighted(false);
    dispatchMouseClick();
    assertEquals(1, handler.getCallCount('showAvatarMenu'));

    // 4. Keyboard activation (empty pointerType) is not suppressed even after
    // a pointerdown that armed click skipping.
    innerChip.dispatchEvent(new PointerEvent(
        'pointerdown', {bubbles: true, button: 0, pointerType: 'mouse'}));
    innerChip.dispatchEvent(
        new PointerEvent('click', {bubbles: true, button: 0, pointerType: ''}));
    assertEquals(2, handler.getCallCount('showAvatarMenu'));

    // 5. Click >= 100ms after unhighlighting opens the menu.
    await new Promise(resolve => setTimeout(resolve, 150));
    dispatchMouseClick();
    assertEquals(3, handler.getCallCount('showAvatarMenu'));
  });

  test('LocationBarTrackedWithoutHighlightCallback', async () => {
    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    browserProxy.fireToolbarStateListener([], createMockToolbarState());
    await microtasksFinished();

    const locationBar =
        app.shadowRoot.querySelector<HTMLElement>('#location-bar');
    assertTrue(!!locationBar);
    assertEquals('kLocationBarElementId', activeTracked.get(locationBar));
    assertTrue(app.canShowHelpBubble('kLocationBarElementId'));

    assertFalse(highlightCallbacks.has('kLocationBarElementId'));
    assertTrue(highlightCallbacks.has('kReloadButtonElementId'));

    const reloadButton = app.shadowRoot.querySelector<HTMLElement>('#reload');
    assertTrue(!!reloadButton);
    const setReloadHighlighted =
        highlightCallbacks.get('kReloadButtonElementId')!;
    setReloadHighlighted(true);
    assertTrue(reloadButton.classList.contains('anchor-highlight'));
    setReloadHighlighted(false);
    assertFalse(reloadButton.classList.contains('anchor-highlight'));
  });

  test('AvatarButtonDoesNotAnimateOnNewWindow', async () => {
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: false,
    });

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    await microtasksFinished();

    const avatarButton = app.shadowRoot.querySelector('avatar-button')!;
    const textSpan = avatarButton.$.text;

    assertTrue(avatarButton.classList.contains('initial-load'));

    let transitionFired = false;
    textSpan.addEventListener('transitionrun', () => {
      transitionFired = true;
    });
    textSpan.addEventListener('transitionstart', () => {
      transitionFired = true;
    });

    // Simulate initial Mojo toolbar state delivery for an Incognito window.
    const toolbarState = createMockToolbarState();
    toolbarState.avatarControlState = {
      state: AvatarToolbarButtonState.kIncognitoProfile,
      text: 'Incognito',
      icon: {handleId: 0n},
      hoveredIcon: {handleId: 0n},
      tooltip: '',
      accessibilityName: '',
      accessibilityDescription: '',
      enabled: true,
      hasLinearGradientRing: false,
    };

    browserProxy.fireToolbarStateListener([], toolbarState);
    await microtasksFinished();

    // Trigger style calculation / layout.
    window.getComputedStyle(textSpan).maxWidth;

    assertFalse(
        transitionFired,
        'Avatar button text should not animate on initial window load');

    // Wait for the animation frame to remove initial-load.
    await new Promise(resolve => requestAnimationFrame(resolve));
    assertFalse(avatarButton.classList.contains('initial-load'));
  });

  test('AvatarButtonAnimatesOnSubsequentTextChanges', async () => {
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: false,
    });

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    await microtasksFinished();

    const avatarButton = app.shadowRoot.querySelector('avatar-button')!;
    const textSpan = avatarButton.$.text;

    assertTrue(avatarButton.classList.contains('initial-load'));

    // Deliver initial toolbar state for a standard window without text.
    browserProxy.fireToolbarStateListener([], createMockToolbarState());
    await microtasksFinished();

    // Wait for initial-load to be removed after initial window load.
    await new Promise(resolve => requestAnimationFrame(resolve));
    assertFalse(avatarButton.classList.contains('initial-load'));
    window.getComputedStyle(textSpan).maxWidth;

    let transitionFired = false;
    textSpan.addEventListener('transitionrun', () => {
      transitionFired = true;
    });
    textSpan.addEventListener('transitionstart', () => {
      transitionFired = true;
    });

    // Subsequent state change (e.g. sync error with label) should animate.
    const syncErrorToolbarState = createMockToolbarState();
    syncErrorToolbarState.avatarControlState = {
      state: AvatarToolbarButtonState.kSyncError,
      text: 'Error',
      icon: {handleId: 0n},
      hoveredIcon: {handleId: 0n},
      tooltip: '',
      accessibilityName: '',
      accessibilityDescription: '',
      enabled: true,
      hasLinearGradientRing: false,
    };
    browserProxy.fireToolbarStateListener([], syncErrorToolbarState);
    await microtasksFinished();
    // Trigger layout/style resolution, then flush event loop for queued events.
    window.getComputedStyle(textSpan).maxWidth;
    await microtasksFinished();

    assertTrue(
        transitionFired ||
            window.getComputedStyle(textSpan).maxWidth.includes('calc-size'),
        'Avatar button text should animate on subsequent state changes');
    assertFalse(avatarButton.classList.contains('initial-load'));
  });

  test('AppMenuAndAvatarSpacing', async () => {
    loadTimeData.overrideValues({
      enableAvatarButton: true,
      enableAppMenuButton: true,
    });

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    await microtasksFinished();

    const avatarButton = app.shadowRoot.querySelector('avatar-button')!;
    const appMenuButton = app.shadowRoot.querySelector('app-menu-button')!;
    assertTrue(!!avatarButton, 'avatar-button should be present');
    assertTrue(!!appMenuButton, 'app-menu-button should be present');

    // 1. Both collapsed (no text on avatar, no labelText on app menu).
    const navState = createMockToolbarState();
    navState.avatarControlState.text = '';
    navState.appMenuControlState.labelText = null;
    browserProxy.fireToolbarStateListener([], navState);
    await microtasksFinished();

    assertEquals('no-text', avatarButton.getAttribute('label-mode'));
    assertFalse(appMenuButton.hasAttribute('has-label'));
    assertEquals(
        '0px', window.getComputedStyle(appMenuButton).marginInlineStart);

    // 2. App menu expanded with label, avatar collapsed without text.
    // Leading margin on appMenuButton should be calc(5px - 2px) = 3px.
    const appMenuExpandedState = createMockToolbarState();
    appMenuExpandedState.avatarControlState.text = '';
    appMenuExpandedState.appMenuControlState.labelText = 'Update';
    browserProxy.fireToolbarStateListener([], appMenuExpandedState);
    await microtasksFinished();

    assertEquals('no-text', avatarButton.getAttribute('label-mode'));
    assertTrue(appMenuButton.hasAttribute('has-label'));
    assertEquals(
        '3px', window.getComputedStyle(appMenuButton).marginInlineStart);

    // 3. Both avatar and app menu expanded with labels.
    // Avatar has trailing margin 3px, so appMenuButton's leading margin
    // collapses to 0px to preserve 5px inter-button spacing with the 2px
    // flexbox gap.
    const bothExpandedState = createMockToolbarState();
    bothExpandedState.avatarControlState.text = 'Paused';
    bothExpandedState.appMenuControlState.labelText = 'Update';
    browserProxy.fireToolbarStateListener([], bothExpandedState);
    await microtasksFinished();

    assertEquals('text', avatarButton.getAttribute('label-mode'));
    assertTrue(appMenuButton.hasAttribute('has-label'));
    assertEquals(
        '0px', window.getComputedStyle(appMenuButton).marginInlineStart);

    // 4. Avatar label collapsed due to lack of space, but the avatar button is
    // still visible, since overflow is prevented. The avatar button keeps its
    // 3px trailing margin, so appMenuButton's leading margin stays collapsed to
    // 0px.
    const avatarCollapsedState = createMockToolbarState();
    avatarCollapsedState.avatarControlState.text = 'Paused';
    avatarCollapsedState.appMenuControlState.labelText = 'Update';
    browserProxy.fireToolbarStateListener([], {
      ...avatarCollapsedState,
      avatarControlState: {
        ...avatarCollapsedState.avatarControlState,
        preventOverflow: true,
      },
    });
    await microtasksFinished();
    avatarButton.setToMinWidth();

    assertEquals('collapsed', avatarButton.getAttribute('label-mode'));
    assertFalse(avatarButton.classList.contains('overflow-display-none'));
    assertTrue(appMenuButton.hasAttribute('has-label'));
    assertEquals(
        '3px', window.getComputedStyle(avatarButton.$.button).marginInlineEnd);
    assertEquals(
        '0px', window.getComputedStyle(appMenuButton).marginInlineStart);

    // 5. If avatar button is overflowed/hidden, appMenuButton's leading margin
    // uncollapses to 3px.
    const avatarHiddenState = createMockToolbarState();
    avatarHiddenState.avatarControlState.text = 'Paused';
    avatarHiddenState.appMenuControlState.labelText = 'Update';
    browserProxy.fireToolbarStateListener([], avatarHiddenState);
    await microtasksFinished();
    avatarButton.setToMinWidth();

    assertEquals('collapsed', avatarButton.getAttribute('label-mode'));
    assertTrue(avatarButton.classList.contains('overflow-display-none'));
    assertEquals(
        '3px', window.getComputedStyle(appMenuButton).marginInlineStart);
  });

  test('GlicButtonResponsivePriorityAndNoOverflowButton', async () => {
    loadTimeData.overrideValues({
      enableAppMenuButton: true,
      enableGlicButton: true,
      webUIToolbarFullyEnabled: true,
      glicButtonLabel: 'Gemini',
      glicButtonTooltip: 'Gemini',
      glicButtonTooltipClose: 'Close Gemini',
      glicButtonAccName: 'Gemini',
    });

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);

    const state = createMockToolbarState();
    state.appMenuControlState.labelText = 'Update';
    state.glicButtonState.shouldShow = true;
    state.backForwardControlState.forwardButtonState.shouldBeShown = false;
    state.homeControlState.shouldBeShown = false;
    browserProxy.fireToolbarStateListener([], state);
    await microtasksFinished();

    // 1. Verify priority order in getResponsiveControls() places app-menu first
    // among buttons, and glic-button before forward/home/battery-saver/media.
    const controls = app.getResponsiveControls();
    const controlIds = controls.map(c => c.id);
    assertEquals(
        [
          'location-bar',
          'app-menu',
          'avatar',
          'split-tabs',
          'glic-button',
          'glic-actor-task-icon',
          'forward',
          'home',
          'pinnedToolbarActions',
        ].join(','),
        controlIds.join(','));

    // 2. Simulate constrained width where app-menu's label fits, higher
    // priority controls fit, lower priority controls are not shown, and only
    // Glic's expanded label overflows. Verify that app-menu expands first,
    // Glic's label collapses, and #overflow button does NOT appear.
    const appMenuButton = app.shadowRoot.querySelector('#app-menu')!;
    const glicButton = app.shadowRoot.querySelector('#glic-button')!;
    const overflowButton = app.shadowRoot.querySelector('#overflow')!;
    assertTrue(!!appMenuButton);
    assertTrue(!!glicButton);
    assertTrue(!!overflowButton);

    app.getAvailableWidth = () =>
        glicButton.hasAttribute('has-label') ? -10 : 100;
    (app as any).layoutResponsiveControls();
    await microtasksFinished();

    assertFalse(appMenuButton.hasAttribute('collapsed'));
    assertTrue(
        appMenuButton.hasAttribute('has-label'),
        'Higher-priority App Menu label should stay expanded');
    assertTrue(glicButton.hasAttribute('collapsed'));
    assertFalse(
        glicButton.hasAttribute('has-label'),
        'Glic button label should collapse when space is insufficient');
    assertTrue(
        overflowButton.hasAttribute('hidden'),
        'Collapsing Glic label alone must not cause #overflow button to appear');
    assertEquals(0, app.getOverflowedMenuItems().length);

    // 3. Restore available width and verify Glic label expands again.
    app.getAvailableWidth = () => 1000;
    (app as any).layoutResponsiveControls();
    await microtasksFinished();

    assertFalse(glicButton.hasAttribute('collapsed'));
    assertTrue(
        glicButton.hasAttribute('has-label'),
        'Glic button label should expand when space is available');
    assertTrue(overflowButton.hasAttribute('hidden'));

    // 4. When App Menu has no labelText, it cannot shrink or overflow and
    // should be excluded from getResponsiveControls().
    const stateWithoutAppMenuLabel = createMockToolbarState();
    stateWithoutAppMenuLabel.appMenuControlState.labelText = null;
    stateWithoutAppMenuLabel.glicButtonState.shouldShow = true;
    browserProxy.fireToolbarStateListener([], stateWithoutAppMenuLabel);
    await microtasksFinished();

    assertFalse(
        app.getResponsiveControls().some(c => c.id === 'app-menu'),
        'App menu without a label should not be in getResponsiveControls()');
  });

  // Overflowed buttons should be able to report their ElementIdentifiers
  // without having been registered with the TrackedElementManager, so the
  // overflow menu doesn't depend on registration having happened before
  // layout. `mockManager` never tags elements with IDs, so if the IDs came
  // from the TrackedElementManager, getOverflowedMenuItems() would fail.
  test('OverflowedMenuItemsDoNotDependOnTrackedElementManager', async () => {
    loadTimeData.overrideValues({webUIToolbarFullyEnabled: true});

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);

    const state = createMockToolbarState();
    state.homeControlState.shouldBeShown = true;
    browserProxy.fireToolbarStateListener([], state);
    await microtasksFinished();

    // Make it so nothing fits, so all buttons that can overflow do.
    app.getAvailableWidth = () => -10;
    (app as any).layoutResponsiveControls();
    await microtasksFinished();

    const overflowButton = app.shadowRoot.querySelector('#overflow')!;
    assertFalse(overflowButton.hasAttribute('hidden'));

    const ids =
        app.getOverflowedMenuItems().map(item => item.id.elementIdentifier);
    for (const expectedId
             of ['kToolbarAvatarButtonElementId',
                 'kToolbarForwardButtonElementId',
                 'kToolbarHomeButtonElementId']) {
      assertTrue(ids.includes(expectedId), `Missing ${expectedId}`);
    }
    assertFalse(ids.includes(undefined));
  });

  test('GlicSplitButtonAndActorTaskIconStatePropagation', async () => {
    loadTimeData.overrideValues({enableGlicButton: true});

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);

    const state = createMockToolbarState();
    state.glicButtonState.shouldShow = true;
    browserProxy.fireToolbarStateListener([], state);
    await microtasksFinished();

    const glicButton =
        app.shadowRoot.querySelector<GlicButtonElement>('#glic-button')!;
    const actorIcon = app.shadowRoot.querySelector<GlicActorTaskIconElement>(
        '#glic-actor-task-icon')!;
    assertEquals(actorIcon, glicButton.nextElementSibling);
    assertTrue(
        startTrackingCalls.some(c => c[1] === 'kGlicActorTaskIconElementId'));
    assertFalse(glicButton.hidden);
    assertTrue(actorIcon.hidden);
    assertEquals(null, glicButton.$.button.flatEdge);

    const splitState = createMockToolbarState();
    splitState.glicButtonState.shouldShow = true;
    splitState.glicButtonState.isSplit = true;
    splitState.glicButtonState.isCollapsed = true;
    splitState.glicActorTaskIconState.shouldShow = true;
    splitState.glicActorTaskIconState.nudgeLabel = 'Check task';
    browserProxy.fireToolbarStateListener([], splitState);
    await microtasksFinished();
    assertFalse(glicButton.hidden);
    assertFalse(actorIcon.hidden);
    assertEquals('end', glicButton.$.button.flatEdge);
    assertEquals('Check task', actorIcon.state.nudgeLabel);
    // Like Views, the actor task icon starts right after the 41px collapsed
    // Glic button, whatever the toolbar gap (0 in touch mode).
    for (const gap of ['2px', '0px']) {
      app.style.setProperty('--toolbar-icon-default-margin', gap);
      assertEquals(
          41,
          actorIcon.getBoundingClientRect().left -
              glicButton.getBoundingClientRect().left);
    }

    browserProxy.fireToolbarStateListener([], state);
    await microtasksFinished();
    assertFalse(glicButton.hidden);
    assertTrue(actorIcon.hidden);
    assertEquals(null, glicButton.$.button.flatEdge);
    assertEquals(null, actorIcon.state.nudgeLabel);
  });

  test('ControlsAppearInactive', async () => {
    loadTimeData.overrideValues({
      enableAppMenuButton: true,
      enableGlicButton: true,
    });
    const rootStyle = document.documentElement.style;
    rootStyle.setProperty('--color-toolbar-button-icon', 'rgb(1, 2, 3)');
    rootStyle.setProperty(
        '--color-toolbar-button-icon-inactive', 'rgb(4, 5, 6)');

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    const state = createMockToolbarState();
    // An active actor task shows the icon next to the split Glic button.
    state.glicButtonState.shouldShow = true;
    state.glicButtonState.isSplit = true;
    state.glicButtonState.isCollapsed = true;
    state.glicActorTaskIconState.shouldShow = true;
    browserProxy.fireToolbarStateListener([], state);
    await microtasksFinished();

    const reloadChip = app.shadowRoot.querySelector('reload-button')!.$.button;
    const appMenuChip = app.shadowRoot.querySelector('app-menu-button')!
                            .shadowRoot.querySelector('toolbar-chip-button')!;
    const actorIcon = app.shadowRoot.querySelector('glic-actor-task-icon')!
                          .shadowRoot.querySelector<HTMLElement>('#icon')!;
    function getFillColor(): string {
      return getComputedStyle(reloadChip).color;
    }
    assertFalse(app.hasAttribute('controls-appear-inactive'));
    assertEquals('rgb(1, 2, 3)', getFillColor());
    assertEquals('rgb(1, 2, 3)', getComputedStyle(appMenuChip).color);
    assertEquals('rgb(1, 2, 3)', getComputedStyle(actorIcon).color);

    state.controlsAppearInactive = true;
    browserProxy.fireToolbarStateListener([], {...state});
    await microtasksFinished();
    assertTrue(app.hasAttribute('controls-appear-inactive'));
    assertEquals('rgb(4, 5, 6)', getFillColor());
    assertEquals('rgb(4, 5, 6)', getComputedStyle(appMenuChip).color);
    assertEquals('rgb(4, 5, 6)', getComputedStyle(actorIcon).color);

    state.controlsAppearInactive = false;
    browserProxy.fireToolbarStateListener([], {...state});
    await microtasksFinished();
    assertFalse(app.hasAttribute('controls-appear-inactive'));
    assertEquals('rgb(1, 2, 3)', getFillColor());
    assertEquals('rgb(1, 2, 3)', getComputedStyle(appMenuChip).color);
    assertEquals('rgb(1, 2, 3)', getComputedStyle(actorIcon).color);

    rootStyle.removeProperty('--color-toolbar-button-icon');
    rootStyle.removeProperty('--color-toolbar-button-icon-inactive');
  });

  // While the window is inactive on Mac, native toolbar buttons paint their
  // disabled image, even when engaged. Its color is
  // ToolbarButton::GetForegroundColor(STATE_DISABLED), which is the IPH color
  // during an IPH.
  test('ControlsAppearInactiveIconButton', async () => {
    const ICON_COLOR = 'rgb(1, 2, 3)';
    const INACTIVE_COLOR = 'rgb(4, 5, 6)';
    const ENGAGED_COLOR = 'rgb(7, 8, 9)';
    const PROMO_COLOR = 'rgb(10, 11, 12)';
    const colors: Record<string, string> = {
      '--color-toolbar-button-icon': ICON_COLOR,
      '--color-toolbar-button-icon-inactive': INACTIVE_COLOR,
      '--color-toolbar-action-item-engaged': ENGAGED_COLOR,
      '--color-toolbar-feature-promo-highlight': PROMO_COLOR,
    };
    const rootStyle = document.documentElement.style;
    for (const [name, value] of Object.entries(colors)) {
      rootStyle.setProperty(name, value);
    }

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    const state = createMockToolbarState();
    browserProxy.fireToolbarStateListener([], state);
    await microtasksFinished();

    const splitTabsButton = app.shadowRoot.querySelector('split-tabs-button')!;
    const chip =
        splitTabsButton.shadowRoot.querySelector('toolbar-chip-button')!;
    async function setState(
        inactive: boolean, engaged: boolean, hasHelpBubble: boolean) {
      state.controlsAppearInactive = inactive;
      state.splitTabsControlState = {
        ...state.splitTabsControlState,
        isCurrentTabSplit: engaged,
      };
      browserProxy.fireToolbarStateListener([], {...state});
      splitTabsButton.hasHelpBubble = hasHelpBubble;
      await microtasksFinished();
      return getComputedStyle(chip).color;
    }

    // Active window, for comparison.
    assertEquals(ICON_COLOR, await setState(false, false, false));
    assertEquals(ENGAGED_COLOR, await setState(false, true, false));
    assertEquals(PROMO_COLOR, await setState(false, false, true));
    assertEquals(ENGAGED_COLOR, await setState(false, true, true));

    // Inactive window.
    assertEquals(INACTIVE_COLOR, await setState(true, false, false));
    assertEquals(INACTIVE_COLOR, await setState(true, true, false));
    assertEquals(PROMO_COLOR, await setState(true, false, true));
    assertEquals(PROMO_COLOR, await setState(true, true, true));

    for (const name of Object.keys(colors)) {
      rootStyle.removeProperty(name);
    }
  });

  test('out-of-date focusFirst is cancelled', async () => {
    // We have to be careful to only pay attention to DOM focus --- and not
    // via events --- here, since this isn't an interactive_ui_test.

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    const state = createMockToolbarState();
    state.keyboardNavigable = true;
    state.backForwardControlState.forwardButtonState.enabled = true;
    browserProxy.fireToolbarStateListener([], state);
    await microtasksFinished();

    // Focus forward button to start with.
    browserProxy.fireFocusRequestListeners(FocusRequestTarget.kFirstFocusable);
    await new Promise(resolve => requestAnimationFrame(resolve));
    let active = getDeepActiveElement();
    assertEquals('button', active?.localName);
    assertEquals('Forward', active?.getAttribute('aria-label'));

    // Send another focus first request, and then immediately after request
    // the location bar, which should win, despite the asynchrony in focus
    // first.
    browserProxy.fireFocusRequestListeners(FocusRequestTarget.kFirstFocusable);
    browserProxy.fireFocusRequestListeners(FocusRequestTarget.kLocationBar);
    await new Promise(resolve => requestAnimationFrame(resolve));
    active = getDeepActiveElement();
    assertEquals('input', active?.localName);
  });

  test('pending focusFirst is cancelled on disconnect', async () => {
    // We have to be careful to only pay attention to DOM focus --- and not
    // via DOM events --- here, since this isn't an interactive_ui_test.

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    const state = createMockToolbarState();
    state.keyboardNavigable = true;
    state.backForwardControlState.forwardButtonState.enabled = true;
    browserProxy.fireToolbarStateListener([], state);
    await microtasksFinished();

    // Send a focus first request, and then immediately after disconnect.
    browserProxy.fireFocusRequestListeners(FocusRequestTarget.kFirstFocusable);
    app.remove();
    await new Promise(resolve => requestAnimationFrame(resolve));
    assertEquals(0, browserProxy.toolbarUIHandler.getCallCount('focusOut'));
  });

  test('ControlsAppearInactiveLabels', async () => {
    loadTimeData.overrideValues({
      enableAvatarButton: true,
      enableAppMenuButton: true,
      enableGlicButton: true,
    });
    const disabledLabelColor = 'rgb(7, 8, 9)';
    const rootStyle = document.documentElement.style;
    rootStyle.setProperty(
        '--color-label-foreground-disabled', disabledLabelColor);

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    const state = createMockToolbarState();
    state.avatarControlState.text = 'Paused';
    state.appMenuControlState.labelText = 'Update';
    state.glicButtonState.shouldShow = true;
    state.glicButtonState.isSplit = true;
    state.glicButtonState.isCollapsed = true;
    state.glicActorTaskIconState.shouldShow = true;
    state.glicActorTaskIconState.nudgeLabel = 'Needs review';
    state.locationBarState.selectedKeyword = {
      shortName: 'Bookmarks',
      fullName: 'Search Bookmarks',
      icon: {handleId: 0n},
    };
    state.locationBarState.contentSettingImageStates = [{
      type: ContentSettingImageType.kPopups,
      isBlocked: true,
      tooltip: '',
      accessibilityString: '',
      shouldRunAnimation: false,
      shouldKeepLabelExpanded: false,
      explanatoryString: 'Pop-up blocked',
      identifier: {nativeIdentifier: '', secondaryIdentifier: ''},
    }];
    state.locationBarState.pageActionStates = [{
      pageActionId: PageActionId.kActionShowTranslate,
      accessibleName: '',
      tooltipText: '',
      icon: {handleId: 0n},
      text: 'Translate',
      shouldShowChip: true,
      shouldAnimateChipIn: false,
      shouldAnimateChipOut: false,
      backgroundColorOverride: null,
      foregroundColorOverride: null,
      identifier: {nativeIdentifier: '', secondaryIdentifier: ''},
      isActive: false,
      tabSwitchToken: 0,
      animationStyle: PageActionAnimationStyle.kStandard,
      trailingIcon: null,
      showTrailingIcon: false,
      isAnchoredMessageVisible: false,
    }];
    browserProxy.fireToolbarStateListener([], state);
    await microtasksFinished();

    const root = app.shadowRoot;
    const locationBar = root.querySelector('location-bar')!.shadowRoot;
    const labels = [
      root.querySelector('avatar-button')!.$.text,
      root.querySelector('app-menu-button')!.shadowRoot.querySelector('#text')!,
      root.querySelector('glic-actor-task-icon')!.shadowRoot.querySelector(
          '#text')!,
      locationBar.querySelector('selected-keyword')!.shadowRoot.querySelector(
          '#text-wrap')!,
      locationBar.querySelector('content-settings-icons')!.shadowRoot
          .querySelector('content-setting-icon')!.$.label,
      locationBar.querySelector('page-action-icons')!.shadowRoot
          .querySelector('page-action-icon')!.shadowRoot.querySelector('#text')!
      ,
    ];
    const activeColors = labels.map(label => getComputedStyle(label).color);
    assertFalse(activeColors.includes(disabledLabelColor));

    // Labels use the disabled label color while the window is inactive.
    state.controlsAppearInactive = true;
    browserProxy.fireToolbarStateListener([], {...state});
    await microtasksFinished();
    for (const label of labels) {
      assertEquals(disabledLabelColor, getComputedStyle(label).color);
    }

    state.controlsAppearInactive = false;
    browserProxy.fireToolbarStateListener([], {...state});
    await microtasksFinished();
    labels.forEach((label, i) => {
      assertEquals(activeColors[i], getComputedStyle(label).color);
    });

    rootStyle.removeProperty('--color-label-foreground-disabled');
  });

  test('GlicButtonNotRenderedWhenProfileIsNotEligible', async () => {
    loadTimeData.overrideValues({enableGlicButton: true});
    browserProxy.setInitialState({isProfileEligibleForGlic: false});

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    const state = createMockToolbarState();
    state.glicButtonState.shouldShow = true;
    browserProxy.fireToolbarStateListener([], state);
    await microtasksFinished();

    assertFalse(!!app.shadowRoot.querySelector('glic-button'));
  });

  test('AvatarButtonNotRenderedWhenProfileCannotShowIt', async () => {
    loadTimeData.overrideValues({enableAvatarButton: true});
    browserProxy.setInitialState({canShowAvatarForProfile: false});

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    browserProxy.fireToolbarStateListener([], createMockToolbarState());
    await microtasksFinished();

    assertFalse(!!app.shadowRoot.querySelector('avatar-button'));
  });

  // Dispatches a drop of `dataTransfer` on the empty toolbar area.
  async function dropOnToolbar(dataTransfer: DataTransfer) {
    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    await microtasksFinished();
    app.dispatchEvent(new DragEvent('drop', {
      bubbles: true,
      cancelable: true,
      composed: true,
      clientX: 10,
      clientY: 20,
      dataTransfer,
    }));
  }

  test('DropUrlOnToolbar', async () => {
    const dataTransfer = new DataTransfer();
    dataTransfer.setData(
        'text/uri-list', 'https://example.com/\nhttps://other.com/');
    dataTransfer.setData('text/plain', 'some text');
    await dropOnToolbar(dataTransfer);

    await browserProxy.toolbarUIHandler.whenCalled('onToolbarDropUrl');
    assertEquals(
        0, browserProxy.toolbarUIHandler.getCallCount('onToolbarDropText'));
  });

  // Dispatches a drop of `dataTransfer` on the home button.
  async function dropOnHomeButton(dataTransfer: DataTransfer) {
    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    browserProxy.fireToolbarStateListener([], createMockToolbarState());
    await microtasksFinished();

    const homeButton = app.shadowRoot.querySelector<HTMLElement>('home-button');
    assertTrue(!!homeButton);
    const button = homeButton.shadowRoot!.querySelector('#button');
    assertTrue(!!button);
    button.dispatchEvent(new DragEvent('drop', {
      bubbles: true,
      cancelable: true,
      composed: true,
      dataTransfer,
    }));
    await microtasksFinished();
  }

  // The browser uses the first valid URL of the list, which skips empty lines,
  // so a leading line break does not make the URL empty.
  test('DropUrlListWithLeadingCrlfOnToolbar', async () => {
    const dataTransfer = new DataTransfer();
    dataTransfer.setData('text/uri-list', '\r\nhttps://example.com/');
    await dropOnToolbar(dataTransfer);
    await microtasksFinished();

    assertEquals(
        1, browserProxy.toolbarUIHandler.getCallCount('onToolbarDropUrl'));
  });

  // A type can be present with empty data, e.g. setData(type, ''). Like native
  // Views, which ignores a drop's empty URLs, the drop then falls back to its
  // plain text.
  test('DropEmptyUrlAndTextOnToolbar', async () => {
    const dataTransfer = new DataTransfer();
    dataTransfer.setData('text/uri-list', '');
    dataTransfer.setData('text/plain', 'some text');
    await dropOnToolbar(dataTransfer);
    await microtasksFinished();

    assertEquals(
        0, browserProxy.toolbarUIHandler.getCallCount('onToolbarDropUrl'));
    assertEquals(
        1, browserProxy.toolbarUIHandler.getCallCount('onToolbarDropText'));
    assertEquals(
        'some text',
        browserProxy.toolbarUIHandler.getArgs('onToolbarDropText')[0]);
  });

  // See DropUrlListWithLeadingCrlfOnToolbar.
  test('DropUrlListWithLeadingCrlfOnHomeButton', async () => {
    const dataTransfer = new DataTransfer();
    dataTransfer.setData('text/uri-list', '\r\nhttps://example.com/');
    await dropOnHomeButton(dataTransfer);

    assertEquals(
        1, browserProxy.toolbarUIHandler.getCallCount('onHomeButtonDropUrl'));
  });

  // See DropEmptyUrlAndTextOnToolbar.
  test('DropEmptyUrlAndTextOnHomeButton', async () => {
    const dataTransfer = new DataTransfer();
    dataTransfer.setData('text/uri-list', '');
    dataTransfer.setData('text/plain', 'some text');
    await dropOnHomeButton(dataTransfer);

    assertEquals(
        0, browserProxy.toolbarUIHandler.getCallCount('onHomeButtonDropUrl'));
    assertEquals(
        1, browserProxy.toolbarUIHandler.getCallCount('onHomeButtonDropText'));
    assertEquals(
        'some text',
        browserProxy.toolbarUIHandler.getArgs('onHomeButtonDropText')[0]);
  });

  test('DropTextOnToolbar', async () => {
    const dataTransfer = new DataTransfer();
    dataTransfer.setData('text/plain', 'some text');
    await dropOnToolbar(dataTransfer);

    assertEquals(
        'some text',
        await browserProxy.toolbarUIHandler.whenCalled('onToolbarDropText'));
  });

  test('DropFileOnToolbar', async () => {
    const dataTransfer = new DataTransfer();
    dataTransfer.items.add(new File(['contents'], 'file.txt'));
    await dropOnToolbar(dataTransfer);

    assertDeepEquals(
        {x: 10, y: 20},
        await browserProxy.toolbarUIHandler.whenCalled('onToolbarDropFile'));
  });

  test('UnboundApplyBoundProfileUpdatesColorsAndButtons', async () => {
    loadTimeData.overrideValues({
      enableGlicButton: true,
      enableAvatarButton: true,
      enableHomeButton: true,
    });
    document.adoptedStyleSheets = [];

    // With `isUnbound` unset (flag off), no global bind hook is installed.
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: false,
    });
    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    await app.updateComplete;
    assertEquals(undefined, window.__webuiToolbarApplyBoundProfile);
    document.body.removeChild(app);

    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: true,
      isFallbackPrewarming: true,
      isNavigationLoading: false,
      backButtonEnabled: false,
      forwardButtonEnabled: false,
      homeButtonShouldBeShown: false,
      isProfileEligibleForGlic: false,
      canShowAvatarForProfile: false,
      isUnbound: true,
    });

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    await app.updateComplete;
    assertEquals('function', typeof window.__webuiToolbarApplyBoundProfile);

    assertFalse(!!app.shadowRoot.querySelector('#glic-button'));
    assertFalse(!!app.shadowRoot.querySelector('#avatar'));
    const homeBefore = app.shadowRoot.querySelector<HTMLElement>('#home');
    assertTrue(!!homeBefore);
    assertTrue(homeBefore.hidden);

    let scheduleLayoutCalls = 0;
    const appInternal = app as unknown as {
      scheduleLayoutResponsiveControls_: () => void,
    };
    const origSchedule = appInternal.scheduleLayoutResponsiveControls_;
    appInternal.scheduleLayoutResponsiveControls_ = function() {
      scheduleLayoutCalls++;
      origSchedule.call(app);
    };

    // Apply `colorsCss` and button diffs first on the fresh unbound element so
    // the `!this.isColorChangeUpdaterStarted_` branch runs and the adopted
    // sheet stays installed across `updateComplete` until
    // `COLOR_PROVIDER_CHANGED` fires.
    window.__webuiToolbarApplyBoundProfile!({
      colorsCss: ':root { --test-bound-toolbar-color: rgb(12, 34, 56); }',
      isProfileEligibleForGlic: true,
      canShowAvatarForProfile: true,
      homeButtonShouldBeShown: true,
    });
    assertEquals(1, document.adoptedStyleSheets.length);
    assertEquals(1, scheduleLayoutCalls);
    assertEquals(
        'rgb(12, 34, 56)',
        getComputedStyle(document.documentElement)
            .getPropertyValue('--test-bound-toolbar-color')
            .trim());
    await app.updateComplete;
    assertEquals(1, document.adoptedStyleSheets.length);

    assertTrue(!!app.shadowRoot.querySelector('#glic-button'));
    assertTrue(!!app.shadowRoot.querySelector('#avatar'));
    const homeAfter = app.shadowRoot.querySelector<HTMLElement>('#home');
    assertTrue(!!homeAfter);
    assertFalse(homeAfter.hidden);

    // Next ColorChangeUpdater refresh removes the temporary adopted sheet.
    ColorChangeUpdater.forDocument().eventTarget.dispatchEvent(
        new CustomEvent(COLOR_PROVIDER_CHANGED));
    assertEquals(0, document.adoptedStyleSheets.length);

    // Empty or unchanged values do no stylesheet or responsive-controls work.
    scheduleLayoutCalls = 0;
    window.__webuiToolbarApplyBoundProfile!({});
    window.__webuiToolbarApplyBoundProfile!({
      isProfileEligibleForGlic: true,
      canShowAvatarForProfile: true,
      homeButtonShouldBeShown: true,
    });
    assertEquals(0, document.adoptedStyleSheets.length);
    assertEquals(0, scheduleLayoutCalls);

    // Resetting `adoptedStyleSheets` externally does not block re-applying the
    // same `colorsCss` string.
    const repeatedCss =
        ':root { --test-bound-toolbar-color: rgb(78, 90, 12); }';
    window.__webuiToolbarApplyBoundProfile!({colorsCss: repeatedCss});
    assertEquals(1, document.adoptedStyleSheets.length);
    document.adoptedStyleSheets = [];
    window.__webuiToolbarApplyBoundProfile!({colorsCss: repeatedCss});
    assertEquals(1, document.adoptedStyleSheets.length);
    ColorChangeUpdater.forDocument().eventTarget.dispatchEvent(
        new CustomEvent(COLOR_PROVIDER_CHANGED));
    assertEquals(0, document.adoptedStyleSheets.length);

    // Anchors wait until the window's ToolbarState arrives; once registered,
    // removed buttons lose their anchors and ToolbarState owns the home button.
    await microtasksFinished();
    assertFalse(app.canShowHelpBubble('kGlicButtonElementId'));
    assertFalse(app.canShowHelpBubble('kToolbarAvatarButtonElementId'));

    browserProxy.fireToolbarStateListener([], createMockToolbarState());
    await app.updateComplete;
    await microtasksFinished();
    assertTrue(app.canShowHelpBubble('kGlicButtonElementId'));
    assertTrue(app.canShowHelpBubble('kToolbarAvatarButtonElementId'));

    window.__webuiToolbarApplyBoundProfile!({
      isProfileEligibleForGlic: false,
      canShowAvatarForProfile: false,
      homeButtonShouldBeShown: true,
    });
    await app.updateComplete;
    await microtasksFinished();
    assertFalse(!!app.shadowRoot.querySelector('#glic-button'));
    assertFalse(app.canShowHelpBubble('kGlicButtonElementId'));
    assertFalse(app.canShowHelpBubble('kToolbarAvatarButtonElementId'));
    assertTrue(app.shadowRoot.querySelector<HTMLElement>('#home')!.hidden);
  });

  test('UnboundAppliesStashedBoundProfile', async () => {
    loadTimeData.overrideValues({
      enableGlicButton: true,
      enableAvatarButton: true,
      enableHomeButton: true,
    });
    document.adoptedStyleSheets = [];
    // The browser stashes the bound state when it binds before this script
    // installs the bind hook.
    window.__webuiToolbarBoundProfile = {
      colorsCss: ':root { --test-stashed-color: rgb(1, 2, 3); }',
      isProfileEligibleForGlic: true,
    };
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: true,
      isFallbackPrewarming: true,
      isNavigationLoading: false,
      isProfileEligibleForGlic: false,
      canShowAvatarForProfile: false,
      isUnbound: true,
    });

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    await app.updateComplete;

    assertEquals(undefined, window.__webuiToolbarBoundProfile);
    assertFalse(app.hasAttribute('awaiting-bind'));
    assertFalse(app.inert);
    assertEquals(1, document.adoptedStyleSheets.length);
    assertEquals(
        'rgb(1, 2, 3)',
        getComputedStyle(document.documentElement)
            .getPropertyValue('--test-stashed-color')
            .trim());
    const glicButton =
        app.shadowRoot.querySelector<GlicButtonElement>('#glic-button')!;
    assertTrue(!!glicButton);
    assertFalse(!!app.shadowRoot.querySelector('#avatar'));

    await browserProxy.toolbarUIHandler.whenCalled('onPageInitialized');
    assertFalse(glicButton.isUpdatePending);
    assertFalse(app.canShowHelpBubble('kGlicButtonElementId'));

    browserProxy.fireToolbarStateListener([], createMockToolbarState());
    await microtasksFinished();
    assertTrue(app.canShowHelpBubble('kGlicButtonElementId'));

    document.body.removeChild(app);
    assertEquals(0, document.adoptedStyleSheets.length);
  });

  test('BoundBeforeCommitAppliesColorsCssWithoutGate', async () => {
    loadTimeData.overrideValues({
      enableGlicButton: true,
      enableAvatarButton: true,
      enableHomeButton: true,
    });
    document.adoptedStyleSheets = [];
    // A window that binds the spare before commit overwrites `initialState`
    // with its bound values, without `isUnbound`.
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: true,
      isFallbackPrewarming: true,
      isNavigationLoading: false,
      backButtonEnabled: false,
      forwardButtonEnabled: false,
      homeButtonShouldBeShown: true,
      isProfileEligibleForGlic: true,
      canShowAvatarForProfile: true,
      colorsCss: ':root { --test-pre-dcl-color: rgb(90, 80, 70); }',
    });

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    await app.updateComplete;

    assertFalse(app.hasAttribute('awaiting-bind'));
    assertFalse(app.inert);
    assertEquals(1, document.adoptedStyleSheets.length);
    assertEquals(
        'rgb(90, 80, 70)',
        getComputedStyle(document.documentElement)
            .getPropertyValue('--test-pre-dcl-color')
            .trim());
    assertTrue(!!app.shadowRoot.querySelector('#glic-button'));
    assertTrue(!!app.shadowRoot.querySelector('#avatar'));

    // Simulate `DidFinishNavigation()` running `kApplyBoundProfileFn` at
    // commit: a page that read the overwritten `initialState` ignores it
    // without leaking `window.__webuiToolbarBoundProfile`.
    const fallbackApply =
        (state: NonNullable<Window['__webuiToolbarBoundProfile']>) => {
          window.__webuiToolbarBoundProfile = state;
        };
    (window.__webuiToolbarApplyBoundProfile ?? fallbackApply)({
      colorsCss: ':root { --test-pre-dcl-color: rgb(1, 2, 3); }',
      isProfileEligibleForGlic: false,
      canShowAvatarForProfile: false,
      homeButtonShouldBeShown: false,
    });
    assertEquals(undefined, window.__webuiToolbarBoundProfile);
    assertEquals(1, document.adoptedStyleSheets.length);
    assertEquals(
        'rgb(90, 80, 70)',
        getComputedStyle(document.documentElement)
            .getPropertyValue('--test-pre-dcl-color')
            .trim());
    assertTrue(!!app.shadowRoot.querySelector('#glic-button'));
    assertTrue(!!app.shadowRoot.querySelector('#avatar'));

    ColorChangeUpdater.forDocument().eventTarget.dispatchEvent(
        new CustomEvent(COLOR_PROVIDER_CHANGED));
    assertEquals(0, document.adoptedStyleSheets.length);

    // Reconnecting after a theme change does not re-apply stale `colorsCss`
    // from `initialState`.
    document.body.removeChild(app);
    document.body.appendChild(app);
    await app.updateComplete;
    assertEquals(0, document.adoptedStyleSheets.length);
    document.body.removeChild(app);

    // Pre-commit bind with no `colorsCss` (`isFallbackPrewarming` only) also
    // clears any pre-connect stashed diff and ignores commit-time sends.
    window.__webuiToolbarBoundProfile = {isProfileEligibleForGlic: false};
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: true,
      isFallbackPrewarming: true,
      isNavigationLoading: false,
      backButtonEnabled: false,
      forwardButtonEnabled: false,
      homeButtonShouldBeShown: false,
      isProfileEligibleForGlic: true,
      canShowAvatarForProfile: false,
    });
    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    await app.updateComplete;

    assertFalse(app.hasAttribute('awaiting-bind'));
    assertFalse(app.inert);
    assertEquals(undefined, window.__webuiToolbarBoundProfile);
    assertTrue(!!app.shadowRoot.querySelector('#glic-button'));
    (window.__webuiToolbarApplyBoundProfile ?? fallbackApply)({});
    assertEquals(undefined, window.__webuiToolbarBoundProfile);
  });

  test('UnboundGateHidesContentUntilBind', async () => {
    // A toolbar that did not start unbound has no gate.
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: false,
    });
    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    await app.updateComplete;
    assertFalse(app.hasAttribute('awaiting-bind'));
    assertFalse(app.inert);
    assertEquals('1', getComputedStyle(app).opacity);
    document.body.removeChild(app);

    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: true,
      isFallbackPrewarming: true,
      isNavigationLoading: false,
      isProfileEligibleForGlic: false,
      canShowAvatarForProfile: false,
      isUnbound: true,
    });
    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    await app.updateComplete;
    assertTrue(app.hasAttribute('awaiting-bind'));
    assertTrue(app.inert);
    assertEquals('0', getComputedStyle(app).opacity);
    // The content is rendered, only hidden.
    assertTrue(!!app.shadowRoot.querySelector('#reload'));

    // A bind message with no differing field still lifts the gate, before the
    // next frame.
    window.__webuiToolbarApplyBoundProfile!({});
    assertFalse(app.hasAttribute('awaiting-bind'));
    assertFalse(app.inert);
    assertEquals('1', getComputedStyle(app).opacity);

    // Reattaching after the bind does not hide the content again.
    document.body.removeChild(app);
    document.body.appendChild(app);
    await app.updateComplete;
    assertFalse(app.hasAttribute('awaiting-bind'));
    assertFalse(app.inert);
  });

  test('UnboundToolbarStateBeforeBindKeepsBoundColorsCss', async () => {
    document.adoptedStyleSheets = [];
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: true,
      isFallbackPrewarming: true,
      isNavigationLoading: false,
      isProfileEligibleForGlic: false,
      canShowAvatarForProfile: false,
      isUnbound: true,
    });
    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    await app.updateComplete;

    // Receiving initial `ToolbarState` while still unbound does not start
    // `ColorChangeUpdater` early or register anchors while `awaiting-bind`, so
    // the bind message's adopted sheet stays until `COLOR_PROVIDER_CHANGED` and
    // anchors register once `awaiting-bind` is lifted.
    browserProxy.fireToolbarStateListener([], createMockToolbarState());
    await microtasksFinished();
    assertTrue(app.hasAttribute('awaiting-bind'));
    assertTrue(app.inert);
    assertFalse(app.canShowHelpBubble('kToolbarBackButtonElementId'));

    window.__webuiToolbarApplyBoundProfile!({
      colorsCss: ':root { --test-late-bind-color: rgb(10, 20, 30); }',
    });
    assertFalse(app.hasAttribute('awaiting-bind'));
    assertFalse(app.inert);
    assertEquals(1, document.adoptedStyleSheets.length);
    await microtasksFinished();
    assertTrue(app.canShowHelpBubble('kToolbarBackButtonElementId'));

    ColorChangeUpdater.forDocument().eventTarget.dispatchEvent(
        new CustomEvent(COLOR_PROVIDER_CHANGED));
    assertEquals(0, document.adoptedStyleSheets.length);
  });

  test('NarrowWindowFallbackPrewarmingOverflowsWithoutCrash', async () => {
    loadTimeData.overrideValues({
      webUIToolbarFullyEnabled: true,
    });
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: true,
      isFallbackPrewarming: true,
    });

    app = document.createElement('toolbar-app');
    app.getAvailableWidth = () => -10;
    document.body.appendChild(app);

    const baseState = createMockToolbarState();
    const state = {
      ...baseState,
      homeControlState: {...baseState.homeControlState, shouldBeShown: true},
      splitTabsControlState: {
        ...baseState.splitTabsControlState,
        shouldBeShown: true,
        menuOpenToken: 0,
      },
    };
    const expectedIds = [
      'kToolbarAvatarButtonElementId',
      'kToolbarSplitTabsToolbarButtonElementId',
      'kToolbarForwardButtonElementId',
      'kToolbarHomeButtonElementId',
    ];

    const verifyLayoutAtRegistration = async () => {
      let overflowHiddenAtRegistration: boolean|undefined;
      let overflowedIdsAtRegistration: Array<string|undefined> = [];
      const origStartTracking = mockManager.startTracking;
      mockManager.startTracking = (element, nativeId, options) => {
        if (nativeId === 'kToolbarOverflowButtonElementId') {
          const overflowButton = app.shadowRoot.querySelector('#overflow')!;
          overflowHiddenAtRegistration = overflowButton.hasAttribute('hidden');
          overflowedIdsAtRegistration = app.getOverflowedMenuItems().map(
              item => item.id.elementIdentifier);
        }
        origStartTracking(element, nativeId, options);
      };
      try {
        browserProxy.fireToolbarStateListener([], state);
        await browserProxy.toolbarUIHandler.whenCalled('onPageInitialized');
      } finally {
        mockManager.startTracking = origStartTracking;
      }

      assertEquals(false, overflowHiddenAtRegistration);
      for (const id of expectedIds) {
        assertTrue(
            overflowedIdsAtRegistration.includes(id),
            `Expected overflow ID ${id}`);
        assertTrue(app.canShowHelpBubble(id), `Expected help bubble ID ${id}`);
      }
      assertTrue(app.canShowHelpBubble('kToolbarOverflowButtonElementId'));
    };

    await verifyLayoutAtRegistration();

    // Disconnecting resets `hasRenderedInitializedTemplate_` so reconnecting
    // and re-rendering the initial template does not crash on re-entrant
    // `layout-now`.
    document.body.removeChild(app);
    await microtasksFinished();
    browserProxy.toolbarUIHandler.resetResolver('onPageInitialized');
    document.body.appendChild(app);
    await verifyLayoutAtRegistration();
  });

  test('MidInitUpdatesStabilizeBeforeOnPageInitialized', async () => {
    loadTimeData.overrideValues({
      webUIToolbarFullyEnabled: true,
      enableGlicButton: true,
      enableHomeButton: true,
    });
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: false,
      isProfileEligibleForGlic: false,
      homeButtonShouldBeShown: false,
      isUnbound: true,
    });

    app = document.createElement('toolbar-app');
    app.getAvailableWidth = () => -10;
    document.body.appendChild(app);
    await app.updateComplete;
    assertEquals(
        0, browserProxy.toolbarUIHandler.getCallCount('onPageInitialized'));

    // Mutate bound profile controls while initializePage_() is awaiting child
    // updates, then deliver ToolbarState while waiting on the new child.
    window.__webuiToolbarApplyBoundProfile!({
      isProfileEligibleForGlic: true,
    });
    await app.updateComplete;
    assertEquals(
        0, browserProxy.toolbarUIHandler.getCallCount('onPageInitialized'));

    const state = createMockToolbarState();
    state.homeControlState.shouldBeShown = true;
    state.locationBarState.lhsChipsState.securityChip.isVisible = false;
    browserProxy.fireToolbarStateListener([], state);
    await browserProxy.toolbarUIHandler.whenCalled('onPageInitialized');

    const glicButton =
        app.shadowRoot.querySelector<GlicButtonElement>('#glic-button')!;
    const homeButton = app.shadowRoot.querySelector<CrLitElement>('#home')!;
    const overflowButton = app.shadowRoot.querySelector('#overflow')!;
    assertTrue(!!glicButton);
    assertFalse(glicButton.isUpdatePending);
    assertFalse(homeButton.isUpdatePending);
    assertFalse(homeButton.hasAttribute('hidden'));
    assertFalse(overflowButton.hasAttribute('hidden'));
    assertTrue(app.getOverflowedMenuItems().some(
        item => item.id.elementIdentifier === 'kToolbarHomeButtonElementId'));
    assertTrue(app.canShowHelpBubble('kGlicButtonElementId'));
    assertTrue(app.canShowHelpBubble('kToolbarHomeButtonElementId'));
  });

  test('PostInitFirstToolbarStateRunsLayoutBeforeRegistration', async () => {
    loadTimeData.overrideValues({
      webUIToolbarFullyEnabled: true,
    });
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: false,
    });

    app = document.createElement('toolbar-app');
    let availableWidth = 0;
    app.getAvailableWidth = () => availableWidth;
    document.body.appendChild(app);
    await browserProxy.toolbarUIHandler.whenCalled('onPageInitialized');

    const overflowButton = app.shadowRoot.querySelector('#overflow')!;
    assertTrue(overflowButton.hasAttribute('hidden'));
    assertEquals(0, startTrackingCalls.length);

    let overflowHiddenAtRegistration: boolean|undefined;
    let overflowedIdsAtRegistration: Array<string|undefined> = [];
    let homePendingAtRegistration: boolean|undefined;
    const origStartTracking = mockManager.startTracking;
    mockManager.startTracking = (element, nativeId, options) => {
      if (nativeId === 'kToolbarOverflowButtonElementId') {
        overflowHiddenAtRegistration = overflowButton.hasAttribute('hidden');
        overflowedIdsAtRegistration =
            app.getOverflowedMenuItems().map(item => item.id.elementIdentifier);
      }
      if (nativeId === 'kToolbarHomeButtonElementId') {
        homePendingAtRegistration = (element as CrLitElement).isUpdatePending;
      }
      origStartTracking(element, nativeId, options);
    };

    try {
      availableWidth = -10;
      const state = createMockToolbarState();
      state.homeControlState.shouldBeShown = true;
      // Hide securityChip so <location-icon> does not emit synchronous
      // 'layout-now' ahead of layoutAndRegisterTrackedElements_().
      state.locationBarState.lhsChipsState.securityChip.isVisible = false;
      browserProxy.fireToolbarStateListener([], {
        ...state,
        splitTabsControlState: {
          ...state.splitTabsControlState,
          shouldBeShown: true,
          menuOpenToken: 0,
        },
      });
      await microtasksFinished();
    } finally {
      mockManager.startTracking = origStartTracking;
    }

    assertEquals(false, overflowHiddenAtRegistration);
    assertEquals(false, homePendingAtRegistration);
    assertTrue(
        overflowedIdsAtRegistration.includes('kToolbarHomeButtonElementId'));
    assertTrue(overflowedIdsAtRegistration.includes(
        'kToolbarSplitTabsToolbarButtonElementId'));
    assertTrue(app.canShowHelpBubble('kToolbarOverflowButtonElementId'));
  });

  test(
      'PostInitUnboundApplyBoundProfileRunsLayoutBeforeRegistration',
      async () => {
        loadTimeData.overrideValues({
          webUIToolbarFullyEnabled: true,
          enableGlicButton: true,
          enableAvatarButton: true,
        });
        browserProxy.setInitialState({
          initialWebUISurfaceSyncEnabled: false,
          isProfileEligibleForGlic: false,
          canShowAvatarForProfile: false,
          isUnbound: true,
        });

        app = document.createElement('toolbar-app');
        let availableWidth = -100;
        app.getAvailableWidth = () => availableWidth;
        document.body.appendChild(app);
        await browserProxy.toolbarUIHandler.whenCalled('onPageInitialized');

        // ToolbarState and layout triggers arriving before applyBoundProfile()
        // skip layout and anchor registration while `awaiting-bind` hides the
        // toolbar (simulating a detached unbound spare with 0px viewport).
        const state = createMockToolbarState();
        state.locationBarState.lhsChipsState.securityChip.isVisible = false;
        browserProxy.fireToolbarStateListener([], state);
        app.dispatchEvent(new Event('request-layout'));
        app.dispatchEvent(new Event('layout-now'));
        await microtasksFinished();
        await new Promise(resolve => requestAnimationFrame(resolve));
        assertTrue(app.hasAttribute('awaiting-bind'));
        assertTrue(
            app.shadowRoot.querySelector('#overflow')!.hasAttribute('hidden'));
        assertDeepEquals([], app.getOverflowedMenuItems());
        assertEquals(
            0,
            startTrackingCalls
                .filter(([el]) => el.getRootNode() === app.shadowRoot)
                .length);

        let overflowHiddenAtAvatar: boolean|undefined;
        let avatarOverflowedAtTracking: boolean|undefined;
        let avatarPendingAtTracking: boolean|undefined;
        let glicPendingAtTracking: boolean|undefined;
        const origStartTracking = mockManager.startTracking;
        mockManager.startTracking = (element, nativeId, options) => {
          if (nativeId === 'kToolbarAvatarButtonElementId') {
            overflowHiddenAtAvatar =
                app.shadowRoot.querySelector('#overflow')!.hasAttribute(
                    'hidden');
            avatarOverflowedAtTracking =
                element.classList.contains('overflow-display-none');
            avatarPendingAtTracking = (element as CrLitElement).isUpdatePending;
          }
          if (nativeId === 'kGlicButtonElementId') {
            glicPendingAtTracking = (element as CrLitElement).isUpdatePending;
          }
          origStartTracking(element, nativeId, options);
        };

        try {
          availableWidth = -10;
          window.__webuiToolbarApplyBoundProfile!({
            isProfileEligibleForGlic: true,
            canShowAvatarForProfile: true,
          });
          await microtasksFinished();
        } finally {
          mockManager.startTracking = origStartTracking;
        }

        assertEquals(false, overflowHiddenAtAvatar);
        assertEquals(true, avatarOverflowedAtTracking);
        assertEquals(false, avatarPendingAtTracking);
        assertEquals(false, glicPendingAtTracking);
        assertTrue(app.canShowHelpBubble('kGlicButtonElementId'));
        assertTrue(app.canShowHelpBubble('kToolbarAvatarButtonElementId'));
      });

  test('PostInitDetachDuringFirstToolbarStateAbortsRegistration', async () => {
    browserProxy.setInitialState({
      initialWebUISurfaceSyncEnabled: false,
    });

    app = document.createElement('toolbar-app');
    document.body.appendChild(app);
    await browserProxy.toolbarUIHandler.whenCalled('onPageInitialized');
    assertEquals(0, startTrackingCalls.length);

    browserProxy.fireToolbarStateListener([], createMockToolbarState());
    await app.updateComplete;
    document.body.removeChild(app);
    await microtasksFinished();

    assertEquals(
        0,
        startTrackingCalls.filter(([el]) => el.getRootNode() === app.shadowRoot)
            .length);
    assertFalse(app.canShowHelpBubble('kToolbarBackButtonElementId'));
  });

  test(
      'LayoutRafDeduplicatesAcrossSyncLayoutAndCancelsOnDisconnect',
      async () => {
        loadTimeData.overrideValues({
          webUIToolbarFullyEnabled: true,
        });
        browserProxy.setInitialState({
          initialWebUISurfaceSyncEnabled: false,
        });

        app = document.createElement('toolbar-app');
        app.getAvailableWidth = () => -10;
        document.body.appendChild(app);
        await browserProxy.toolbarUIHandler.whenCalled('onPageInitialized');
        await new Promise(resolve => requestAnimationFrame(resolve));
        browserProxy.toolbarUIHandler.resetResolver('onPageInitialized');

        let nextRafId = 100;
        const scheduledIds: number[] = [];
        const scheduledCallbacks = new Map<number, FrameRequestCallback>();
        const canceledIds: number[] = [];
        const origRaf = window.requestAnimationFrame;
        const origCancelRaf = window.cancelAnimationFrame;
        window.requestAnimationFrame = (cb: FrameRequestCallback) => {
          const id = ++nextRafId;
          scheduledIds.push(id);
          scheduledCallbacks.set(id, cb);
          return id;
        };
        window.cancelAnimationFrame = (id: number) => {
          canceledIds.push(id);
          scheduledCallbacks.delete(id);
        };

        try {
          const state = createMockToolbarState();
          state.homeControlState.shouldBeShown = true;
          state.locationBarState.lhsChipsState.securityChip.isVisible = false;
          browserProxy.fireToolbarStateListener([], state);
          assertEquals(1, scheduledIds.length);
          const layoutRafId = scheduledIds[0]!;

          await microtasksFinished();
          assertTrue(app.canShowHelpBubble('kToolbarHomeButtonElementId'));

          // Synchronous layoutIfNeeded_() during registration must not clear
          // the pending layout rAF ID, so a resize does not stack another rAF.
          const rafCountBeforeResize = scheduledIds.length;
          window.dispatchEvent(new Event('resize'));
          assertEquals(rafCountBeforeResize, scheduledIds.length);

          document.body.removeChild(app);
          assertDeepEquals([layoutRafId], canceledIds);

          // Reconnecting preserves `hasRenderedInitializedTemplate_` when
          // `isInitialized_` stays true and allows scheduling layout again
          // because disconnect cleared `pendingLayout_`.
          document.body.appendChild(app);
          await browserProxy.toolbarUIHandler.whenCalled('onPageInitialized');
          assertFalse(app.shadowRoot.querySelector('#overflow')!.hasAttribute(
              'hidden'));
          assertEquals(rafCountBeforeResize, scheduledIds.length);

          app.dispatchEvent(new Event('request-layout'));
          assertEquals(rafCountBeforeResize + 1, scheduledIds.length);
          const reconnectRafId = scheduledIds.at(-1)!;
          const reconnectCb = scheduledCallbacks.get(reconnectRafId)!;
          scheduledCallbacks.delete(reconnectRafId);
          reconnectCb(0);
          assertEquals(rafCountBeforeResize + 1, scheduledIds.length);
        } finally {
          window.requestAnimationFrame = origRaf;
          window.cancelAnimationFrame = origCancelRaf;
        }
      });

  test('InitializeSkipsAvailableWidthWhenNotFullyEnabled', async () => {
    loadTimeData.overrideValues({
      webUIToolbarFullyEnabled: false,
    });
    app = document.createElement('toolbar-app');
    let availableWidthReads = 0;
    app.getAvailableWidth = () => {
      availableWidthReads++;
      return 0;
    };
    document.body.appendChild(app);
    await browserProxy.toolbarUIHandler.whenCalled('onPageInitialized');
    assertEquals(0, availableWidthReads);
  });

  // Flushes Lit microtasks and two animation frames so responsive toolbar
  // layout settles before subsequent state updates run.
  async function flushTrackedLayoutFrames(): Promise<void> {
    await microtasksFinished();
    await new Promise(resolve => requestAnimationFrame(resolve));
    await new Promise(resolve => requestAnimationFrame(resolve));
    // Exit the rAF callback so subsequent state updates run between frames,
    // matching Mojo IPC delivery.
    await microtasksFinished();
  }

  // Installs a real TrackedElementManager backed by a no-op proxy, mounts
  // `toolbar-app` at `max-content` width, initializes it with `initialState`,
  // and returns a helper for observing the first tracked visibility update and
  // counting `layoutResponsiveControls()` calls.
  async function mountRealTrackedToolbarApp(
      overrides: {[key: string]: unknown}, initialState: any): Promise<{
    observeTrackedShow: (nativeId: string, trigger: () => void) => Promise<{
      update: TrackedElement,
      widthMatchesWindow: boolean,
      layoutCount: number,
    }>,
  }> {
    loadTimeData.overrideValues({
      enableAppMenuButton: true,
      enableGlicButton: false,
      webUIToolbarFullyEnabled: true,
      ...overrides,
    });

    const noopHandler: TrackedElementHandlerInterface = {
      setManager: () => {},
      trackedElementVisibilityChanged: () => {},
      trackedElementActivated: () => {},
      trackedElementCustomEvent: () => {},
      trackedElementCanHighlightChanged: () => {},
      focusAnchoredDialog: () => Promise.resolve({success: true}),
    };
    TrackedElementProxyImpl.setInstance({
      getHandler: () => noopHandler,
      callbackRouter: new TrackedElementManagerCallbackRouter(),
    });
    TrackedElementManager.setInstance(undefined);
    realTrackedElementManager = TrackedElementManager.getInstance();

    document.body.style.margin = '0';
    document.body.style.overflow = 'hidden';
    app = document.createElement('toolbar-app');
    app.style.width = 'max-content';
    document.body.appendChild(app);

    browserProxy.fireToolbarStateListener(/*iconUpdates=*/[], initialState);
    await new Promise(resolve => requestIdleCallback(resolve));
    await flushTrackedLayoutFrames();
    assertTrue(app.toolbarWidthMatchesWindowWidth());

    return {
      observeTrackedShow: async (nativeId: string, trigger: () => void) => {
        let layoutCount = 0;
        const origLayout = (app as any).layoutResponsiveControls.bind(app);
        (app as any).layoutResponsiveControls = () => {
          layoutCount++;
          origLayout();
        };

        let firstVisible: {update: TrackedElement, widthMatchesWindow: boolean}|
            null = null;
        const target =
            realTrackedElementManager!.getVisibilityEventTarget(nativeId);
        const listener = (e: Event) => {
          const detail = (e as TrackedElementVisibilityChangedEvent).detail;
          if (detail.visible && !firstVisible) {
            firstVisible = {
              update: detail,
              widthMatchesWindow: app.toolbarWidthMatchesWindowWidth(),
            };
          }
        };
        target.addEventListener(
            TRACKED_ELEMENT_VISIBILITY_CHANGED_EVENT, listener);
        try {
          trigger();
          await new Promise(resolve => requestAnimationFrame(resolve));
          await new Promise(resolve => requestAnimationFrame(resolve));
        } finally {
          target.removeEventListener(
              TRACKED_ELEMENT_VISIBILITY_CHANGED_EVENT, listener);
          (app as any).layoutResponsiveControls = origLayout;
        }
        assertTrue(!!firstVisible);
        const result = firstVisible as
            {update: TrackedElement, widthMatchesWindow: boolean};
        return {...result, layoutCount};
      },
    };
  }

  test('PerformanceInterventionButtonLayoutBeforeTrackedBounds', async () => {
    const {observeTrackedShow} = await mountRealTrackedToolbarApp(
        {
          enablePerformanceInterventionButton: true,
          performanceInterventionButtonAccName: 'Performance issue alert',
          performanceInterventionButtonTooltip: 'Performance issue alert',
        },
        {
          ...createMockToolbarState(),
          performanceInterventionControlState: {shouldBeShown: false},
        });

    const perfButton =
        app.shadowRoot.querySelector<HTMLElement>('#performance-intervention')!;
    assertTrue(!!perfButton);
    assertTrue(perfButton.hidden);

    const {update, widthMatchesWindow, layoutCount} = await observeTrackedShow(
        'kToolbarPerformanceInterventionButtonElementId', () => {
          browserProxy.fireToolbarStateListener(/*iconUpdates=*/[], {
            ...createMockToolbarState(),
            performanceInterventionControlState: {shouldBeShown: true},
          });
        });

    assertFalse(perfButton.hidden);
    assertTrue(widthMatchesWindow);
    assertEquals(1, layoutCount);
    assertEquals(perfButton.getBoundingClientRect().x, update.bounds.x);
    assertTrue(update.bounds.width > 0);
  });

  test('OverflowedButtonPreventOverflowLayoutBeforeTrackedBounds', async () => {
    const baseState = createMockToolbarState();
    baseState.backForwardControlState.forwardButtonState.shouldBeShown = false;
    baseState.homeControlState.shouldBeShown = false;
    const {observeTrackedShow} = await mountRealTrackedToolbarApp(
        {
          enableAvatarButton: true,
          enableBatterySaverButton: true,
          omniboxResizingPrioritizationEnabled: true,
          batterySaverButtonAccName: 'Energy Saver',
          batterySaverButtonTooltip: 'Energy Saver',
        },
        {
          ...baseState,
          batterySaverControlState:
              {shouldBeShown: false, preventOverflow: false},
        });

    const locationBar =
        app.shadowRoot.querySelector<HTMLElement>('#location-bar')!;
    const avatarButton = app.shadowRoot.querySelector<HTMLElement>('#avatar')!;
    const batterySaver =
        app.shadowRoot.querySelector<HTMLElement>('#battery-saver')!;
    assertTrue(!!locationBar && !!avatarButton && !!batterySaver);

    // Leave only 15px beyond `LOCATION_BAR_PREFERRED_WIDTH` and the fixed
    // controls: `#location-bar` claims that space first under omnibox
    // prioritization so `#avatar` and `#battery-saver` (each wider than 15px)
    // overflow, while `#location-bar` stays above `LOCATION_BAR_MIN_WIDTH`
    // after absorbing `#overflow` and, once un-overflowed, `#battery-saver`.
    const fixedControlsWidth = app.getBoundingClientRect().width -
        locationBar.getBoundingClientRect().width -
        avatarButton.getBoundingClientRect().width;
    const targetWidth = fixedControlsWidth +
        LocationBarElement.LOCATION_BAR_PREFERRED_WIDTH + 15;
    app.getAvailableWidth = () =>
        targetWidth - app.getBoundingClientRect().width;

    const overflowedState = {
      ...baseState,
      batterySaverControlState: {shouldBeShown: true, preventOverflow: false},
    };
    browserProxy.fireToolbarStateListener(/*iconUpdates=*/[], overflowedState);
    await flushTrackedLayoutFrames();

    assertTrue(batterySaver.classList.contains('overflow-display-none'));
    assertTrue(app.toolbarWidthMatchesWindowWidth());

    const {update, widthMatchesWindow, layoutCount} =
        await observeTrackedShow('kToolbarBatterySaverButtonElementId', () => {
          browserProxy.fireToolbarStateListener(/*iconUpdates=*/[], {
            ...overflowedState,
            batterySaverControlState:
                {shouldBeShown: true, preventOverflow: true},
          });
        });

    assertFalse(batterySaver.classList.contains('overflow-display-none'));
    assertTrue(widthMatchesWindow);
    assertEquals(1, layoutCount);
    assertEquals(batterySaver.getBoundingClientRect().x, update.bounds.x);
    assertTrue(update.bounds.width > 0);
  });

  test('OverflowableButtonUnhideSingleLayoutBeforeTrackedBounds', async () => {
    const baseState = createMockToolbarState();
    const {observeTrackedShow} =
        await mountRealTrackedToolbarApp(/*overrides=*/ {}, {
          ...baseState,
          backForwardControlState: {
            ...baseState.backForwardControlState,
            forwardButtonState: {
              ...baseState.backForwardControlState.forwardButtonState,
              shouldBeShown: false,
            },
          },
        });

    const forwardButton =
        app.shadowRoot.querySelector<HTMLElement>('#forward')!;
    assertTrue(!!forwardButton);
    assertTrue(forwardButton.hidden);

    const {update, widthMatchesWindow, layoutCount} =
        await observeTrackedShow('kToolbarForwardButtonElementId', () => {
          browserProxy.fireToolbarStateListener(/*iconUpdates=*/[], {
            ...baseState,
            backForwardControlState: {
              ...baseState.backForwardControlState,
              forwardButtonState: {
                ...baseState.backForwardControlState.forwardButtonState,
                shouldBeShown: true,
              },
            },
          });
        });

    assertFalse(forwardButton.hidden);
    assertTrue(widthMatchesWindow);
    assertEquals(1, layoutCount);
    assertEquals(forwardButton.getBoundingClientRect().x, update.bounds.x);
    assertTrue(update.bounds.width > 0);
  });

  test('GlicButtonUnhideWithLabelAndSiblingBeforeTrackedBounds', async () => {
    const baseState = createMockToolbarState();
    const {observeTrackedShow} = await mountRealTrackedToolbarApp(
        {
          enableGlicButton: true,
          glicButtonLabel: '',
          glicButtonTooltip: 'Gemini',
          glicButtonTooltipClose: 'Close Gemini',
          glicButtonAccName: 'Gemini',
        },
        {
          ...baseState,
          homeControlState: {
            ...baseState.homeControlState,
            shouldBeShown: false,
          },
          glicButtonState: {
            ...baseState.glicButtonState,
            shouldShow: false,
            nudgeLabel: null,
          },
        });

    const glicButton =
        app.shadowRoot.querySelector<HTMLElement>('#glic-button')!;
    assertTrue(!!glicButton);
    assertTrue(glicButton.hidden);

    // Unhide an earlier sibling (#home) alongside #glic-button with a new
    // label in the same state update to verify layout runs after child
    // label rendering regardless of template mutation order.
    const {update, widthMatchesWindow, layoutCount} =
        await observeTrackedShow('kGlicButtonElementId', () => {
          browserProxy.fireToolbarStateListener(/*iconUpdates=*/[], {
            ...baseState,
            homeControlState: {
              ...baseState.homeControlState,
              shouldBeShown: true,
            },
            glicButtonState: {
              ...baseState.glicButtonState,
              shouldShow: true,
              nudgeLabel: 'Ask Gemini',
            },
          });
        });

    assertFalse(glicButton.hidden);
    assertTrue(glicButton.hasAttribute('has-label'));
    assertTrue(widthMatchesWindow);
    assertEquals(1, layoutCount);
    assertEquals(glicButton.getBoundingClientRect().x, update.bounds.x);
    assertEquals(glicButton.getBoundingClientRect().width, update.bounds.width);
    assertTrue(update.bounds.width > 0);
  });
});

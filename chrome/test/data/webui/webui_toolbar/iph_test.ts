// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';
import {AppMenuIconType, AppMenuSeverity, IconTable, IconType, PinnedToolbarActionEngagedIndicatorStyle} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

suite('IPH', function() {
  // Distinct fake colors so that the normal and IPH colors can be told apart.
  const ICON_COLOR = 'rgb(4, 5, 6)';
  const PROMO_COLOR = 'rgb(1, 2, 3)';
  const RIPPLE_COLOR = 'rgb(7, 8, 9)';
  const APP_MENU_RIPPLE_COLOR = 'rgb(10, 11, 12)';
  const ATTENTION_COLOR = 'rgb(13, 14, 15)';
  const ENGAGED_COLOR = 'rgb(16, 17, 18)';

  const FAKE_COLORS: Record<string, string> = {
    '--color-toolbar-button-icon': ICON_COLOR,
    '--color-toolbar-feature-promo-highlight': PROMO_COLOR,
    '--color-toolbar-ink-drop-ripple': RIPPLE_COLOR,
    '--color-app-menu-chip-ink-drop-ripple': APP_MENU_RIPPLE_COLOR,
    '--color-button-feature-attention-highlight': ATTENTION_COLOR,
    '--color-toolbar-action-item-engaged': ENGAGED_COLOR,
  };

  setup(() => {
    for (const [name, value] of Object.entries(FAKE_COLORS)) {
      document.documentElement.style.setProperty(name, value);
    }
  });

  teardown(() => {
    for (const name of Object.keys(FAKE_COLORS)) {
      document.documentElement.style.removeProperty(name);
    }
  });

  function getIconColor(visualTarget: HTMLElement): string {
    // toolbar-chip-button icons use currentColor.
    return window.getComputedStyle(visualTarget).color;
  }

  type IphElementTagName = 'app-menu-button'|'avatar-button'|
      'back-forward-button'|'home-button'|'media-button'|
      'pinned-toolbar-action'|'reload-button'|'split-tabs-button';

  /**
   * @param expectedIconColor The icon color expected during the IPH, matching
   *     native ToolbarButton::GetForegroundColor() and its overrides. Null if
   *     the icon is only expected not to use the feature promo highlight color.
   * @param expectedPressedColor The pressed (ripple) color expected on top of
   *     the attention color in the pulse, matching the native ink drop ripple.
   */
  async function testIPH<K extends IphElementTagName>(
      tagName: K, setNormalState: (el: HTMLElementTagNameMap[K]) => void,
      expectedIconColor: string|null = PROMO_COLOR,
      expectedPressedColor: string = RIPPLE_COLOR) {
    const el = document.createElement(tagName);
    setNormalState(el);
    document.body.appendChild(el);
    await microtasksFinished();

    let button = el.shadowRoot.querySelector(
        'cr-icon-button, cr-button, toolbar-chip-button')!;
    if (button.tagName === 'TOOLBAR-CHIP-BUTTON') {
      button = button.shadowRoot!.querySelector('#button')!;
    }
    const normalTooltip = button.getAttribute('title') || '';
    assertTrue(
        normalTooltip.length > 0,
        `Button ${tagName} should have a tooltip initially`);
    el.hasHelpBubble = true;
    await microtasksFinished();

    assertEquals(
        '', button.getAttribute('title'),
        `Button ${tagName} should have no tooltip during IPH`);

    el.hasHelpBubble = false;
    await microtasksFinished();

    assertEquals(
        normalTooltip, button.getAttribute('title'),
        `Button ${tagName} should restore tooltip after IPH`);

    const chip = el.shadowRoot.querySelector('toolbar-chip-button');
    const visualTarget =
        el.shadowRoot.querySelector<HTMLElement>('.iph-visual-target') ||
        chip?.shadowRoot.querySelector<HTMLElement>('.iph-visual-target')!;
    assertTrue(
        !!visualTarget, `Button ${tagName} should have an iph-visual-target`);

    assertEquals(
        'none', window.getComputedStyle(visualTarget, '::before').animationName,
        `Button ${tagName} should not pulse when highlight is inactive`);
    assertNotEquals(
        PROMO_COLOR, getIconColor(visualTarget),
        `Button ${tagName} icon should not use the IPH color without an IPH`);

    // Hosts with a toolbar-chip-button put help-anchor-highlight on the chip
    // while hasHelpBubble is set. Other hosts get it from HelpBubbleController
    // on the host itself.
    if (chip) {
      el.hasHelpBubble = true;
    } else {
      el.classList.add('help-anchor-highlight');
    }
    await microtasksFinished();
    if (chip) {
      assertTrue(
          chip.classList.contains('help-anchor-highlight'),
          `Button ${tagName} should highlight its chip during the IPH`);
    }

    const prefersReducedMotion =
        window.matchMedia('(prefers-reduced-motion: reduce)').matches;
    assertEquals(
        'rgba(0, 0, 0, 0)',
        window.getComputedStyle(visualTarget).backgroundColor,
        `Button ${tagName} should suppress its background during the IPH`);
    assertEquals(
        prefersReducedMotion ? 'none' : 'pulse',
        window.getComputedStyle(visualTarget, '::before').animationName,
        `Button ${tagName} should ${
            prefersReducedMotion ? 'suppress pulse' : 'pulse'} when ` +
            'help-anchor-highlight is active');
    assertEquals(
        '1', window.getComputedStyle(visualTarget, '::before').opacity,
        `Button ${tagName} pulse layer should have opacity: 1`);
    assertEquals(
        ATTENTION_COLOR,
        window.getComputedStyle(visualTarget, '::before').backgroundColor,
        `Button ${tagName} pulse should paint the attention color underneath`);
    assertEquals(
        `linear-gradient(${expectedPressedColor})`,
        window.getComputedStyle(visualTarget, '::before').backgroundImage,
        `Button ${tagName} pulse should paint the pressed color on top`);
    if (expectedIconColor) {
      assertEquals(
          expectedIconColor, getIconColor(visualTarget),
          `Button ${tagName} icon should use the expected IPH color`);
    } else {
      assertNotEquals(
          PROMO_COLOR, getIconColor(visualTarget),
          `Button ${tagName} icon should keep its color during the IPH`);
    }

    if (chip) {
      el.hasHelpBubble = false;
    } else {
      el.classList.remove('help-anchor-highlight');
    }
    await microtasksFinished();
    if (chip) {
      assertFalse(
          chip.classList.contains('help-anchor-highlight'),
          `Button ${tagName} should stop highlighting its chip after the IPH`);
    }

    assertNotEquals(
        PROMO_COLOR, getIconColor(visualTarget),
        `Button ${tagName} icon should restore its color after the IPH`);

    el.remove();
  }

  test('BackForwardButton', async () => {
    await testIPH('back-forward-button', (el) => {
      el.direction = 'back';
      el.state = {...el.state, enabled: true, shouldBeShown: true};
    });
  });

  test('ReloadButton', async () => {
    await testIPH('reload-button', (el) => {
      el.state = {
        ...el.state,
        canShowMenu: false,
        isNavigationLoading: false,
        isContextMenuVisible: false,
        doubleClickInterval: {microseconds: 500000n},
      };
    });
  });

  test('HomeButton', async () => {
    await testIPH('home-button', (el) => {
      el.state = {
        ...el.state,
        shouldBeShown: true,
        isContextMenuVisible: false,
      };
    });
  });

  test('MediaButton', async () => {
    await testIPH('media-button', (el) => {
      el.state = {
        ...el.state,
        enabled: true,
        shouldBeShown: true,
        isContextMenuVisible: false,
      };
    });
  });

  test('AvatarButton', async () => {
    // The avatar icon comes from the browser through the icon table, so CSS
    // must not change it. Native only recolors the incognito vector icon for
    // the IPH; profile pictures ignore the IPH color.
    await testIPH('avatar-button', (el) => {
      el.state = {
        ...el.state,
        accessibilityDescription: 'Avatar',
        tooltip: 'Avatar',
        icon: {handleId: 0n},
      };
    }, /*expectedIconColor=*/ null);
  });

  test('SplitTabsButton', async () => {
    await testIPH('split-tabs-button', (el) => {
      el.state = {...el.state, isCurrentTabSplit: false};
    });
  });

  test('SplitTabsButtonEngaged', async () => {
    // Native SplitTabsToolbarButton keeps the engaged color during the IPH.
    await testIPH('split-tabs-button', (el) => {
      el.state = {...el.state, isCurrentTabSplit: true};
    }, ENGAGED_COLOR);
  });

  test('PinnedToolbarAction', async () => {
    // Register an icon with an explicit color, so that the pinned toolbar
    // action sets the icon color inline.
    IconTable.getInstance().applyUpdates([{
      handleId: 1n,
      iconUrlOrName: 'cr:schedule',
      iconType: IconType.kIconSet,
      color: {value: 0xFF123456},
    }]);

    await testIPH('pinned-toolbar-action', (el) => {
      el.state = {
        ...el.state,
        action: 1,
        enabled: true,
        tooltip: 'Pinned Action',
        icon: {handleId: 1n},
      };
    });
  });

  test('PinnedToolbarActionEngaged', async () => {
    // Native PinnedActionToolbarButton keeps the engaged color during the IPH
    // when using the underline indicator style.
    await testIPH('pinned-toolbar-action', (el) => {
      el.state = {
        ...el.state,
        action: 1,
        enabled: true,
        activated: true,
        engagedIndicatorStyle:
            PinnedToolbarActionEngagedIndicatorStyle.kUnderline,
        tooltip: 'Pinned Action',
        icon: {handleId: 0n},
      };
    }, /*expectedIconColor=*/ null);
  });

  test('PinnedToolbarActionEngagedCircleHighlight', async () => {
    // Native PinnedActionToolbarButton::UpdateIcon() only overrides the icon
    // color for kUnderline; kCircleHighlight uses the normal/IPH foreground
    // color.
    await testIPH('pinned-toolbar-action', (el) => {
      el.state = {
        ...el.state,
        action: 1,
        enabled: true,
        activated: true,
        engagedIndicatorStyle:
            PinnedToolbarActionEngagedIndicatorStyle.kCircleHighlight,
        tooltip: 'Pinned Action',
        icon: {handleId: 0n},
      };
    });
  });

  test('AppMenuButton', async () => {
    await testIPH('app-menu-button', (el) => {
      el.state = {
        iconType: AppMenuIconType.kNone,
        severity: AppMenuSeverity.kNone,
        labelText: null,
        accessibilityText: '',
        tooltip: 'App Menu',
        isContextMenuVisible: false,
        windowIsMaximizedOrFullscreen: false,
      };
    });
  });

  test('AppMenuButtonWithLabel', async () => {
    // Native BrowserAppMenuButton keeps the label colors while the label is
    // visible, and uses the app menu chip ripple.
    await testIPH('app-menu-button', (el) => {
      el.state = {
        iconType: AppMenuIconType.kNone,
        severity: AppMenuSeverity.kNone,
        labelText: 'Update',
        accessibilityText: '',
        tooltip: 'App Menu',
        isContextMenuVisible: false,
        windowIsMaximizedOrFullscreen: false,
      };
    }, /*expectedIconColor=*/ null, APP_MENU_RIPPLE_COLOR);
  });
});

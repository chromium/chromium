// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://customize-chrome-side-panel.top-chrome/shared/sp_heading.js';
import 'chrome://resources/cr_components/help_bubble/new_badge.js';
import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_chip/cr_chip.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_elements/cr_page_selector/cr_page_selector.js';
import 'chrome://resources/cr_elements/icons.html.js';
import './appearance.js';
import './cards.js';
import './categories.js';
import './customize_agents/agents.js';
import './customize_toolbar/toolbar.js';
import './footer.js';
import './presets.js';
import './shortcuts.js';
import './themes.js';
import './wallpaper_search/wallpaper_search.js';

import {ColorChangeUpdater} from 'chrome://resources/cr_components/color_change_listener/colors_css_updater.js';
import {HelpBubbleMixinLit} from 'chrome://resources/cr_components/help_bubble/help_bubble_mixin_lit.js';
import type {CrPageSelectorElement} from 'chrome://resources/cr_elements/cr_page_selector/cr_page_selector.js';
import {assert, assertNotReached, assertNotReachedCase} from 'chrome://resources/js/assert.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {getCss} from './app.css.js';
import {getHtml} from './app.html.js';
import type {AppearanceElement} from './appearance.js';
import type {CategoriesElement} from './categories.js';
import type {BackgroundCollection, BrowserProxy, ManagementNoticeState} from './customize_chrome.mojom-webui.js';
import {browserProxyFactory, ChromeWebStoreCategory, ChromeWebStoreCollection, CustomizeChromeSection, NewTabPageType} from './customize_chrome.mojom-webui.js';
import type {ThemesElement} from './themes.js';

const SECTION_TO_SELECTOR = {
  [CustomizeChromeSection.kUnspecified]: '',
  [CustomizeChromeSection.kAppearance]: '#appearance',
  [CustomizeChromeSection.kShortcuts]: '#shortcuts',
  [CustomizeChromeSection.kPresets]: '#presets',
  [CustomizeChromeSection.kModules]: '#modules',
  [CustomizeChromeSection.kFooter]: '#footer',
};

const CHANGE_CHROME_THEME_BUTTON_ELEMENT_ID =
    'CustomizeChromeUI::kChangeChromeThemeButtonElementId';

export enum CustomizeChromePage {
  OVERVIEW = 'overview',
  CATEGORIES = 'categories',
  THEMES = 'themes',
  TOOLBAR = 'toolbar',
  AGENTS = 'agents',
  WALLPAPER_SEARCH = 'wallpaper-search',
}

const AppElementBase = HelpBubbleMixinLit(CrLitElement);

export interface AppElement {
  $: {
    overviewPage: HTMLElement,
    appearanceElement: AppearanceElement,
  };
}

export class AppElement extends AppElementBase {
  static get is() {
    return 'customize-chrome-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      page_: {type: String},
      selectedCollection_: {type: Object},
      attachedTabStateReceived_: {type: Boolean},
      extensionPolicyEnabled_: {type: Boolean},
      newTabPageType_: {type: Number},
      showEditTheme_: {type: Boolean},
      showFooter_: {type: Boolean},
      showFooterForManagedBrowser_: {type: Boolean},

      sidePanelHeaderEnabled_: {
        type: Boolean,
        reflect: true,
      },
    };
  }

  protected accessor page_: CustomizeChromePage = CustomizeChromePage.OVERVIEW;
  protected readonly modulesEnabled_: boolean =
      loadTimeData.getBoolean('modulesEnabled');
  protected accessor selectedCollection_: BackgroundCollection|null = null;
  protected readonly extensionsCardEnabled_: boolean =
      loadTimeData.getBoolean('extensionsCardEnabled');
  private accessor extensionPolicyEnabled_: boolean = false;
  private readonly footerEnabled_: boolean =
      loadTimeData.getBoolean('footerEnabled');
  protected readonly wallpaperSearchEnabled_: boolean =
      loadTimeData.getBoolean('wallpaperSearchEnabled');
  protected readonly widgetPlatformEnabled_: boolean =
      loadTimeData.getBoolean('widgetPlatformEnabled');
  // Wait for the real attached tab type before mounting #presets so non-1P
  // tabs do not trigger WidgetPlatformPageHandler initialization.
  protected accessor attachedTabStateReceived_: boolean = false;
  private accessor newTabPageType_: NewTabPageType =
      NewTabPageType.kFirstPartyWebUI;
  protected accessor showEditTheme_: boolean = true;
  protected accessor showFooter_: boolean = false;
  private accessor showFooterForManagedBrowser_: boolean = false;
  // Reactive only so that it is reflected to the host attribute that app.css
  // keys on.
  protected accessor sidePanelHeaderEnabled_: boolean =
      loadTimeData.getBoolean('sidePanelHeaderEnabled');
  protected readonly toolbarCustomizationEnabled_: boolean =
      loadTimeData.getBoolean('toolbarCustomizationEnabled');
  protected readonly agentsCustomizationEnabled_: boolean =
      loadTimeData.getBoolean('agentsCustomizationEnabled');

  private listenerIds_: number[] = [];
  private apiProxy_: BrowserProxy = browserProxyFactory.getInstance();
  private scrollRequestId_: number = 0;

  override connectedCallback() {
    super.connectedCallback();

    this.listenerIds_ = [
      this.apiProxy_.callbackRouter.scrollToSection.addListener(
          this.onScrollToSection_.bind(this)),
      this.apiProxy_.callbackRouter.attachedTabStateUpdated.addListener(
          this.onAttachedTabStateUpdated_.bind(this)),
      this.apiProxy_.callbackRouter.setThemeEditable.addListener(
          this.onSetThemeEditable_.bind(this)),
      this.apiProxy_.callbackRouter.setFooterSettings.addListener(
          this.onSetFooterSettings_.bind(this)),
    ];

    this.apiProxy_.handler.updateAttachedTabState();
    this.apiProxy_.handler.updateFooterSettings();

    // We wait for load because `scrollIntoView` above requires the page to be
    // laid out.
    window.addEventListener('load', () => {
      this.apiProxy_.handler.updateScrollToSection();
      // Install observer to log extension cards impression.
      const extensionsCardSectionObserver =
          new IntersectionObserver(entries => {
            assert(entries.length >= 1);
            if (entries[0]!.intersectionRatio >= 0.8) {
              extensionsCardSectionObserver.disconnect();
              this.dispatchEvent(
                  new Event('detect-extensions-card-section-impression'));
            }
          }, {
            threshold: 1.0,
          });
      // Start observing if extension cards are scroll into view.
      if (this.shadowRoot.querySelector('#extensions')) {
        extensionsCardSectionObserver.observe(
            this.shadowRoot.querySelector('#extensions')!);
      }
    }, {once: true});
  }

  override disconnectedCallback() {
    super.disconnectedCallback();

    this.scrollRequestId_++;
    for (const id of this.listenerIds_) {
      assert(this.apiProxy_.callbackRouter.removeListener(id));
    }
    this.listenerIds_ = [];
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedPrivateProperties.has('newTabPageType_') ||
        changedPrivateProperties.has('showFooterForManagedBrowser_') ||
        changedPrivateProperties.has('extensionPolicyEnabled_')) {
      this.showFooter_ = this.computeShowFooter_();
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    ColorChangeUpdater.forDocument().start();
    this.registerHelpBubble(
        CHANGE_CHROME_THEME_BUTTON_ELEMENT_ID,
        ['#appearanceElement', '#editThemeButton']);
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (this.sidePanelHeaderEnabled_ && changedPrivateProperties.has('page_')) {
      // All pages share one scrolling container, and the header's back button
      // works while a page is scrolled. Show the next page from its top.
      const container =
          this.shadowRoot.querySelector<HTMLElement>('#container');
      assert(container);
      container.scrollTop = 0;
    }
  }

  private onScrollToSection_(section: CustomizeChromeSection) {
    this.scrollRequestId_++;
    if (section === CustomizeChromeSection.kWallpaperSearch) {
      this.onWallpaperSearchSelect_();
      return;
    }

    if (section === CustomizeChromeSection.kToolbar) {
      this.openToolbarCustomizationPage();
      chrome.metricsPrivate.recordUserAction(
          'Actions.CustomizeToolbarSidePanel' +
          '.OpenedFromOutsideCustomizeChrome');
      return;
    }

    const selector = SECTION_TO_SELECTOR[section];
    this.scrollToOverviewSection_(selector, this.scrollRequestId_);
  }

  private async scrollToOverviewSection_(selector: string, requestId: number) {
    await this.updateComplete;
    if (requestId !== this.scrollRequestId_) {
      return;
    }

    const element = this.shadowRoot.querySelector(selector);
    if (!element) {
      return;
    }

    if (this.page_ !== CustomizeChromePage.OVERVIEW) {
      this.page_ = CustomizeChromePage.OVERVIEW;
      await this.updateComplete;
    }

    const container =
        this.shadowRoot.querySelector<CrPageSelectorElement>('#container');
    assert(container);
    await container.updateComplete;
    element.scrollIntoView({behavior: 'auto'});
  }

  private onAttachedTabStateUpdated_(newTabPageType: NewTabPageType) {
    this.attachedTabStateReceived_ = true;
    if (this.newTabPageType_ !== newTabPageType) {
      this.newTabPageType_ = newTabPageType;

      // Since some pages aren't supported in non first party mode,
      // change the section back to the overview.
      if (!this.isSourceTabFirstPartyNtp_() &&
          !this.pageSupportedOnNonFirstPartyNtps()) {
        this.page_ = CustomizeChromePage.OVERVIEW;
      }
    }
  }

  private onSetThemeEditable_(isThemeEditable: boolean) {
    this.showEditTheme_ = isThemeEditable;
  }

  private onSetFooterSettings_(
      _: boolean, extensionPolicyEnabled: boolean,
      managementNoticeState: ManagementNoticeState) {
    // The footer section should be shown for managed browsers if
    // the management notice is shown or if it is disabled by
    // the user and can be toggled back on.
    this.showFooterForManagedBrowser_ = managementNoticeState.canBeShown;
    this.extensionPolicyEnabled_ = extensionPolicyEnabled;
  }


  private computeShowFooter_(): boolean {
    return this.footerEnabled_ &&
        ((this.extensionPolicyEnabled_ &&
          this.newTabPageType_ === NewTabPageType.kExtension) ||
         this.showFooterForManagedBrowser_);
  }

  protected isSourceTabFirstPartyNtp_(): boolean {
    return this.newTabPageType_ === NewTabPageType.kFirstPartyWebUI;
  }

  protected onCloseClick_() {
    this.apiProxy_.handler.closeSidePanel();
  }

  // Whether the side panel header shows the heading and the back button of
  // the current page, which then hides its own. Only for the subpages that
  // can be reached where there is a side panel header. Keep in sync with
  // `getHeaderTitle_()` and the pages that get `hideHeading`.
  protected headerShowsSubpage_(): boolean {
    return this.page_ === CustomizeChromePage.CATEGORIES ||
        this.page_ === CustomizeChromePage.THEMES;
  }

  protected getHeaderTitle_(): string {
    switch (this.page_) {
      case CustomizeChromePage.CATEGORIES:
        return loadTimeData.getString('categoriesHeader');
      case CustomizeChromePage.THEMES:
        // Unlike the page's own heading, the header always shows a title.
        return this.selectedCollection_?.label ||
            loadTimeData.getString('categoriesHeader');
      case CustomizeChromePage.OVERVIEW:
      case CustomizeChromePage.TOOLBAR:
      case CustomizeChromePage.AGENTS:
      case CustomizeChromePage.WALLPAPER_SEARCH:
        return loadTimeData.getString('title');
      default:
        assertNotReachedCase(this.page_);
    }
  }

  // Focuses the back button of `pageSelector`, which is in the side panel
  // header if there is one.
  private focusOnBackButton_(pageSelector: '#categoriesPage'|'#themesPage') {
    if (this.sidePanelHeaderEnabled_) {
      const backButton =
          this.shadowRoot.querySelector<HTMLElement>('#backButton');
      assert(backButton);
      backButton.focus();
      return;
    }
    const page = this.shadowRoot.querySelector<CategoriesElement|ThemesElement>(
        pageSelector);
    assert(page);
    page.focusOnBackButton();
  }

  protected async onBackClick_() {
    switch (this.page_) {
      case CustomizeChromePage.CATEGORIES:
      case CustomizeChromePage.TOOLBAR:
        this.page_ = CustomizeChromePage.OVERVIEW;
        await this.updateComplete;
        this.$.appearanceElement.focusOnThemeButton();
        break;
      case CustomizeChromePage.AGENTS: {
        this.page_ = CustomizeChromePage.OVERVIEW;
        await this.updateComplete;
        const agentsButton =
            this.shadowRoot.querySelector<HTMLElement>('#agentsButton');
        if (agentsButton) {
          agentsButton.focus();
        } else {
          this.$.appearanceElement.focusOnThemeButton();
        }
        break;
      }
      case CustomizeChromePage.THEMES:
      case CustomizeChromePage.WALLPAPER_SEARCH:
        this.page_ = CustomizeChromePage.CATEGORIES;
        await this.updateComplete;
        this.focusOnBackButton_('#categoriesPage');
        break;
      case CustomizeChromePage.OVERVIEW:
        assertNotReached();
      default:
        assertNotReachedCase(this.page_);
    }
  }

  protected async onEditThemeClick_() {
    this.page_ = CustomizeChromePage.CATEGORIES;
    await this.updateComplete;
    this.focusOnBackButton_('#categoriesPage');
  }

  protected async onCollectionSelect_(
      event: CustomEvent<BackgroundCollection>) {
    this.selectedCollection_ = event.detail;
    this.page_ = CustomizeChromePage.THEMES;
    await this.updateComplete;
    this.focusOnBackButton_('#themesPage');
  }

  protected async onLocalImageUpload_() {
    this.page_ = CustomizeChromePage.OVERVIEW;
    await this.updateComplete;
    this.$.appearanceElement.focusOnThemeButton();
  }

  protected onWallpaperSearchClick_() {
    this.onWallpaperSearchSelect_();
  }

  protected onWallpaperSearchSelect_() {
    this.page_ = CustomizeChromePage.WALLPAPER_SEARCH;
    const page =
        this.shadowRoot.querySelector('customize-chrome-wallpaper-search');
    assert(page);
    page.focusOnBackButton();
  }

  protected onCouponsButtonClick_() {
    this.apiProxy_.handler.openChromeWebStoreCategoryPage(
        ChromeWebStoreCategory.kShopping);
  }

  protected onWritingButtonClick_() {
    this.apiProxy_.handler.openChromeWebStoreCollectionPage(
        ChromeWebStoreCollection.kWritingEssentials);
  }

  protected onProductivityButtonClick_() {
    this.apiProxy_.handler.openChromeWebStoreCategoryPage(
        ChromeWebStoreCategory.kWorkflowPlanning);
  }

  protected onChromeWebStoreLinkClick_(e: Event) {
    if ((e.target as HTMLElement).id !== 'chromeWebstoreLink') {
      // Ignore any clicks that are not directly on the <a> element itself. Note
      // that the <a> element is part of a localized string, which is why the
      // listener is added on the parent DOM node.
      return;
    }

    this.apiProxy_.handler.openChromeWebStoreHomePage();
  }

  protected onToolbarCustomizationButtonClick_() {
    this.openToolbarCustomizationPage();
    chrome.metricsPrivate.recordUserAction(
        'Actions.CustomizeToolbarSidePanel.OpenedFromCustomizeChrome');
  }

  private async openToolbarCustomizationPage() {
    this.page_ = CustomizeChromePage.TOOLBAR;
    const page = this.shadowRoot.querySelector('customize-chrome-toolbar');
    assert(page);
    await this.updateComplete;
    page.focusOnBackButton();
  }

  protected async onAgentsCustomizationButtonClick_() {
    this.page_ = CustomizeChromePage.AGENTS;
    const page = this.shadowRoot.querySelector('customize-chrome-agents');
    assert(page);
    await this.updateComplete;
    page.focusOnBackButton();
  }

  private pageSupportedOnNonFirstPartyNtps() {
    return this.page_ === CustomizeChromePage.TOOLBAR ||
        this.page_ === CustomizeChromePage.AGENTS;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'customize-chrome-app': AppElement;
  }
}

customElements.define(AppElement.is, AppElement);

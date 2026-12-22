// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './read_anything_toolbar.js';
import '/strings.m.js';
import '//read-anything-side-panel.top-chrome/shared/sp_empty_state.js';
import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_toast/cr_toast.js';
import '../read_aloud/ai_feedback_dialog.js';
import '../read_aloud/ai_playback_header.js';
import '../read_aloud/language_toast.js';

import {ColorChangeUpdater} from '//resources/cr_components/color_change_listener/colors_css_updater.js';
import {WebUiListenerMixinLit} from '//resources/cr_elements/web_ui_listener_mixin_lit.js';
import {assert, assertNotReachedCase} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {isRTL} from '//resources/js/util.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';

import {BlockSelectionHighlighter} from '../content/block_selection_highlighter.js';
import type {ContentBrowserProxy} from '../content/content_browser_proxy.js';
import {ContentBrowserProxyImpl} from '../content/content_browser_proxy.js';
import {ContentController, ContentType} from '../content/content_controller.js';
import type {ContentListener, ContentState} from '../content/content_controller.js';
import {LineFocusController} from '../content/line_focus_controller.js';
import type {LineFocusListener} from '../content/line_focus_controller.js';
import {NodeStore} from '../content/node_store.js';
import {LineFocusType} from '../content/read_anything_types.js';
import type {LineFocusMovement, LineFocusStyle} from '../content/read_anything_types.js';
import {SelectionController} from '../content/selection_controller.js';
import {RATE_OPTIONS} from '../menus/rate_menu.js';
import type {AiFeedbackSubmittedDetail} from '../read_aloud/ai_feedback_dialog.js';
import {AiPlaybackController} from '../read_aloud/ai_playback_controller.js';
import type {AiPlaybackListener} from '../read_aloud/ai_playback_controller.js';
import {AiFeedbackState} from '../read_aloud/ai_playback_types.js';
import type {AudioBrowserProxy} from '../read_aloud/audio_browser_proxy.js';
import {AudioBrowserProxyImpl} from '../read_aloud/audio_browser_proxy.js';
import type {LanguageToastElement} from '../read_aloud/language_toast.js';
import type {Segment} from '../read_aloud/read_aloud_types.js';
import {SpeechController} from '../read_aloud/speech_controller.js';
import type {SpeechListener} from '../read_aloud/speech_controller.js';
import {getCurrentSpeechRate} from '../read_aloud/speech_presentation_rules.js';
import {VoiceLanguageController} from '../read_aloud/voice_language_controller.js';
import type {VoiceLanguageListener} from '../read_aloud/voice_language_controller.js';
import {VoiceNotificationManager} from '../read_aloud/voice_notification_manager.js';
import {Colors, HighlightGranularity, LetterSpacing, LineSpacing, ReadAnythingWebUiOwner} from '../read_anything_webui_enums.mojom-webui.js';
import {isDistilledByReadability} from '../shared/common.js';
import {isPlayPauseShortcut} from '../shared/keyboard_util.js';
import {ReadAloudSettingsChange, ReadAnythingSettingsAction, ReadAnythingSettingsChange} from '../shared/metrics_browser_proxy.js';
import {ReadAnythingLogger, TimeFrom} from '../shared/read_anything_logger.js';
import {TextSegmenter} from '../shared/text_segmenter.js';

import {getCss} from './app.css.js';
import {getHtml} from './app.html.js';
import {AppStyleUpdater} from './app_style_updater.js';
import type {ReadAnythingToolbarElement} from './read_anything_toolbar.js';
import type {VisualBrowserProxy} from './visual_browser_proxy.js';
import {VisualBrowserProxyImpl} from './visual_browser_proxy.js';

const AppElementBase = WebUiListenerMixinLit(CrLitElement);

export interface AppElement {
  $: {
    toolbar: ReadAnythingToolbarElement,
    appFlexParent: HTMLElement,
    containerParent: HTMLElement,
    container: HTMLElement,
    languageToast: LanguageToastElement,
    containerScroller: HTMLElement,
    lineFocus: HTMLElement,
    settingsOverlay: HTMLElement,
  };
}

export class AppElement extends AppElementBase implements SpeechListener,
                                                          VoiceLanguageListener,
                                                          ContentListener,
                                                          LineFocusListener,
                                                          AiPlaybackListener {
  static get is() {
    return 'read-anything-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      isSpeechActive_: {type: Boolean},
      isAudioCurrentlyPlaying_: {type: Boolean},
      enabledLangs_: {type: Array},
      theme_: {type: Number},
      lineSpacing_: {type: Number},
      letterSpacing_: {type: Number},
      font_: {type: String},
      fontSize_: {type: Number},
      speechRate_: {type: Number},
      highlightGranularity_: {type: Number},
      linksEnabled_: {type: Boolean},
      imagesEnabled_: {type: Boolean},
      selectedVoice_: {type: Object},
      availableVoices_: {type: Array},
      previewVoicePlaying_: {type: Object},
      localeToDisplayName_: {type: Object},
      contentState_: {type: Object},
      speechEngineLoaded_: {type: Boolean},
      willDrawAgainSoon_: {type: Boolean},
      pageLanguage_: {type: String},
      webUiOwner_: {type: Number},
      lineFocusStyle_: {type: Object},
      lineFocusEnabled_: {type: Boolean},
      lineFocusMovement_: {type: Number},
      hasValidSelection_: {type: Boolean},
      isReadAnythingPinned_: {type: Boolean},
      canTranslate_: {type: Boolean},
      isHidingContentForTranslation_: {type: Boolean},
      isAiPlaybackActive_: {type: Boolean},
      aiFeedbackState_: {type: String},
      showAiFeedbackDialog_: {type: Boolean},
    };
  }

  private startTime_ = Date.now();

  protected accessor contentState_: ContentState;
  protected accessor lineFocusStyle_: LineFocusStyle|null = null;
  protected accessor lineFocusEnabled_: boolean = false;
  protected accessor lineFocusMovement_: LineFocusMovement|null = null;

  protected accessor hasValidSelection_: boolean = false;
  protected accessor isReadAnythingPinned_: boolean = false;
  protected accessor canTranslate_: boolean = false;
  protected accessor isAiPlaybackActive_: boolean = false;
  protected accessor aiFeedbackState_: AiFeedbackState = AiFeedbackState.NONE;
  protected accessor showAiFeedbackDialog_: boolean = false;
  protected readonly isAiPlaybackUiEnabled_: boolean;
  private isReadAnythingImprovedUiEnabled_: boolean = false;

  // Mirrors ContentController.isHidingContentForTranslation(): content is
  // drawn (so it can be translated) but kept behind the loading screen, and
  // `contentState_` is LOADING, until the translation is shown or fails.
  protected accessor isHidingContentForTranslation_: boolean = false;

  // If the speech engine is considered "loaded." If it is, we should display
  // the play / pause buttons normally. Otherwise, we should disable the
  // Read Aloud controls until the engine has loaded in order to provide
  // visual feedback that a voice is about to be spoken.
  private accessor speechEngineLoaded_: boolean = true;

  // Sometimes distillations are queued up while distillation is happening so
  // when the current distillation finishes, we re-distill immediately. In that
  // case we shouldn't allow playing speech until the next distillation to avoid
  // resetting speech right after starting it.
  private accessor willDrawAgainSoon_: boolean = false;

  protected accessor selectedVoice_: SpeechSynthesisVoice|null = null;
  // The set of languages currently enabled for use by Read Aloud. This
  // includes user-enabled languages and auto-downloaded languages. The former
  // are stored in preferences. The latter are not.
  protected accessor enabledLangs_: string[] = [];

  // All possible available voices for the current speech engine.
  protected accessor availableVoices_: SpeechSynthesisVoice[] = [];
  // If a preview is playing, this is set to the voice the preview is playing.
  // Otherwise, this is null.
  protected accessor previewVoicePlaying_: SpeechSynthesisVoice|null = null;

  protected accessor localeToDisplayName_: {[locale: string]: string} = {};
  protected accessor pageLanguage_: string = '';

  private notificationManager_ = VoiceNotificationManager.getInstance();
  private logger_: ReadAnythingLogger = ReadAnythingLogger.getInstance();
  private styleUpdater_: AppStyleUpdater;
  private nodeStore_: NodeStore = NodeStore.getInstance();
  private playOnOpen_: boolean = false;
  private voiceLanguageController_: VoiceLanguageController =
      VoiceLanguageController.getInstance();
  private speechController_: SpeechController = SpeechController.getInstance();
  private contentController_: ContentController =
      ContentController.getInstance();
  private contentBrowserProxy_: ContentBrowserProxy =
      ContentBrowserProxyImpl.getInstance();
  private visualBrowserProxy_: VisualBrowserProxy =
      VisualBrowserProxyImpl.getInstance();
  private audioBrowserProxy_: AudioBrowserProxy =
      AudioBrowserProxyImpl.getInstance();
  private selectionController_: SelectionController =
      SelectionController.getInstance();
  private blockSelectionHighlighter_: BlockSelectionHighlighter =
      BlockSelectionHighlighter.getInstance();
  private lineFocusController_: LineFocusController =
      LineFocusController.getInstance();
  private aiPlaybackController_: AiPlaybackController =
      AiPlaybackController.getInstance();
  // Animation frame handle for scheduling text block extraction after DOM
  // layout. Tracked so rapid consecutive calls to updateContent can cancel
  // pending frames to avoid desynchronizing text node mapping with the AXTree.
  private renderedTextBlocksAnimationFrameHandle_: number|null = null;
  // Coalesces text location updates (e.g. from many image decodes) to at most
  // one per animation frame.
  private textLocationsAnimationFrameHandle_: number|null = null;
  // Records a UMA sample when printing starts from the immersive overlay.
  private onBeforePrint_ = () => {
    if (this.isImmersiveMode()) {
      this.logger_.logImmersivePrintInitiated();
    }
  };

  // Current user settings, mirrored from the browser proxies by
  // syncSettings_() and passed down to the toolbar.
  protected accessor theme_: Colors = Colors.kDefault;
  protected accessor lineSpacing_: LineSpacing = LineSpacing.kLoose;
  protected accessor letterSpacing_: LetterSpacing = LetterSpacing.kStandard;
  protected accessor font_: string = '';
  protected accessor fontSize_: number = 0;
  protected accessor speechRate_: number = 1;
  protected accessor highlightGranularity_: HighlightGranularity =
      HighlightGranularity.kOn;
  protected accessor linksEnabled_: boolean = false;
  protected accessor imagesEnabled_: boolean = false;

  protected accessor isSpeechActive_: boolean = false;
  protected accessor isAudioCurrentlyPlaying_: boolean = false;

  protected accessor webUiOwner_: ReadAnythingWebUiOwner|null = null;

  isImmersiveMode(): boolean {
    return this.webUiOwner_ === ReadAnythingWebUiOwner.kImmersiveOverlay;
  }

  constructor() {
    super();
    this.logger_.logTimeFrom(TimeFrom.APP, this.startTime_, Date.now());
    this.styleUpdater_ = new AppStyleUpdater(this);
    this.nodeStore_.clear();
    ColorChangeUpdater.forDocument().start();
    // Assigned directly rather than through syncContentState_() so TypeScript
    // sees the definite assignment.
    this.contentState_ = this.contentController_.getState();
    this.isHidingContentForTranslation_ =
        this.contentController_.isHidingContentForTranslation();
    this.isReadAnythingImprovedUiEnabled_ =
        this.visualBrowserProxy_.isReadAnythingImprovedUiEnabled();
    this.isAiPlaybackUiEnabled_ = this.aiPlaybackController_.isEnabled();
    this.onAiPlaybackStateChange();
  }

  override connectedCallback() {
    super.connectedCallback();

    // onConnected should always be called first in connectedCallback to ensure
    // onConnected is not blocked on anything else during WebUI setup.
    this.contentBrowserProxy_.onConnected();

    // Push ShowUI() callback to the event queue to allow deferred rendering
    // to take place.
    setTimeout(() => this.visualBrowserProxy_.shouldShowUi(), 0);
    this.styleUpdater_.setMaxLineWidth();
    window.addEventListener('resize', this.onWindowResize_.bind(this));
    window.addEventListener('beforeprint', this.onBeforePrint_);
    this.$.containerScroller.addEventListener('mousemove', mouseEvent => {
      this.lineFocusController_.onMouseMove(mouseEvent.clientY);
    });
    this.$.toolbar.addEventListener('mousemove', mouseEvent => {
      this.lineFocusController_.onMouseMoveInToolbar(mouseEvent.clientY);
    });
    this.$.settingsOverlay.addEventListener('mousemove', mouseEvent => {
      this.lineFocusController_.onMouseMoveInToolbar(mouseEvent.clientY);
    });
    this.lineFocusController_.addListener(this);

    this.contentController_.addListener(this);
    this.speechController_.addListener(this);
    this.voiceLanguageController_.addListener(this);
    this.aiPlaybackController_.addListener(this);
    this.onAiPlaybackStateChange();
    this.notificationManager_.addListener(this.$.languageToast);

    // Clear state. We don't do this in disconnectedCallback because that's
    // not always reliabled called.
    this.nodeStore_.clear();
    this.showLoading();

    this.syncSettings_();

    this.visualBrowserProxy_.sendPinStateRequest();

    document.onselectionchange = () => {
      // When Read Aloud is playing, user-selection is disabled on the Read
      // Anything panel, so don't attempt to update selection, as this can
      // end up clearing selection in the main part of the browser.
      if (!this.contentController_.hasContent() ||
          this.speechController_.isSpeechActive()) {
        return;
      }

      const selection = this.getSelection();
      this.selectionController_.onSelectionChange(selection, this.$.container);
      const position = this.selectionController_.hasSelection() ?
          this.selectionController_.getCurrentSelectionStart() :
          null;
      this.speechController_.onSelectionChange(position);
      this.contentController_.onSelectionChange(this.shadowRoot);
      if (this.lineFocusController_.isEnabled() &&
          this.visualBrowserProxy_.isCaretBrowsingEnabled()) {
        this.lineFocusController_.onCaretChange(
            this.selectionController_.getCaretRect(
                selection, this.$.container));
      }
    };

    // Pass copy commands to main page. Copy commands will not work if they are
    // disabled on the main page.
    document.oncopy = () => {
      this.contentBrowserProxy_.onCopy();
      return false;
    };

    document.onkeydown = this.onKeyDown_.bind(this);

    this.contentBrowserProxy_.onAnchorsReadyForReadability.addListener(
        this.onReadabilityAnchorsReady_.bind(this));
    this.contentBrowserProxy_.onMainFrameSameDocumentNavigation.addListener(
        this.onMainFrameSameDocumentNavigation_.bind(this));
    this.contentBrowserProxy_.onRenderedTextMappingReady.addListener(
        this.onRenderedTextMappingReady_.bind(this));
    this.contentBrowserProxy_.updateImages.addListener(
        this.updateImages_.bind(this));
    this.contentBrowserProxy_.updateLinks.addListener(
        this.updateLinks_.bind(this));
    this.contentBrowserProxy_.updateSelection.addListener(() => {
      this.selectionController_.updateSelection(
          this.getSelection(), this.$.container);
    });
    this.contentBrowserProxy_.onTranslationStateChanged.addListener(() => {
      this.selectionController_.onTranslationStateChanged(
          this.getSelection(), this.$.container);
    });
    this.contentBrowserProxy_.onCanTranslateChanged.addListener(
        (canTranslate: boolean) => {
          this.canTranslate_ = canTranslate;
        });
    this.contentBrowserProxy_.updateContent.addListener(
        this.updateContent.bind(this));
    this.contentBrowserProxy_.showLoading.addListener(
        this.showLoading.bind(this));
    this.visualBrowserProxy_.onPinStateReceived.addListener(
        (pinState: boolean) => {
          this.isReadAnythingPinned_ = pinState;
        });
    this.visualBrowserProxy_.onWebUiOwnerReceived.addListener(
        this.onWebUiOwnerReceived_.bind(this));
    this.visualBrowserProxy_.onTabTitleChanged.addListener(
        this.updateDocumentTitle_.bind(this));
    this.visualBrowserProxy_.restoreSettingsFromPrefs.addListener(
        this.restoreSettingsFromPrefs_.bind(this));
    this.audioBrowserProxy_.languageChanged.addListener(
        this.languageChanged.bind(this));
    this.audioBrowserProxy_.setPlayOnOpen.addListener(
        this.setPlayOnOpen.bind(this));

    if (this.visualBrowserProxy_.isReadAnythingImprovedUiEnabled() &&
        this.visualBrowserProxy_.isReadAnythingTranslationEnabled()) {
      this.contentBrowserProxy_.requestCanTranslate();
    }
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    // Even though disconnectedCallback isn't always called reliably in prod,
    // it is called in tests, and the speech extension timeout can cause
    // flakiness.
    this.voiceLanguageController_.stopWaitingForSpeechExtension();
    this.aiPlaybackController_.removeListener(this);
    this.cancelRenderedTextBlocksAnimationFrame_();
    this.cancelTextLocationsAnimationFrame_();
    window.removeEventListener('beforeprint', this.onBeforePrint_);
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    if (this.playOnOpen_ && this.computeIsReadAloudPlayable()) {
      if (!this.speechController_.isSpeechActive()) {
        this.speechController_.onPlayPauseToggle(this.$.container);
      }
      this.playOnOpen_ = false;
    }
    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    const previousAiPlayback =
        changedPrivateProperties.get('isAiPlaybackActive_');
    if (previousAiPlayback !== undefined &&
        previousAiPlayback !== this.isAiPlaybackActive_ && this.isConnected &&
        this.computeHasContent()) {
      // Re-measure line focus after Lit toggles <ai-playback-header> hidden.
      this.onTextLocationsChange_();
    }
  }

  setPlayOnOpen(playOnOpen: boolean) {
    if (this.isReadAnythingImprovedUiEnabled_) {
      this.playOnOpen_ = playOnOpen;
      this.requestUpdate();
    }
  }

  private syncContentState_() {
    this.contentState_ = this.contentController_.getState();
    this.isHidingContentForTranslation_ =
        this.contentController_.isHidingContentForTranslation();
  }

  private onWindowResize_() {
    this.scheduleTextLocationsChange_();
  }

  protected onSettingsOpened_() {
    if (this.$.settingsOverlay) {
      this.$.settingsOverlay.style.display = 'block';
    }
    if (this.visualBrowserProxy_.isReadAnythingImprovedUiEnabled() &&
        this.visualBrowserProxy_.isReadAnythingTranslationEnabled()) {
      this.contentBrowserProxy_.requestCanTranslate();
    }
  }

  protected onSettingsClosed_() {
    this.lineFocusController_.onAllMenusClose();
    if (this.$.settingsOverlay) {
      this.$.settingsOverlay.style.display = 'none';
    }
  }

  protected onContainerScroll_() {
    this.selectionController_.onScroll();
    this.speechController_.onScroll();
    // Add fading effect to Immersive Mode text when scrolling.
    const fontSize = Number.parseInt(window.getComputedStyle(this.$.container)
                                         .getPropertyValue('font-size'));
    // Add fade to scroller after the first line of text to avoid fading the
    // top of the text.
    this.$.containerScroller.scrollTop > fontSize ?
        this.$.containerScroller.classList.add('fade') :
        this.$.containerScroller.classList.remove('fade');
    this.lineFocusController_.onScroll();
  }

  protected onContainerScrollend_() {
    this.nodeStore_.estimateWordsSeenWithDelay();
    this.lineFocusController_.onScrollEnd(this.$.containerScroller.scrollTop);
  }

  showLoading() {
    this.cancelRenderedTextBlocksAnimationFrame_();
    this.cancelTextLocationsAnimationFrame_();
    this.contentController_.setState(ContentType.LOADING);
    this.speechController_.resetForNewContent();
  }

  updateContent() {
    this.willDrawAgainSoon_ = this.contentBrowserProxy_.requiresDistillation();
    this.hasValidSelection_ = this.contentBrowserProxy_.hasValidSelection();

    // Remove all children from container. Use `replaceChildren` rather than
    // setting `innerHTML = ''` in order to remove all listeners, too.
    this.$.container.replaceChildren();
    // The highlighted blocks, if any, were just removed.
    this.blockSelectionHighlighter_.clear();
    const newRoot = this.contentController_.updateContent();
    if (newRoot) {
      this.$.container.appendChild(newRoot);
    }

    // Wait for the next animation frame to ensure the DOM is visible and then
    // send rendered text blocks to the controller so that it can map the
    // rendered text to the AXTree.
    this.cancelRenderedTextBlocksAnimationFrame_();
    this.renderedTextBlocksAnimationFrameHandle_ = requestAnimationFrame(() => {
      this.renderedTextBlocksAnimationFrameHandle_ = null;
      this.onRenderedTextBlocksAvailable_();
    });

    const wordCountContainer =
        isDistilledByReadability() ? this.$.container : newRoot;
    if (!this.willDrawAgainSoon_) {
      const wordCount = (wordCountContainer && wordCountContainer.textContent) ?
          TextSegmenter.getInstance().getWordCount(
              wordCountContainer.textContent) :
          0;
      this.contentBrowserProxy_.onDistilled(wordCount);
      if (wordCountContainer && wordCountContainer instanceof Element) {
        this.logger_.logDistilledPageStructure(wordCountContainer);
      }
    }
  }

  getSelection(): Selection|null {
    assert(this.shadowRoot, 'no shadow root');
    return this.shadowRoot.getSelection();
  }

  protected onLinksToggle_() {
    this.visualBrowserProxy_.onLinksEnabledToggled();
    this.logger_.logTextSettingsChange(
        ReadAnythingSettingsChange.LINKS_ENABLED_CHANGE);
    this.syncSettings_();
    this.updateLinks_();
  }

  private updateLinks_() {
    this.contentController_.updateLinks(this.shadowRoot);
  }

  protected onImagesToggle_() {
    this.visualBrowserProxy_.onImagesEnabledToggled();
    this.logger_.logTextSettingsChange(
        ReadAnythingSettingsChange.IMAGES_ENABLED_CHANGE);
    this.syncSettings_();
    // Toggling the images toggle may mean that reading mode is going from
    // no content to content or from content to no content (e.g. on pages
    // with no text outside of image captions), so recompute if there's
    // distillable content each time Images are toggled.
    if (!this.computeIsContentDrawn_()) {
      this.updateContent();
    } else {
      this.onImagesVisibilityChanged_();
    }
  }

  private onImagesVisibilityChanged_() {
    this.contentController_.onImagesVisibilityChanged(
        this.$.container, this.shadowRoot);
  }

  private updateImages_() {
    this.contentController_.updateImages(this.shadowRoot);
  }

  private onMainFrameSameDocumentNavigation_(url: string) {
    assert(this.shadowRoot);
    this.contentController_.scrollToAnchor(url, this.shadowRoot);
  }

  private onRenderedTextMappingReady_() {
    this.contentController_.onRenderedTextMappingReady();
    this.selectionController_.updateSelection(
        this.getSelection(), this.$.container);
  }

  private cancelRenderedTextBlocksAnimationFrame_() {
    if (this.renderedTextBlocksAnimationFrameHandle_ !== null) {
      cancelAnimationFrame(this.renderedTextBlocksAnimationFrameHandle_);
      this.renderedTextBlocksAnimationFrameHandle_ = null;
    }
  }

  private scheduleTextLocationsChange_() {
    if (this.textLocationsAnimationFrameHandle_ !== null) {
      return;
    }
    this.textLocationsAnimationFrameHandle_ = requestAnimationFrame(() => {
      this.textLocationsAnimationFrameHandle_ = null;
      this.onTextLocationsChange_();
    });
  }

  private cancelTextLocationsAnimationFrame_() {
    if (this.textLocationsAnimationFrameHandle_ !== null) {
      cancelAnimationFrame(this.textLocationsAnimationFrameHandle_);
      this.textLocationsAnimationFrameHandle_ = null;
    }
  }

  private onRenderedTextBlocksAvailable_() {
    this.contentController_.onRenderedTextBlocksAvailable(this.$.container);
  }

  private onWebUiOwnerReceived_(webUiOwner: ReadAnythingWebUiOwner) {
    this.webUiOwner_ = webUiOwner;
    if (webUiOwner === ReadAnythingWebUiOwner.kController) {
      this.aiPlaybackController_.closeFeedbackDialog(
          /*isUserInitiated=*/ false);
    }
  }

  private updateDocumentTitle_() {
    const tabTitle = this.visualBrowserProxy_.getTabTitle();
    document.title = tabTitle ?
        loadTimeData.getStringF('readAnythingPageTitle', tabTitle) :
        loadTimeData.getString('readAnythingTabTitle');
  }

  protected onLanguageMenuOpen_() {
    this.notificationManager_.removeListener(this.$.languageToast);
  }

  protected onLanguageMenuClose_() {
    this.notificationManager_.addListener(this.$.languageToast);
  }

  protected onPreviewVoice_(
      event: CustomEvent<{previewVoice: SpeechSynthesisVoice}>) {
    event.preventDefault();
    event.stopPropagation();

    this.speechController_.previewVoice(event.detail.previewVoice);
  }

  protected onVoiceMenuOpen_(event: CustomEvent<void>) {
    event.preventDefault();
    event.stopPropagation();
    this.speechController_.onVoiceMenuOpen();
  }

  protected onVoiceMenuClose_(event: CustomEvent<void>) {
    event.preventDefault();
    event.stopPropagation();
    this.speechController_.onVoiceMenuClose();
  }

  protected onPlayPauseClick_() {
    this.speechController_.onPlayPauseToggle(this.$.container);
  }

  ///////////////////////// LineFocusListener methods //////////////////////////
  onLineFocusVisualPositionChange(
      newTop: number, newHeight: number, newFocalPoint: number): void {
    this.styleUpdater_.setLineFocusPos(newTop, newHeight);
    this.speechController_.onLineFocusVisualMove(newFocalPoint);
  }

  onLineFocusContentPositionChange(
      newTop: number, newHeight: number, newFocalPoint: number): void {
    this.styleUpdater_.setLineFocusPos(newTop, newHeight);
    this.speechController_.onLineFocusContentMove(newFocalPoint);
  }

  onNeedScrollForLineFocus(scrollDiff: number, instant: boolean = false): void {
    const top = this.$.containerScroller.scrollTop + scrollDiff;
    this.$.containerScroller.scrollTo(
        {top, behavior: instant ? 'instant' : 'smooth'});
  }

  onNeedScrollToTop(): void {
    if (this.$.containerScroller.scrollTop === 0) {
      return;
    }

    this.$.containerScroller.scrollTo({top: 0, behavior: 'smooth'});
  }

  onLineFocusModesChanged(): void {
    this.updateLineFocusState_();
    this.lineFocusMovement_ =
        this.lineFocusController_.getCurrentLineFocusMovement();
    this.requestUpdate();
  }

  onScrollBufferForLineFocusChange(needsBuffer: boolean): void {
    const oldPadding = this.styleUpdater_.getPaddingForLineFocus();
    const newPadding =
        needsBuffer ? Math.floor(this.$.containerScroller.offsetHeight / 2) : 0;
    if (oldPadding !== newPadding) {
      this.styleUpdater_.setPaddingForLineFocus(newPadding);
      const paddingDiff = newPadding - oldPadding;
      // Maintain the same scroll position even after adding or removing padding
      // by scrolling by the difference in padding.
      this.$.containerScroller.scrollBy(
          {top: paddingDiff, behavior: 'instant'});
    }
  }
  /////////////////////// end LineFocusListener methods ////////////////////////

  onContentStateChange(): void {
    this.syncContentState_();
    if (!this.computeHasContent()) {
      this.aiPlaybackController_.reset();
      this.cancelTextLocationsAnimationFrame_();
    }
    const lineFocusTypeForStyling =
        (this.contentState_.type === ContentType.HAS_CONTENT) ?
        this.lineFocusController_.getCurrentLineFocusType() :
        LineFocusType.NONE;
    this.styleUpdater_.setLineFocusStyle(lineFocusTypeForStyling);
  }

  onNewPageDrawn(): void {
    this.$.containerScroller.scrollTop = 0;
  }

  onContentChange(): void {
    this.scheduleTextLocationsChange_();
  }

  onPlayingFromSelection(): void {
    // Clear the selection so we don't keep trying to play from the same
    // selection every time they press play.
    this.getSelection()?.removeAllRanges();
    // Selection changes are ignored while Read Aloud is playing, so clear the
    // selected blocks' highlight here too.
    this.blockSelectionHighlighter_.clear();
  }

  onWordBoundary(segments: Segment[]): void {
    this.lineFocusController_.onWordBoundary(segments);
  }

  onIsSpeechActiveChange(): void {
    this.isSpeechActive_ = this.speechController_.isSpeechActive();
    if (this.visualBrowserProxy_.isLinksEnabled() &&
        !this.speechController_.isTemporaryPause()) {
      this.updateLinks_();
    }
  }

  onIsAudioCurrentlyPlayingChange(): void {
    this.isAudioCurrentlyPlaying_ =
        this.speechController_.isAudioCurrentlyPlaying();
  }

  onEngineStateChange(): void {
    this.speechEngineLoaded_ = this.speechController_.isEngineLoaded();
  }

  onPreviewVoicePlaying(): void {
    this.previewVoicePlaying_ = this.speechController_.getPreviewVoicePlaying();
  }

  onEnabledLangsChange(): void {
    this.enabledLangs_ = this.voiceLanguageController_.getEnabledLangs();
  }

  onAvailableVoicesChange(): void {
    this.availableVoices_ = this.voiceLanguageController_.getAvailableVoices();
    this.localeToDisplayName_ =
        this.voiceLanguageController_.getDisplayNamesForLocaleCodes();
  }

  onCurrentVoiceChange(): void {
    this.selectedVoice_ = this.voiceLanguageController_.getCurrentVoice();
    this.speechController_.onSpeechSettingsChange();
  }

  protected onNextGranularityClick_() {
    this.speechController_.onNextGranularityClick();
  }

  protected onPreviousGranularityClick_() {
    this.speechController_.onPreviousGranularityClick();
  }

  protected onSelectVoice_(
      event: CustomEvent<{selectedVoice: SpeechSynthesisVoice}>) {
    event.preventDefault();
    event.stopPropagation();
    this.speechController_.onVoiceSelected(event.detail.selectedVoice);
  }

  protected onSelectCandidateVoice_(
      event: CustomEvent<{candidateVoice: SpeechSynthesisVoice}>) {
    event.preventDefault();
    event.stopPropagation();
    if (!this.visualBrowserProxy_.isReadAnythingImprovedUiEnabled()) {
      return;
    }
    this.speechController_.onCandidateVoiceSelected(
        event.detail.candidateVoice);
  }

  protected onVoiceLanguageToggle_(event: CustomEvent<{language: string}>) {
    event.preventDefault();
    event.stopPropagation();
    this.logger_.logSpeechSettingsChange(
        ReadAloudSettingsChange.LANGUAGE_TOGGLE);
    this.voiceLanguageController_.onLanguageToggle(event.detail.language);
  }

  protected onVoiceLanguageSelected_(event: CustomEvent<{language: string}>) {
    event.preventDefault();
    event.stopPropagation();
    this.logger_.logSpeechSettingsChange(ReadAloudSettingsChange.ACCENT_CHANGE);
    this.voiceLanguageController_.onLanguageSelected(event.detail.language);
  }

  private onReadabilityAnchorsReady_() {
    if (this.contentBrowserProxy_.isReadabilityEnabled()) {
      this.contentController_.updateAnchorsForReadability(this.shadowRoot);
    }
  }

  // Reads every setting back from the browser proxies. Called after any
  // settings write so the props passed to the toolbar stay current.
  private syncSettings_() {
    this.theme_ = this.visualBrowserProxy_.getColorTheme();
    this.lineSpacing_ = this.visualBrowserProxy_.getLineSpacing();
    this.letterSpacing_ = this.visualBrowserProxy_.getLetterSpacing();
    this.font_ = this.visualBrowserProxy_.getFontName();
    this.fontSize_ = this.visualBrowserProxy_.getFontSize();
    this.speechRate_ = getCurrentSpeechRate();
    this.highlightGranularity_ =
        this.audioBrowserProxy_.getHighlightGranularity();
    this.linksEnabled_ = this.visualBrowserProxy_.isLinksEnabled();
    this.imagesEnabled_ = this.visualBrowserProxy_.isImagesEnabled();
  }

  protected onSpeechRateChange_(event: CustomEvent<{data: number}>) {
    const rate = event.detail.data;
    this.audioBrowserProxy_.onSpeechRateChange(rate);
    this.logger_.logSpeechSettingsChange(
        ReadAloudSettingsChange.VOICE_SPEED_CHANGE);
    // Voice speed is logged by menu index, not by rate value.
    this.logger_.logVoiceSpeed(RATE_OPTIONS.indexOf(rate));
    this.syncSettings_();
    this.speechController_.onSpeechSettingsChange();
  }

  private restoreSettingsFromPrefs_() {
    this.syncSettings_();
    this.styleUpdater_.setAllTextStyles();
    this.lineFocusController_.restoreFromPrefs(
        this.visualBrowserProxy_.getLastNonDisabledLineFocus(),
        this.visualBrowserProxy_.isLineFocusOn(), this.$.container,
        this.$.appFlexParent.clientHeight);
  }

  protected onLineSpacingChange_(event: CustomEvent<{data: LineSpacing}>) {
    this.visualBrowserProxy_.onLineSpacingChange(event.detail.data);
    this.logger_.logTextSettingsChange(
        ReadAnythingSettingsChange.LINE_HEIGHT_CHANGE);
    this.syncSettings_();
    this.styleUpdater_.setLineSpacing();
    this.onTextLocationsChange_();
  }

  protected onLetterSpacingChange_(event: CustomEvent<{data: LetterSpacing}>) {
    this.visualBrowserProxy_.onLetterSpacingChange(event.detail.data);
    this.logger_.logTextSettingsChange(
        ReadAnythingSettingsChange.LETTER_SPACING_CHANGE);
    this.syncSettings_();
    this.styleUpdater_.setLetterSpacing();
    this.onTextLocationsChange_();
  }

  protected onFontChange_(event: CustomEvent<{data: string}>) {
    this.visualBrowserProxy_.onFontChange(event.detail.data);
    this.logger_.logTextSettingsChange(ReadAnythingSettingsChange.FONT_CHANGE);
    this.syncSettings_();
    this.styleUpdater_.setFont();
    this.onTextLocationsChange_();
  }

  protected onFontSizeChange_(event: CustomEvent<{data: boolean}>) {
    this.visualBrowserProxy_.onFontSizeChanged(event.detail.data);
    this.applyFontSize_();
  }

  protected onFontSizeReset_() {
    this.visualBrowserProxy_.onFontSizeReset();
    this.applyFontSize_();
  }

  private applyFontSize_() {
    this.logger_.logTextSettingsChange(
        ReadAnythingSettingsChange.FONT_SIZE_CHANGE);
    this.syncSettings_();
    this.styleUpdater_.setFontSize();
    this.onTextLocationsChange_();
    this.setLineFocusStyle_();
  }

  protected onThemeChange_(event: CustomEvent<{data: Colors}>) {
    this.visualBrowserProxy_.onThemeChange(event.detail.data);
    this.logger_.logTextSettingsChange(ReadAnythingSettingsChange.THEME_CHANGE);
    this.syncSettings_();
    this.styleUpdater_.setTheme();
  }

  protected onPresentationChange_(
      event: CustomEvent<{data: ReadAnythingWebUiOwner}>) {
    const webUiOwner = event.detail.data;
    if (webUiOwner !== this.webUiOwner_) {
      this.visualBrowserProxy_.togglePresentation();
      this.webUiOwner_ = webUiOwner;
    }
  }

  protected onPinToggle_() {
    this.visualBrowserProxy_.togglePinState();
    this.visualBrowserProxy_.sendPinStateRequest();
  }

  protected onTranslationRequested_() {
    if (this.visualBrowserProxy_.isReadAnythingTranslationEnabled() &&
        this.canTranslate_) {
      this.logger_.logSettingsAction(
          ReadAnythingSettingsAction.TRANSLATE_ACTION);
      this.visualBrowserProxy_.onTranslationRequested();
    }
  }

  protected onSendFeedback_() {
    if (this.contentBrowserProxy_.isReadAnythingSendFeedbackEnabled()) {
      this.contentBrowserProxy_.onSendFeedback();
    }
  }

  onAiPlaybackStateChange(): void {
    this.isAiPlaybackActive_ = this.aiPlaybackController_.isActive();
    this.aiFeedbackState_ = this.aiPlaybackController_.getFeedbackState();
    this.showAiFeedbackDialog_ =
        this.aiPlaybackController_.isFeedbackDialogOpen();
  }

  protected onAiPlaybackToggle_() {
    this.aiPlaybackController_.toggle(this.computeHasContent());
  }

  protected onAiThumbsUpClick_(event: Event) {
    event.stopPropagation();
    this.aiPlaybackController_.submitPositiveFeedback();
  }

  protected onAiThumbsDownClick_(event: Event) {
    event.stopPropagation();
    this.aiPlaybackController_.openFeedbackDialog();
  }

  protected onAiFeedbackDialogClose_(event: Event) {
    event.stopPropagation();
    if (!(event.currentTarget instanceof Element) ||
        !event.currentTarget.isConnected) {
      return;
    }
    this.aiPlaybackController_.closeFeedbackDialog(/*isUserInitiated=*/ true);
  }

  protected onAiFeedbackSubmitted_(
      event: CustomEvent<AiFeedbackSubmittedDetail>) {
    event.stopPropagation();
    if (!(event.currentTarget instanceof Element) ||
        !event.currentTarget.isConnected) {
      return;
    }
    this.aiPlaybackController_.submitNegativeFeedback(
        event.detail.reasons, event.detail.otherText);
  }

  protected onHighlightChange_(
      event: CustomEvent<{data: HighlightGranularity}>) {
    const granularity = event.detail.data;
    this.audioBrowserProxy_.onHighlightGranularityChanged(granularity);
    this.logger_.logSpeechSettingsChange(
        ReadAloudSettingsChange.HIGHLIGHT_CHANGE);
    this.logger_.logHighlightGranularity(granularity);
    this.syncSettings_();
    this.speechController_.onHighlightGranularityChange(granularity);
    // Apply highlighting changes to the DOM.
    this.styleUpdater_.setHighlight();
  }

  protected onCloseAllMenus_() {
    this.lineFocusController_.onAllMenusClose();
  }

  protected onLineFocusStyleChange_(
      event: CustomEvent<{data: LineFocusStyle}>) {
    this.logger_.logTextSettingsChange(
        ReadAnythingSettingsChange.LINE_FOCUS_STYLE_CHANGE);
    this.lineFocusController_.onStyleChange(
        event.detail.data, this.$.container, this.$.appFlexParent.clientHeight);
    this.updateLineFocusState_();
  }

  protected onLineFocusToggleChange_(event: CustomEvent<{data: boolean}>) {
    this.logger_.logTextSettingsChange(
        ReadAnythingSettingsChange.LINE_FOCUS_TOGGLE);
    this.lineFocusController_.toggle(
        event.detail.data, this.$.container, this.$.appFlexParent.clientHeight);
    this.updateLineFocusState_();
  }

  private updateLineFocusState_() {
    this.lineFocusEnabled_ = this.lineFocusController_.isEnabled();
    this.lineFocusStyle_ = this.lineFocusController_.getCurrentLineFocusStyle();
    this.setLineFocusStyle_();

    // Clear the content position if line focus is turned off.
    if (!this.lineFocusController_.isEnabled()) {
      this.speechController_.onLineFocusChange(null);
    }
  }

  protected onLineFocusMovementChange_(
      event: CustomEvent<{data: LineFocusMovement}>) {
    this.logger_.logTextSettingsChange(
        ReadAnythingSettingsChange.LINE_FOCUS_MOVEMENT_CHANGE);
    this.lineFocusController_.onMovementChange(
        event.detail.data, this.$.container, this.$.appFlexParent.clientHeight);
    this.lineFocusMovement_ =
        this.lineFocusController_.getCurrentLineFocusMovement();
    this.setLineFocusStyle_();
  }

  private setLineFocusStyle_() {
    if (this.computeHasContent()) {
      this.styleUpdater_.setLineFocusStyle(
          this.lineFocusController_.getCurrentLineFocusType());
      return;
    }
    this.styleUpdater_.setLineFocusStyle(LineFocusType.NONE);
  }

  private onTextLocationsChange_() {
    this.cancelTextLocationsAnimationFrame_();
    this.lineFocusController_.onTextLocationsChange(
        this.$.container, this.$.appFlexParent.clientHeight);
  }

  languageChanged() {
    this.pageLanguage_ = this.audioBrowserProxy_.getBaseLanguageForSpeech();
    // Update the font to ensure the font is valid for the page language.
    this.styleUpdater_.setFont();
  }

  protected computeHasContent(): boolean {
    return this.contentState_.type === ContentType.HAS_CONTENT;
  }

  // Whether content has been drawn, either shown or kept behind the loading
  // screen until its translation is shown or fails. The drawn content must
  // keep its layout in the latter case so it can be translated.
  protected computeIsContentDrawn_(): boolean {
    return this.computeHasContent() || this.isHidingContentForTranslation_;
  }

  protected computeIsReadAloudPlayable(): boolean {
    return (this.contentState_.type === ContentType.HAS_CONTENT) &&
        this.speechEngineLoaded_ && !!this.selectedVoice_ &&
        !this.willDrawAgainSoon_;
  }

  protected computeIsLineFocusShowing_(): boolean {
    return this.lineFocusController_.isEnabled() &&
        (this.contentState_.type === ContentType.HAS_CONTENT ||
         this.contentState_.type === ContentType.LOADING);
  }

  private onKeyDown_(e: KeyboardEvent) {
    if (isPlayPauseShortcut(e)) {
      e.stopPropagation();
      e.preventDefault();
      this.speechController_.onPlayPauseKeyPress(this.$.container);
    } else if (
        this.lineFocusController_.onKeyDown(
            e, this.$.container, this.$.appFlexParent.offsetHeight)) {
      e.stopPropagation();
      e.preventDefault();
    }
  }

  protected onScrollerMousemove_(e: MouseEvent) {
    if (!this.isImmersiveMode()) {
      return;
    }

    const target = e.currentTarget as HTMLElement;
    const scrollbarWidthStr = window.getComputedStyle(target).getPropertyValue(
        '--immersive-scrollbar-width');
    const scrollbarWidth = parseInt(scrollbarWidthStr, 10) || 14;
    const rect = target.getBoundingClientRect();
    let isOverScrollbarHitbox = false;

    if (isRTL()) {
      isOverScrollbarHitbox = e.clientX <= rect.left + scrollbarWidth;
    } else {
      isOverScrollbarHitbox = e.clientX >= rect.right - scrollbarWidth;
    }

    if (isOverScrollbarHitbox) {
      target.classList.add('scrollbar-hovered');
    } else {
      target.classList.remove('scrollbar-hovered');
    }
  }

  protected onScrollerMouseleave_(e: MouseEvent) {
    if (!this.isImmersiveMode()) {
      return;
    }

    const target = e.currentTarget as HTMLElement;
    target.classList.remove('scrollbar-hovered');
  }

  protected getImmersiveClass_(): string {
    const immersiveClass = 'immersive';
    return this.isImmersiveMode() ? `${immersiveClass} full-page` :
                                    immersiveClass;
  }

  protected getLineFocusClass_(): string {
    if (!this.lineFocusController_.isEnabled() ||
        this.contentState_.type !== ContentType.HAS_CONTENT) {
      return '';
    }

    const type = this.lineFocusController_.getCurrentLineFocusType();
    switch (type) {
      case LineFocusType.WINDOW:
        return 'window-mode';
      case LineFocusType.LINE:
        return 'line-mode';
      case LineFocusType.NONE:
        return '';
      default:
        assertNotReachedCase(type);
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'read-anything-app': AppElement;
  }
}

customElements.define(AppElement.is, AppElement);

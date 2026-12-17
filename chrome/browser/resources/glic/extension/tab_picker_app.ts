// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';

import {AnchorAlignment} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrActionMenuElement} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import {FocusOutlineManager} from 'chrome://resources/js/focus_outline_manager.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {isGeminiWebOrigin} from './gemini_origins.js';
import {getCss} from './tab_picker_app.css.js';
import {getHtml} from './tab_picker_app.html.js';

declare global {
  interface Window {
    requestResize?(): void;
  }
}

export interface WindowTabGroup {
  windowId: string;
  label: string;
  isCurrentWindow: boolean;
  tabs: chrome.glicPrivate.PinCandidateTab[];
}

export interface PepcStyleTokens {
  colorScheme?: 'light'|'dark';
  backgroundColor?: string;
  color?: string;
  triggerBorderRadiusPx?: number;
  triggerHeightPx?: number;
  menuBorderRadiusPx?: number;
  fontSizePx?: number;
  fontWeight?: number;
  fontFamily?: string;
}

export interface AppliedStyleSummary {
  backgroundColor: string;
  color: string;
  contrastRatio: number;
  colorRejected: boolean;
  fontFamilyRejected: boolean;
  triggerBorderRadiusPx: number;
  triggerHeightPx: number;
  menuBorderRadiusPx: number;
  fontSizePx: number;
  fontWeight: number;
  fontFamily: string;
  darkMode: boolean;
}

interface RgbColor {
  r: number;
  g: number;
  b: number;
}

export interface GlicTabPickerAppElement {
  $: {
    shareTabsTrigger: HTMLButtonElement,
    tabMenu: CrActionMenuElement,
  };
}

const MAX_PIN_CANDIDATES = 50;
const MIN_WCAG_CONTRAST_RATIO = 4.5;
const DEFAULT_MIN_VISIBILITY_DURATION_MS = 500;
const FATAL_DISCONNECT_ERRORS = [
  'local-invalid-tab-picker-subframe',
  'local-invalid-document-id',
  'local-tab-picker-iframe-disabled',
  'local-glic-not-enabled',
  'local-glic-not-ready',
  'local-glic-access-from-page-disabled',
  'local-account-mismatch',
];
const DEFAULT_TRIGGER_RADIUS_PX = 20;
const DEFAULT_TRIGGER_HEIGHT_PX = 36;
const DEFAULT_MENU_RADIUS_PX = 28;
const DEFAULT_FONT_SIZE_PX = 13;
const DEFAULT_FONT_WEIGHT = 400;
const DEFAULT_FONT_FAMILY =
    '\'Google Sans Flex\', \'Google Sans Text\', \'Google Sans\', ' +
    '-apple-system, BlinkMacSystemFont, Roboto, Arial, sans-serif';

const LIGHT_DEFAULT_BG: RgbColor = {
  r: 255,
  g: 255,
  b: 255,
};
const LIGHT_DEFAULT_FG: RgbColor = {
  r: 0,
  g: 0,
  b: 0,
};
const DARK_DEFAULT_BG: RgbColor = {
  r: 31,
  g: 31,
  b: 31,
};
const DARK_DEFAULT_FG: RgbColor = {
  r: 230,
  g: 230,
  b: 230,
};

const ALLOWED_FONT_FAMILIES = new Map<string, string>([
  ['google sans flex', '\'Google Sans Flex\''],
  ['google sans text', '\'Google Sans Text\''],
  ['google sans', '\'Google Sans\''],
  ['roboto', 'Roboto'],
  ['inter', 'Inter'],
  ['arial', 'Arial'],
  ['system-ui', 'system-ui'],
  ['sans-serif', 'sans-serif'],
]);

const CUSTOM_COLOR_CSS_VARS = [
  '--tp-text-primary',
  '--tp-text-secondary',
  '--tp-surface',
  '--tp-surface-dim',
  '--tp-surface-subtle',
  '--tp-hover',
  '--tp-pressed',
  '--tp-divider',
  '--tp-card-border',
  '--tp-pill-bg',
  '--tp-pill-fg',
  '--tp-check-border',
  '--tp-check-bg',
  '--tp-check-fg',
  '--tp-focus-ring',
  '--tp-scrollbar-thumb',
];

function clampNumber(value: number, min: number, max: number): number {
  return Math.min(max, Math.max(min, value));
}

function arrayBufferToBase64(buffer: ArrayBuffer): string {
  const bytes = new Uint8Array(buffer);
  let binary = '';
  const chunkSize = 0x8000;
  for (let i = 0; i < bytes.length; i += chunkSize) {
    binary += String.fromCharCode(...bytes.subarray(i, i + chunkSize));
  }
  return btoa(binary);
}

function formatRgb(c: RgbColor): string {
  return `rgb(${c.r}, ${c.g}, ${c.b})`;
}

function formatRgba(c: RgbColor, alpha: number): string {
  return `rgba(${c.r}, ${c.g}, ${c.b}, ${alpha})`;
}

function rgbEquals(a: RgbColor, b: RgbColor): boolean {
  return a.r === b.r && a.g === b.g && a.b === b.b;
}

function mixRgb(a: RgbColor, b: RgbColor, t: number): RgbColor {
  return {
    r: Math.round(a.r + (b.r - a.r) * t),
    g: Math.round(a.g + (b.g - a.g) * t),
    b: Math.round(a.b + (b.b - a.b) * t),
  };
}

export function parseOpaqueRgb(raw: string): RgbColor|null {
  const s = raw.trim().toLowerCase();
  if (!s || s === 'transparent') {
    return null;
  }

  if (s.startsWith('#')) {
    const hex = s.slice(1);
    if (/^[0-9a-f]{3}$/.test(hex)) {
      return {
        r: Number.parseInt(hex[0]! + hex[0]!, 16),
        g: Number.parseInt(hex[1]! + hex[1]!, 16),
        b: Number.parseInt(hex[2]! + hex[2]!, 16),
      };
    }
    if (/^[0-9a-f]{4}$/.test(hex)) {
      if (hex[3] !== 'f') {
        return null;
      }
      return {
        r: Number.parseInt(hex[0]! + hex[0]!, 16),
        g: Number.parseInt(hex[1]! + hex[1]!, 16),
        b: Number.parseInt(hex[2]! + hex[2]!, 16),
      };
    }
    if (/^[0-9a-f]{6}$/.test(hex)) {
      return {
        r: Number.parseInt(hex.slice(0, 2), 16),
        g: Number.parseInt(hex.slice(2, 4), 16),
        b: Number.parseInt(hex.slice(4, 6), 16),
      };
    }
    if (/^[0-9a-f]{8}$/.test(hex)) {
      if (hex.slice(6, 8) !== 'ff') {
        return null;
      }
      return {
        r: Number.parseInt(hex.slice(0, 2), 16),
        g: Number.parseInt(hex.slice(2, 4), 16),
        b: Number.parseInt(hex.slice(4, 6), 16),
      };
    }
    return null;
  }

  const fnMatch = /^rgba?\(\s*([^)]+?)\s*\)$/.exec(s);
  if (!fnMatch) {
    return null;
  }
  const inner = fnMatch[1]!;
  let rgbPart = inner;
  let alphaPart: string|undefined;

  if (inner.includes('/')) {
    const slashParts = inner.split('/');
    if (slashParts.length !== 2) {
      return null;
    }
    rgbPart = slashParts[0]!.trim();
    alphaPart = slashParts[1]!.trim();
  }

  const tokens = inner.includes(',') ? rgbPart.split(',').map((p) => p.trim()) :
                                       rgbPart.split(/\s+/).filter(Boolean);

  if (tokens.length === 4 && alphaPart === undefined) {
    alphaPart = tokens[3];
    tokens.length = 3;
  }
  if (tokens.length !== 3) {
    return null;
  }

  const channels: number[] = [];
  for (const tok of tokens) {
    if (!/^[+-]?(?:\d+\.?\d*|\.\d+)$/.test(tok)) {
      return null;
    }
    const val = Number(tok);
    if (!Number.isFinite(val) || val < 0 || val > 255) {
      return null;
    }
    channels.push(Math.round(val));
  }

  if (alphaPart !== undefined) {
    let alpha: number;
    if (alphaPart.endsWith('%')) {
      const pct = Number(alphaPart.slice(0, -1));
      if (!Number.isFinite(pct)) {
        return null;
      }
      alpha = pct / 100;
    } else {
      if (!/^[+-]?(?:\d+\.?\d*|\.\d+)$/.test(alphaPart)) {
        return null;
      }
      alpha = Number(alphaPart);
    }
    if (!Number.isFinite(alpha) || Math.abs(alpha - 1) > 1e-6) {
      return null;
    }
  }

  return {r: channels[0]!, g: channels[1]!, b: channels[2]!};
}

export function relativeLuminance(c: RgbColor): number {
  const linearize = (v: number): number => {
    const s = v / 255;
    return s <= 0.04045 ? s / 12.92 : Math.pow((s + 0.055) / 1.055, 2.4);
  };
  return 0.2126 * linearize(c.r) + 0.7152 * linearize(c.g) +
      0.0722 * linearize(c.b);
}

export function computeContrastRatio(a: RgbColor, b: RgbColor): number {
  const l1 = relativeLuminance(a);
  const l2 = relativeLuminance(b);
  return (Math.max(l1, l2) + 0.05) / (Math.min(l1, l2) + 0.05);
}

// Derives `--tp-surface-dim` / `--tp-surface-subtle` for a custom palette while
// keeping `--tp-text-primary` (`fg`) >= `MIN_WCAG_CONTRAST_RATIO` and visually
// distinct from `bg`.
export function computeSurfaceDim(bg: RgbColor, fg: RgbColor): RgbColor {
  const fgBrighter = relativeLuminance(fg) > relativeLuminance(bg);
  const isDistinct = (c: RgbColor): boolean => {
    return Math.max(
               Math.abs(c.r - bg.r), Math.abs(c.g - bg.g),
               Math.abs(c.b - bg.b)) >= 4;
  };
  const isValid = (c: RgbColor): boolean =>
      isDistinct(c) && computeContrastRatio(fg, c) >= MIN_WCAG_CONTRAST_RATIO;

  if (fgBrighter) {
    // Lighter foreground on darker background: prefer dimming slightly toward
    // black (matching Luminous dark #1F1F1F -> #171717).
    const dimmed = mixRgb(bg, {r: 0, g: 0, b: 0}, 0.25);
    if (isValid(dimmed)) {
      return dimmed;
    }
    // Near-black backgrounds (e.g. #000000) cannot dim further; lift toward
    // foreground while preserving >= 4.5:1 contrast.
    for (const weight of [0.08, 0.06, 0.04]) {
      const lifted = mixRgb(bg, fg, weight);
      if (isValid(lifted)) {
        return lifted;
      }
    }
    return bg;
  }

  // Darker foreground on lighter/midtone background: prefer tinting slightly
  // toward foreground (matching Luminous light #FFFFFF -> #F2F0F0).
  const tinted = mixRgb(bg, fg, 0.06);
  if (isValid(tinted)) {
    return tinted;
  }
  // Low-headroom backgrounds (e.g. #767676 bg + #000 fg at 4.62:1) cannot
  // darken toward foreground without dropping below 4.5:1; lift toward white
  // instead, which strictly increases contrast against the darker foreground.
  const lifted = mixRgb(bg, {r: 255, g: 255, b: 255}, 0.08);
  if (isValid(lifted)) {
    return lifted;
  }
  return bg;
}

export function sanitizeFontFamily(raw: string|undefined): {
  value: string,
  rejected: boolean,
} {
  if (raw === undefined || raw.trim().length === 0) {
    return {value: DEFAULT_FONT_FAMILY, rejected: false};
  }
  const kept: string[] = [];
  for (const part of raw.split(',')) {
    const normalized = part.trim()
                           .replace(/^['"]+|['"]+$/g, '')
                           .replace(/\s+/g, ' ')
                           .toLowerCase();
    const canonical = ALLOWED_FONT_FAMILIES.get(normalized);
    if (canonical && !kept.includes(canonical)) {
      kept.push(canonical);
    }
  }
  const rejected = kept.length === 0;
  for (const fallback of ['Roboto', 'Arial', 'sans-serif']) {
    if (!kept.includes(fallback)) {
      kept.push(fallback);
    }
  }
  return {value: kept.join(', '), rejected};
}

export class GlicTabPickerAppElement extends CrLitElement {
  static get is() {
    return 'glic-tab-picker-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      pinnedTabs: {type: Array},
      candidateWindows_: {type: Array},
      maxSelectableTabs_: {type: Number},
      searchQuery_: {type: String},
      tabMenuOpen_: {type: Boolean},
      connected_: {type: Boolean},
      darkMode: {
        type: Boolean,
        reflect: true,
      },
      groupedTabs_: {type: Array},
    };
  }

  accessor pinnedTabs: chrome.glicPrivate.TabData[] = [];
  accessor darkMode: boolean = false;

  protected accessor candidateWindows_:
      chrome.glicPrivate.PinCandidateWindow[] = [];
  protected accessor maxSelectableTabs_: number = MAX_PIN_CANDIDATES;
  protected accessor searchQuery_: string = '';
  protected accessor tabMenuOpen_: boolean = false;
  protected accessor connected_: boolean = false;
  protected accessor groupedTabs_: WindowTabGroup[] = [];

  private documentId_: string|null = null;
  private hasPinnedTabsSnapshot_: boolean = false;
  private candidatesRequestSeq_: number = 0;
  private menuKeydownListener_: ((e: KeyboardEvent) => void)|null = null;
  private pinnedTabsListener_:
      ((documentId: string,
        tabs: chrome.glicPrivate.TabData[]) => void)|null = null;
  private pinCandidatesListener_: ((documentId: string) => void)|null = null;
  private tabFaviconListener_:
      ((documentId: string, tabId: string,
        favicon?: ArrayBuffer) => void)|null = null;
  private resizeObserver_: ResizeObserver|null = null;
  private menuResizeObserver_: ResizeObserver|null = null;
  private occlusionObserver_: IntersectionObserver|null = null;
  private minVisibilityDurationMs_: number = DEFAULT_MIN_VISIBILITY_DURATION_MS;
  private triggerVisibleSince_: number|null = null;
  private triggerLastRect_: {x: number, y: number, w: number, h: number}|null =
      null;
  private menuVisibleSince_: number|null = null;
  private menuLastRect_: {x: number, y: number, w: number, h: number}|null =
      null;
  private menuInViewportOccluded_: boolean = false;
  private colorSchemeMedia_: MediaQueryList|null = null;
  private colorSchemeListener_: (() => void)|null = null;
  private explicitColorScheme_: 'light'|'dark'|null = null;
  private messageListener_: ((e: MessageEvent) => void)|null = null;
  private latestStyleTokens_: PepcStyleTokens = {};
  private appliedStyleSummary_: AppliedStyleSummary = {
    backgroundColor: formatRgb(LIGHT_DEFAULT_BG),
    color: formatRgb(LIGHT_DEFAULT_FG),
    contrastRatio: computeContrastRatio(LIGHT_DEFAULT_FG, LIGHT_DEFAULT_BG),
    colorRejected: false,
    fontFamilyRejected: false,
    triggerBorderRadiusPx: DEFAULT_TRIGGER_RADIUS_PX,
    triggerHeightPx: DEFAULT_TRIGGER_HEIGHT_PX,
    menuBorderRadiusPx: DEFAULT_MENU_RADIUS_PX,
    fontSizePx: DEFAULT_FONT_SIZE_PX,
    fontWeight: DEFAULT_FONT_WEIGHT,
    fontFamily: DEFAULT_FONT_FAMILY,
    darkMode: false,
  };
  private unboundedInitPromise_: Promise<boolean>|null = null;
  private connectPromise_: Promise<void>|null = null;

  override connectedCallback() {
    super.connectedCallback();
    FocusOutlineManager.forDocument(document).visible = false;
    this.setupTheme_();
    this.setupObservers_();
    if (this.hasUpdated) {
      this.observeClickjackingTargets_();
    }
    if (this.$.tabMenu && !this.menuKeydownListener_) {
      this.menuKeydownListener_ = (e: KeyboardEvent) => this.onMenuKeydown_(e);
      this.$.tabMenu.addEventListener(
          'keydown', this.menuKeydownListener_, true);
    }
    void this.connectClient_();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    if (this.$.tabMenu?.open) {
      this.$.tabMenu.close();
    }
    if (this.menuKeydownListener_ && this.$.tabMenu) {
      this.$.tabMenu.removeEventListener(
          'keydown', this.menuKeydownListener_, true);
      this.menuKeydownListener_ = null;
    }
    ++this.candidatesRequestSeq_;
    this.teardownSubscriptions_();
    this.resizeObserver_?.disconnect();
    this.resizeObserver_ = null;
    this.menuResizeObserver_?.disconnect();
    this.menuResizeObserver_ = null;
    this.occlusionObserver_?.disconnect();
    this.occlusionObserver_ = null;
    this.triggerVisibleSince_ = null;
    this.triggerLastRect_ = null;
    this.menuVisibleSince_ = null;
    this.menuLastRect_ = null;
    this.menuInViewportOccluded_ = false;
    if (this.colorSchemeMedia_ && this.colorSchemeListener_) {
      this.colorSchemeMedia_.removeEventListener(
          'change', this.colorSchemeListener_);
    }
    this.colorSchemeMedia_ = null;
    this.colorSchemeListener_ = null;
    if (this.messageListener_) {
      window.removeEventListener('message', this.messageListener_);
      this.messageListener_ = null;
    }
    this.tabMenuOpen_ = false;
    this.hasPinnedTabsSnapshot_ = false;
    this.unboundedInitPromise_ = null;
    this.connectPromise_ = null;
    this.documentId_ = null;
    this.connected_ = false;
  }

  override firstUpdated() {
    if (!this.menuKeydownListener_) {
      this.menuKeydownListener_ = (e: KeyboardEvent) => this.onMenuKeydown_(e);
      this.$.tabMenu.addEventListener(
          'keydown', this.menuKeydownListener_, true);
    }
    // `<cr-action-menu>` sets `role="application"` on its `<dialog>` and
    // `role="menu"` on its focusable `#wrapper`. Remove both overridden roles
    // so the native `<dialog>` exposes `dialog` semantics cleanly (without
    // suppressing browse mode or conflicting with ARIA 1.2 presentational-role
    // rules on focusable `#wrapper`), and `.tab-list` owns `role="menu"`.
    const dialog = this.$.tabMenu.getDialog();
    if (dialog) {
      dialog.removeAttribute('role');
      const dialogLabel = this.$.tabMenu.dataset['dialogLabel'];
      if (dialogLabel) {
        dialog.setAttribute('aria-label', dialogLabel);
      }
    }
    this.$.tabMenu.shadowRoot?.querySelector('#wrapper')
        ?.removeAttribute('role');
    this.observeClickjackingTargets_();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    const changedKeys = changedProperties as Map<PropertyKey, unknown>;
    if (changedKeys.has('pinnedTabs') || changedKeys.has('candidateWindows_') ||
        changedKeys.has('searchQuery_')) {
      this.rebuildGroupedTabs_();
    }
  }

  // Test helpers for browsertests.
  isConnectedForTesting(): boolean {
    return this.connected_ && this.documentId_ !== null;
  }

  getEmbedderDocumentIdForTesting(): string|null {
    return this.documentId_;
  }

  getAppliedStyleSummaryForTesting(): AppliedStyleSummary {
    return {...this.appliedStyleSummary_};
  }

  isTriggerVisibleForTesting(): boolean {
    return this.triggerVisibleSince_ !== null;
  }

  isTriggerInteractiveForTesting(): boolean {
    return this.isTriggerInteractive_();
  }

  isMenuInteractiveForTesting(): boolean {
    return this.isMenuInteractive_();
  }

  setMinVisibilityDurationForTesting(ms: number) {
    this.minVisibilityDurationMs_ = Math.max(0, ms);
  }

  private setupTheme_() {
    const params = new URLSearchParams(window.location.search);
    const cs = params.get('cs');
    if (cs === '1') {
      this.explicitColorScheme_ = 'dark';
    } else if (cs === '0') {
      this.explicitColorScheme_ = 'light';
    } else {
      this.explicitColorScheme_ = null;
    }
    if (window.matchMedia) {
      this.colorSchemeMedia_ =
          window.matchMedia('(prefers-color-scheme: dark)');
      this.colorSchemeListener_ = () => {
        if (this.explicitColorScheme_ === null) {
          this.applyValidatedStyleTokens_(this.latestStyleTokens_);
        }
      };
      this.colorSchemeMedia_.addEventListener(
          'change', this.colorSchemeListener_);
    }

    const initialTokens: PepcStyleTokens = {};
    const bg = params.get('bg');
    const fg = params.get('fg');
    const tr = params.get('tr');
    const th = params.get('th');
    const mr = params.get('mr');
    const fs = params.get('fs');
    const fw = params.get('fw');
    const ff = params.get('ff');
    if (bg !== null) {
      initialTokens.backgroundColor = bg;
    }
    if (fg !== null) {
      initialTokens.color = fg;
    }
    if (tr !== null && tr.trim() !== '' && Number.isFinite(Number(tr))) {
      initialTokens.triggerBorderRadiusPx = Number(tr);
    }
    if (th !== null && th.trim() !== '' && Number.isFinite(Number(th))) {
      initialTokens.triggerHeightPx = Number(th);
    }
    if (mr !== null && mr.trim() !== '' && Number.isFinite(Number(mr))) {
      initialTokens.menuBorderRadiusPx = Number(mr);
    }
    if (fs !== null && fs.trim() !== '' && Number.isFinite(Number(fs))) {
      initialTokens.fontSizePx = Number(fs);
    }
    if (fw !== null && fw.trim() !== '' && Number.isFinite(Number(fw))) {
      initialTokens.fontWeight = Number(fw);
    }
    if (ff !== null) {
      initialTokens.fontFamily = ff;
    }
    this.latestStyleTokens_ = initialTokens;
    this.applyValidatedStyleTokens_(this.latestStyleTokens_);

    this.messageListener_ = (event: MessageEvent) => {
      if (event.source !== window.top || window.top === window) {
        return;
      }
      if (!isGeminiWebOrigin(event.origin)) {
        return;
      }
      const data = event.data as {
        type?: unknown,
        style?: Record<string, unknown>,
      } | null;
      if (!data || data.type !== 'glic-tab-picker-style' ||
          typeof data.style !== 'object' || data.style === null ||
          Array.isArray(data.style)) {
        return;
      }
      const raw = data.style;
      const next: PepcStyleTokens = {};
      if (raw['colorScheme'] === 'light' || raw['colorScheme'] === 'dark') {
        next.colorScheme = raw['colorScheme'];
      }
      if (typeof raw['backgroundColor'] === 'string') {
        next.backgroundColor = raw['backgroundColor'];
      }
      if (typeof raw['color'] === 'string') {
        next.color = raw['color'];
      }
      if (typeof raw['triggerBorderRadiusPx'] === 'number' &&
          Number.isFinite(raw['triggerBorderRadiusPx'])) {
        next.triggerBorderRadiusPx = raw['triggerBorderRadiusPx'];
      }
      if (typeof raw['triggerHeightPx'] === 'number' &&
          Number.isFinite(raw['triggerHeightPx'])) {
        next.triggerHeightPx = raw['triggerHeightPx'];
      }
      if (typeof raw['menuBorderRadiusPx'] === 'number' &&
          Number.isFinite(raw['menuBorderRadiusPx'])) {
        next.menuBorderRadiusPx = raw['menuBorderRadiusPx'];
      }
      if (typeof raw['fontSizePx'] === 'number' &&
          Number.isFinite(raw['fontSizePx'])) {
        next.fontSizePx = raw['fontSizePx'];
      }
      if (typeof raw['fontWeight'] === 'number' &&
          Number.isFinite(raw['fontWeight'])) {
        next.fontWeight = raw['fontWeight'];
      }
      if (typeof raw['fontFamily'] === 'string') {
        next.fontFamily = raw['fontFamily'];
      }
      this.latestStyleTokens_ = next;
      this.applyValidatedStyleTokens_(this.latestStyleTokens_);
    };
    window.addEventListener('message', this.messageListener_);
  }

  private applyValidatedStyleTokens_(tokens: PepcStyleTokens) {
    if (tokens.colorScheme === 'dark' || tokens.colorScheme === 'light') {
      this.explicitColorScheme_ = tokens.colorScheme;
    }
    // Keep `<html dark-mode>` (`:root { color-scheme: dark }`) aligned with the
    // host `<iframe style="color-scheme: ...">` so Blink preserves OOPIF canvas
    // transparency even when a custom palette has opposite luminance.
    const hostCanvasDark = this.explicitColorScheme_ !== null ?
        this.explicitColorScheme_ === 'dark' :
        (this.colorSchemeMedia_?.matches ?? false);
    document.documentElement.toggleAttribute('dark-mode', hostCanvasDark);

    const fallbackBg = hostCanvasDark ? DARK_DEFAULT_BG : LIGHT_DEFAULT_BG;
    const fallbackFg = hostCanvasDark ? DARK_DEFAULT_FG : LIGHT_DEFAULT_FG;

    let resolvedBg = fallbackBg;
    let resolvedFg = fallbackFg;
    let colorRejected = false;
    let applyCustomPalette = false;

    const hasBg = tokens.backgroundColor !== undefined;
    const hasFg = tokens.color !== undefined;
    if (hasBg || hasFg) {
      const parsedBg =
          hasBg ? parseOpaqueRgb(tokens.backgroundColor!) : fallbackBg;
      const parsedFg = hasFg ? parseOpaqueRgb(tokens.color!) : fallbackFg;
      if (!parsedBg || !parsedFg) {
        colorRejected = true;
      } else {
        const ratio = computeContrastRatio(parsedFg, parsedBg);
        if (ratio < MIN_WCAG_CONTRAST_RATIO) {
          colorRejected = true;
        } else {
          resolvedBg = parsedBg;
          resolvedFg = parsedFg;
          applyCustomPalette = !rgbEquals(parsedBg, fallbackBg) ||
              !rgbEquals(parsedFg, fallbackFg);
        }
      }
    }

    if (applyCustomPalette) {
      this.darkMode = relativeLuminance(resolvedBg) < 0.25;

      const surfaceDim = computeSurfaceDim(resolvedBg, resolvedFg);
      const surfaceSubtle = surfaceDim;

      // Ensure secondary text maintains >= 4.5:1 contrast against both
      // `resolvedBg` and `surfaceDim` (used by `.search-box`).
      let secondaryMix = 0.32;
      let secondaryRgb = mixRgb(resolvedFg, resolvedBg, secondaryMix);
      while (secondaryMix > 0 &&
             (computeContrastRatio(secondaryRgb, resolvedBg) <
                  MIN_WCAG_CONTRAST_RATIO ||
              computeContrastRatio(secondaryRgb, surfaceDim) <
                  MIN_WCAG_CONTRAST_RATIO)) {
        secondaryMix = Math.max(0, secondaryMix - 0.04);
        secondaryRgb = mixRgb(resolvedFg, resolvedBg, secondaryMix);
      }

      const checkBorder = mixRgb(resolvedFg, resolvedBg, 0.35);

      this.style.setProperty('--tp-surface', formatRgb(resolvedBg));
      this.style.setProperty('--tp-text-primary', formatRgb(resolvedFg));
      this.style.setProperty('--tp-text-secondary', formatRgb(secondaryRgb));
      this.style.setProperty('--tp-surface-dim', formatRgb(surfaceDim));
      this.style.setProperty('--tp-surface-subtle', formatRgb(surfaceSubtle));
      this.style.setProperty('--tp-hover', formatRgba(resolvedFg, 0.08));
      this.style.setProperty('--tp-pressed', formatRgba(resolvedFg, 0.12));
      this.style.setProperty('--tp-divider', formatRgba(resolvedFg, 0.12));
      this.style.setProperty(
          '--tp-card-border',
          formatRgba(resolvedFg, this.darkMode ? 0.08 : 0.12));
      this.style.setProperty('--tp-pill-bg', formatRgba(resolvedFg, 0.12));
      this.style.setProperty('--tp-pill-fg', formatRgb(resolvedFg));
      this.style.setProperty('--tp-check-border', formatRgb(checkBorder));
      this.style.setProperty('--tp-check-bg', formatRgb(resolvedFg));
      this.style.setProperty('--tp-check-fg', formatRgb(resolvedBg));
      this.style.setProperty('--tp-focus-ring', formatRgb(resolvedFg));
      this.style.setProperty(
          '--tp-scrollbar-thumb', formatRgba(resolvedFg, 0.16));
    } else {
      this.darkMode = hostCanvasDark;
      for (const prop of CUSTOM_COLOR_CSS_VARS) {
        this.style.removeProperty(prop);
      }
    }

    const triggerRadiusPx = tokens.triggerBorderRadiusPx !== undefined ?
        clampNumber(Math.round(tokens.triggerBorderRadiusPx), 0, 24) :
        DEFAULT_TRIGGER_RADIUS_PX;
    const triggerHeightPx = tokens.triggerHeightPx !== undefined ?
        clampNumber(Math.round(tokens.triggerHeightPx), 32, 48) :
        DEFAULT_TRIGGER_HEIGHT_PX;
    // Match Luminous mobile menu item preset (44px row height pairs with a
    // 24px `m` leading icon, vs. 20px `s` on desktop/compact).
    const triggerIconSizePx = triggerHeightPx >= 44 ? 24 : 20;
    const menuRadiusPx = tokens.menuBorderRadiusPx !== undefined ?
        clampNumber(Math.round(tokens.menuBorderRadiusPx), 8, 32) :
        DEFAULT_MENU_RADIUS_PX;
    const fontSizePx = tokens.fontSizePx !== undefined ?
        clampNumber(Math.round(tokens.fontSizePx * 100) / 100, 12, 17) :
        DEFAULT_FONT_SIZE_PX;
    // `fontSizePx >= 17` matches Luminous mobile `body-large` (17px / 24px);
    // smaller desktop/compact sizes scale proportionally (~1.31x, 13px -> 17px
    // `body-small`).
    const lineHeightPx = fontSizePx >= 17 ? 24 : Math.round(fontSizePx * 1.31);
    const fontWeight = tokens.fontWeight !== undefined ?
        clampNumber(Math.round(tokens.fontWeight), 400, 600) :
        DEFAULT_FONT_WEIGHT;
    const sanitizedFont = sanitizeFontFamily(tokens.fontFamily);

    this.style.setProperty('--tp-trigger-radius', `${triggerRadiusPx}px`);
    this.style.setProperty('--tp-trigger-height', `${triggerHeightPx}px`);
    this.style.setProperty('--tp-trigger-icon-size', `${triggerIconSizePx}px`);
    this.style.setProperty('--tp-menu-radius', `${menuRadiusPx}px`);
    this.style.setProperty('--tp-font-size', `${fontSizePx}px`);
    this.style.setProperty('--tp-line-height', `${lineHeightPx}px`);
    this.style.setProperty('--tp-font-weight', `${fontWeight}`);
    this.style.setProperty(
        '--tp-font-variation-body-small',
        `'ROND' 0, 'slnt' 0, 'wdth' 92, 'wght' ${fontWeight}`);
    this.style.setProperty('--tp-font-family', sanitizedFont.value);

    this.appliedStyleSummary_ = {
      backgroundColor: formatRgb(resolvedBg),
      color: formatRgb(resolvedFg),
      contrastRatio:
          Math.round(computeContrastRatio(resolvedFg, resolvedBg) * 100) / 100,
      colorRejected,
      fontFamilyRejected: sanitizedFont.rejected,
      triggerBorderRadiusPx: triggerRadiusPx,
      triggerHeightPx,
      menuBorderRadiusPx: menuRadiusPx,
      fontSizePx,
      fontWeight,
      fontFamily: sanitizedFont.value,
      darkMode: this.darkMode,
    };
  }

  private setupObservers_() {
    this.resizeObserver_ = new ResizeObserver(() => {
      try {
        window.requestResize?.();
      } catch {
        // Ignore NotAllowedError when loaded outside a responsive iframe.
      }
    });
    this.resizeObserver_.observe(this);
  }

  private observeClickjackingTargets_() {
    const trigger = this.$.shareTabsTrigger;
    const dialog = this.$.tabMenu?.getDialog();
    if ('IntersectionObserver' in window) {
      this.occlusionObserver_?.disconnect();
      try {
        const occlusionInit: IntersectionObserverInit = {
          root: null,
          threshold: [0, 1.0],
          trackVisibility: true,
          delay: 100,
        };
        this.occlusionObserver_ = new IntersectionObserver(
            (entries) => this.onOcclusionEntries_(entries), occlusionInit);
        if (trigger) {
          this.occlusionObserver_.observe(trigger);
        }
        if (dialog) {
          this.occlusionObserver_.observe(dialog);
        }
      } catch {
        this.occlusionObserver_ = null;
      }
    }
    if (dialog) {
      this.menuResizeObserver_?.disconnect();
      this.menuResizeObserver_ = new ResizeObserver(() => {
        if (!this.$.tabMenu?.open) {
          return;
        }
        const rect = dialog.getBoundingClientRect();
        if (this.hasRectMoved_(this.menuLastRect_, rect)) {
          this.menuLastRect_ = {
            x: rect.x,
            y: rect.y,
            w: rect.width,
            h: rect.height,
          };
          this.menuVisibleSince_ = performance.now();
        }
      });
      this.menuResizeObserver_.observe(dialog);
    }
  }

  // Compares rects in this iframe's local coordinate space, so it detects
  // internal layout/size shifts (e.g. trigger or menu resize) rather than the
  // host page translating the `<iframe>` itself under the cursor.
  // TODO(b/594407113): Move clickjacking occlusion and host-frame movement
  // cooldown enforcement into Blink / browser-side Unbounded Element support.
  private hasRectMoved_(
      prev: {x: number, y: number, w: number, h: number}|null,
      next: DOMRectReadOnly): boolean {
    if (!prev) {
      return false;
    }
    return Math.abs(prev.x - next.x) > 1 || Math.abs(prev.y - next.y) > 1 ||
        Math.abs(prev.w - next.width) > 1 || Math.abs(prev.h - next.height) > 1;
  }

  private onOcclusionEntries_(entries: IntersectionObserverEntry[]) {
    const now = performance.now();
    const trigger = this.$.shareTabsTrigger;
    const dialog = this.$.tabMenu?.getDialog();
    for (const entry of entries) {
      const visibleFlag = Boolean((entry as IntersectionObserverEntry & {
                                    isVisible?: boolean,
                                  }).isVisible);
      if (entry.target === trigger) {
        const isTriggerVisible = entry.isIntersecting &&
            entry.intersectionRatio >= 0.99 && visibleFlag;
        const rect = entry.boundingClientRect;
        const moved = this.hasRectMoved_(this.triggerLastRect_, rect);
        this.triggerLastRect_ = {
          x: rect.x,
          y: rect.y,
          w: rect.width,
          h: rect.height,
        };
        if (!isTriggerVisible) {
          this.triggerVisibleSince_ = null;
          this.menuVisibleSince_ = null;
          if (this.$.tabMenu?.open) {
            this.$.tabMenu.close();
          }
        } else if (this.triggerVisibleSince_ === null || moved) {
          this.triggerVisibleSince_ = now;
        }
      } else if (entry.target === dialog) {
        // The `<dialog unbounded>` renders in a browser-managed top-level
        // UnboundedSurfaceWindow composited above host page content, so host
        // DOM/CSS cannot cover it. Because this iframe is sized tightly around
        // the collapsed trigger, an open unbounded menu routinely sits outside
        // the iframe viewport (`!entry.isIntersecting`); only treat an
        // in-viewport intersection with `!visibleFlag` as occluded here, while
        // the `trigger` entry above closes the menu if the iframe itself is
        // hidden, occluded, or scrolled out of view.
        if (entry.isIntersecting && !visibleFlag) {
          this.menuInViewportOccluded_ = true;
          this.menuVisibleSince_ = null;
        } else {
          const wasOccluded = this.menuInViewportOccluded_;
          this.menuInViewportOccluded_ = false;
          if (this.$.tabMenu?.open &&
              (wasOccluded || this.menuVisibleSince_ === null)) {
            this.menuVisibleSince_ = now;
          }
        }
        if (this.$.tabMenu?.open) {
          const rect = entry.boundingClientRect;
          if (this.hasRectMoved_(this.menuLastRect_, rect)) {
            this.menuLastRect_ = {
              x: rect.x,
              y: rect.y,
              w: rect.width,
              h: rect.height,
            };
            this.menuVisibleSince_ = now;
          }
        }
      }
    }
  }

  private isTriggerInteractive_(): boolean {
    return this.triggerVisibleSince_ !== null &&
        (performance.now() - this.triggerVisibleSince_) >=
        this.minVisibilityDurationMs_;
  }

  private isMenuInteractive_(): boolean {
    return this.isTriggerInteractive_() && !this.menuInViewportOccluded_ &&
        this.menuVisibleSince_ !== null &&
        (performance.now() - this.menuVisibleSince_) >=
        this.minVisibilityDurationMs_;
  }

  private isFatalDisconnectError_(err: unknown): boolean {
    const msg = String(err ?? '');
    return FATAL_DISCONNECT_ERRORS.some((code) => msg.includes(code));
  }

  private ensureUnbounded_(): Promise<boolean> {
    if (!this.$.tabMenu) {
      return Promise.resolve(false);
    }
    if (this.$.tabMenu.getDialog()?.hasAttribute('unbounded')) {
      return Promise.resolve(true);
    }
    if (this.unboundedInitPromise_) {
      return this.unboundedInitPromise_;
    }
    const initPromise = this.$.tabMenu.setUnbounded()
                            .then((enabled) => Boolean(enabled))
                            .catch(() => false)
                            .finally(() => {
                              if (this.unboundedInitPromise_ === initPromise) {
                                this.unboundedInitPromise_ = null;
                              }
                            });
    this.unboundedInitPromise_ = initPromise;
    return initPromise;
  }

  private connectClient_(): Promise<void> {
    if (this.connectPromise_) {
      return this.connectPromise_;
    }
    const promise = this.connectClientInternal_().finally(() => {
      if (this.connectPromise_ === promise) {
        this.connectPromise_ = null;
      }
    });
    this.connectPromise_ = promise;
    return promise;
  }

  private async connectClientInternal_() {
    if (!chrome.glicPrivate?.getEmbedderDocumentId) {
      this.connected_ = false;
      return;
    }

    let docId: string;
    try {
      docId = await chrome.glicPrivate.getEmbedderDocumentId();
    } catch {
      if (this.isConnected) {
        this.connected_ = false;
        this.documentId_ = null;
      }
      return;
    }
    if (!this.isConnected || !docId) {
      return;
    }

    const menuWasOpen = Boolean(this.$.tabMenu?.open);
    this.teardownSubscriptions_();
    this.documentId_ = docId;
    this.connected_ = true;

    void this.ensureUnbounded_();

    this.pinnedTabsListener_ =
        (eventDocId: string, tabs: chrome.glicPrivate.TabData[]) => {
          if (!this.isConnected || eventDocId !== this.documentId_) {
            return;
          }
          this.hasPinnedTabsSnapshot_ = true;
          this.pinnedTabs = tabs;
        };
    chrome.glicPrivate.onPinnedTabsChanged.addListener(
        this.pinnedTabsListener_);
    if (menuWasOpen) {
      this.attachOpenMenuListeners_();
    }

    try {
      const tabs = await chrome.glicPrivate.getPinnedTabs(docId);
      if (this.isConnected && this.documentId_ === docId &&
          !this.hasPinnedTabsSnapshot_) {
        this.hasPinnedTabsSnapshot_ = true;
        this.pinnedTabs = tabs;
      }
      if (this.isConnected && this.documentId_ === docId &&
          this.$.tabMenu?.open) {
        await this.refreshCandidates_();
      }
    } catch (err) {
      if (this.isConnected && this.isFatalDisconnectError_(err)) {
        this.handleHostDisconnected_();
      }
    }
  }

  private attachOpenMenuListeners_() {
    if (!chrome.glicPrivate?.onPinCandidatesChanged ||
        !chrome.glicPrivate?.onTabFaviconChanged) {
      return;
    }
    if (!this.pinCandidatesListener_) {
      this.pinCandidatesListener_ = (eventDocId: string) => {
        if (!this.isConnected || eventDocId !== this.documentId_) {
          return;
        }
        if (this.$.tabMenu?.open) {
          void this.refreshCandidates_();
        }
      };
      chrome.glicPrivate.onPinCandidatesChanged.addListener(
          this.pinCandidatesListener_);
    }
    if (!this.tabFaviconListener_) {
      this.tabFaviconListener_ =
          (eventDocId: string, tabId: string, favicon?: ArrayBuffer) => {
            if (!this.isConnected || eventDocId !== this.documentId_ ||
                !this.$.tabMenu?.open) {
              return;
            }
            const nextUrl = favicon && favicon.byteLength > 0 ?
                `data:image/png;base64,${arrayBufferToBase64(favicon)}` :
                undefined;
            let matched = false;
            const nextWindows = this.candidateWindows_.map((win) => {
              let winMatched = false;
              const nextTabs = win.tabs.map((tab) => {
                if (tab.tabId !== tabId) {
                  return tab;
                }
                winMatched = true;
                matched = true;
                return {...tab, faviconDataUrl: nextUrl};
              });
              return winMatched ? {...win, tabs: nextTabs} : win;
            });
            if (matched) {
              this.candidateWindows_ = nextWindows;
            }
          };
      chrome.glicPrivate.onTabFaviconChanged.addListener(
          this.tabFaviconListener_);
    }
  }

  private detachOpenMenuListeners_() {
    if (this.pinCandidatesListener_ &&
        chrome.glicPrivate?.onPinCandidatesChanged) {
      chrome.glicPrivate.onPinCandidatesChanged.removeListener(
          this.pinCandidatesListener_);
    }
    this.pinCandidatesListener_ = null;
    if (this.tabFaviconListener_ && chrome.glicPrivate?.onTabFaviconChanged) {
      chrome.glicPrivate.onTabFaviconChanged.removeListener(
          this.tabFaviconListener_);
    }
    this.tabFaviconListener_ = null;
  }

  private handleHostDisconnected_() {
    this.teardownSubscriptions_();
    this.documentId_ = null;
    this.connected_ = false;
    this.unboundedInitPromise_ = null;
    if (this.$.tabMenu?.open) {
      this.$.tabMenu.close();
    }
  }

  private async refreshCandidates_() {
    if (!this.connected_ || !this.documentId_ ||
        !chrome.glicPrivate?.getPinCandidates) {
      return;
    }
    const seq = ++this.candidatesRequestSeq_;
    const trimmed = this.searchQuery_.trim();
    const options: chrome.glicPrivate.GetPinCandidatesOptions = {
      maxCandidates: MAX_PIN_CANDIDATES,
    };
    if (trimmed.length > 0) {
      options.query = trimmed;
    }

    try {
      const snapshot =
          await chrome.glicPrivate.getPinCandidates(this.documentId_, options);
      if (!this.isConnected || seq !== this.candidatesRequestSeq_) {
        return;
      }
      this.candidateWindows_ = snapshot.windows;
      this.maxSelectableTabs_ = snapshot.maxSelectableTabs;
    } catch (err) {
      if (!this.isConnected || seq !== this.candidatesRequestSeq_) {
        return;
      }
      if (this.isFatalDisconnectError_(err)) {
        this.handleHostDisconnected_();
      }
    }
  }

  private teardownSubscriptions_() {
    if (this.pinnedTabsListener_ && chrome.glicPrivate?.onPinnedTabsChanged) {
      chrome.glicPrivate.onPinnedTabsChanged.removeListener(
          this.pinnedTabsListener_);
    }
    this.pinnedTabsListener_ = null;
    this.detachOpenMenuListeners_();
  }

  private rebuildGroupedTabs_() {
    const queryLower = this.searchQuery_.trim().toLowerCase();
    const matchesQuery = (tab: chrome.glicPrivate.PinCandidateTab): boolean => {
      if (!queryLower) {
        return true;
      }
      return tab.title.toLowerCase().includes(queryLower) ||
          tab.domain.toLowerCase().includes(queryLower);
    };

    const currentTabs: chrome.glicPrivate.PinCandidateTab[] = [];
    const otherTabs: chrome.glicPrivate.PinCandidateTab[] = [];
    let currentWindowId = 'current';
    let otherWindowId = 'other';
    let currentLabel = '';
    let otherLabel = '';
    for (const win of this.candidateWindows_) {
      const matchingTabs = win.tabs.filter(matchesQuery);
      if (win.isCurrentWindow) {
        if (!currentLabel) {
          currentWindowId = win.windowId;
          currentLabel = win.windowLabel;
        }
        currentTabs.push(...matchingTabs);
      } else {
        if (!otherLabel) {
          otherWindowId = win.windowId;
          otherLabel = win.windowLabel;
        }
        otherTabs.push(...matchingTabs);
      }
    }

    const groups: WindowTabGroup[] = [];
    if (currentTabs.length > 0) {
      groups.push({
        windowId: currentWindowId,
        label: currentLabel,
        isCurrentWindow: true,
        tabs: currentTabs,
      });
    }
    if (otherTabs.length > 0) {
      groups.push({
        windowId: otherWindowId,
        label: otherLabel,
        isCurrentWindow: false,
        tabs: otherTabs,
      });
    }
    this.groupedTabs_ = groups;
  }

  // Used by `tab_picker_app.html.ts` template helpers.
  isTabPinned(tab: chrome.glicPrivate.PinCandidateTab): boolean {
    if (this.hasPinnedTabsSnapshot_) {
      return this.pinnedTabs.some((t) => t.tabId === tab.tabId);
    }
    return tab.isPinned;
  }

  protected isAtSelectionLimit_(): boolean {
    return this.pinnedTabs.length >= this.maxSelectableTabs_;
  }

  isTabRowDisabled(isPinned: boolean): boolean {
    return !isPinned && this.isAtSelectionLimit_();
  }

  showWindowHeaders(): boolean {
    if (this.groupedTabs_.length > 1) {
      return true;
    }
    return this.groupedTabs_.length === 1 &&
        !this.groupedTabs_[0]!.isCurrentWindow &&
        this.candidateWindows_.length > 1;
  }

  protected getPinnedCountAriaLabel_(): string {
    const formattedCount =
        new Intl.NumberFormat().format(this.pinnedTabs.length);
    const template = document
                         .querySelector<HTMLMetaElement>(
                             'meta[name="glic-shared-tabs-count-label"]')
                         ?.content ??
        '{count}';
    return template.replace('{count}', formattedCount);
  }

  protected getTotalTabCount_(): number {
    let count = 0;
    for (const group of this.groupedTabs_) {
      count += group.tabs.length;
    }
    return count;
  }

  private isRtl_(): boolean {
    return getComputedStyle(this).direction === 'rtl';
  }

  private focusSearchInput_() {
    const searchInput =
        this.shadowRoot?.querySelector<HTMLInputElement>('#searchInput');
    searchInput?.focus({preventScroll: true});
  }

  protected onPointerInteract_() {
    FocusOutlineManager.forDocument(document).visible = false;
  }

  protected async onTriggerClick_(e: Event) {
    if (!e.isTrusted) {
      return;
    }
    FocusOutlineManager.forDocument(document).visible = false;
    if (this.$.tabMenu.open) {
      this.$.tabMenu.close();
      return;
    }
    if (!this.isTriggerInteractive_()) {
      return;
    }
    await this.openTabMenu_();
  }

  protected onTriggerKeydown_(e: KeyboardEvent) {
    if (!e.isTrusted) {
      return;
    }
    FocusOutlineManager.forDocument(document).visible = true;
    if (e.key === 'Escape' && this.$.tabMenu.open) {
      e.preventDefault();
      this.$.tabMenu.close();
      return;
    }
    const openArrow = this.isRtl_() ? 'ArrowLeft' : 'ArrowRight';
    if (e.key === 'Enter' || e.key === ' ') {
      e.preventDefault();
      if (this.$.tabMenu.open) {
        this.$.tabMenu.close();
      } else if (this.isTriggerInteractive_()) {
        void this.openTabMenu_(/*focusSearch=*/ true);
      }
      return;
    }
    if (e.key === openArrow) {
      e.preventDefault();
      if (this.$.tabMenu.open) {
        this.focusSearchInput_();
      } else if (this.isTriggerInteractive_()) {
        void this.openTabMenu_(/*focusSearch=*/ true);
      }
    }
  }

  private async openTabMenu_(focusSearch: boolean = false) {
    if (this.$.tabMenu.open || !this.isConnected ||
        !this.isTriggerInteractive_()) {
      return;
    }
    if (!this.connected_ || !this.documentId_) {
      await this.connectClient_();
      if (!this.isConnected || !this.connected_ || !this.documentId_ ||
          this.$.tabMenu.open || !this.isTriggerInteractive_()) {
        return;
      }
    }
    let enabled = false;
    try {
      enabled = await this.ensureUnbounded_();
    } catch {
      enabled = false;
    }
    if (!enabled || !this.isConnected || !this.connected_ ||
        this.$.tabMenu.open || !this.isTriggerInteractive_()) {
      return;
    }

    this.tabMenuOpen_ = true;
    this.menuInViewportOccluded_ = false;
    this.menuVisibleSince_ = performance.now();
    // When opening via keyboard (`focusSearch`), suppress `<cr-action-menu>`'s
    // own rAF auto-focus of the first dropdown item so focus lands directly on
    // `#searchInput` without double screen-reader announcements.
    const focusOutline = FocusOutlineManager.forDocument(document);
    const prevFocusOutlineVisible = focusOutline.visible;
    if (focusSearch) {
      focusOutline.visible = false;
    }
    try {
      this.$.tabMenu.showAt(this.$.shareTabsTrigger, {
        anchorAlignmentX: AnchorAlignment.AFTER_END,
        anchorAlignmentY: AnchorAlignment.AFTER_START,
        noOffset: true,
      });
    } finally {
      if (focusSearch) {
        focusOutline.visible = prevFocusOutlineVisible;
      }
    }
    this.attachOpenMenuListeners_();
    void this.refreshCandidates_();
    const dlgRect = this.$.tabMenu.getDialog()?.getBoundingClientRect();
    if (dlgRect) {
      this.menuLastRect_ = {
        x: dlgRect.x,
        y: dlgRect.y,
        w: dlgRect.width,
        h: dlgRect.height,
      };
    }
    if (focusSearch) {
      await this.updateComplete;
      if (!this.isConnected || !this.$.tabMenu.open) {
        return;
      }
      this.focusSearchInput_();
    }
  }

  protected onMenuClose_() {
    ++this.candidatesRequestSeq_;
    this.detachOpenMenuListeners_();
    this.tabMenuOpen_ = false;
    this.searchQuery_ = '';
    this.menuVisibleSince_ = null;
    this.menuLastRect_ = null;
    this.menuInViewportOccluded_ = false;
  }

  protected onMenuUnboundedShowError_() {
    ++this.candidatesRequestSeq_;
    this.detachOpenMenuListeners_();
    this.tabMenuOpen_ = false;
    this.searchQuery_ = '';
    this.menuVisibleSince_ = null;
    this.menuLastRect_ = null;
    this.menuInViewportOccluded_ = false;
    if (this.$.tabMenu.open) {
      this.$.tabMenu.close();
    }
  }

  protected onSearchInput_(e: Event) {
    const input = e.target as HTMLInputElement;
    this.searchQuery_ = input.value;
    void this.refreshCandidates_();
  }

  private focusMenuItem_(item: HTMLElement, isFirst: boolean = false) {
    item.focus({preventScroll: true});
    const tabList = this.shadowRoot.querySelector<HTMLElement>('.tab-list');
    if (isFirst && tabList) {
      tabList.scrollTop = 0;
    } else {
      item.scrollIntoView(
          {block: 'nearest', inline: 'nearest', container: 'nearest'});
    }
  }

  protected onSearchKeydown_(e: KeyboardEvent) {
    if (e.isComposing || e.keyCode === 229) {
      e.stopPropagation();
      return;
    }
    FocusOutlineManager.forDocument(document).visible = true;
    if (e.key === 'Escape') {
      e.preventDefault();
      e.stopPropagation();
      this.$.tabMenu.close();
      this.$.shareTabsTrigger.focus();
      return;
    }
    if (e.key === 'Tab' && e.shiftKey) {
      e.preventDefault();
      e.stopPropagation();
      this.$.tabMenu.close();
      this.$.shareTabsTrigger.focus();
      return;
    }
    if (e.key === 'ArrowDown' || (e.key === 'Tab' && !e.shiftKey)) {
      const firstItem =
          this.$.tabMenu.querySelector<HTMLElement>('button.dropdown-item');
      if (firstItem) {
        e.preventDefault();
        e.stopPropagation();
        this.focusMenuItem_(firstItem, /*isFirst=*/ true);
        return;
      }
      if (e.key === 'Tab') {
        e.preventDefault();
        e.stopPropagation();
        this.$.tabMenu.close();
        this.$.shareTabsTrigger.focus();
        return;
      }
    }
    // Keep typing, Space, Backspace, arrows, and Enter inside #searchInput
    // rather than triggering cr-action-menu keyboard item navigation/closing.
    e.stopPropagation();
  }

  protected onSearchAreaMouseover_(e: Event) {
    // Prevent cr-action-menu's mouseover handler from moving focus to its
    // internal wrapper while the user is typing in #searchInput.
    e.stopPropagation();
  }

  protected onTabListMouseover_(e: Event) {
    // Prevent cr-action-menu's mouseover handler from stealing DOM focus away
    // from #searchInput or active keyboard navigation when hovering the list
    // (or when an unbounded surface opens under the cursor). CSS `:hover`
    // handles row hover feedback.
    e.stopPropagation();
  }

  protected onMenuKeydown_(e: KeyboardEvent) {
    FocusOutlineManager.forDocument(document).visible = true;
    const searchInput =
        this.shadowRoot.querySelector<HTMLInputElement>('#searchInput');
    if (searchInput && e.composedPath().includes(searchInput)) {
      return;
    }
    const closeArrow = this.isRtl_() ? 'ArrowRight' : 'ArrowLeft';
    if (e.key === 'Escape' || e.key === closeArrow) {
      e.preventDefault();
      e.stopPropagation();
      e.stopImmediatePropagation();
      this.$.tabMenu.close();
      this.$.shareTabsTrigger.focus();
      return;
    }
    if (e.key === 'ArrowUp' || e.key === 'ArrowDown' || e.key === 'Tab') {
      const items = Array.from(
          this.$.tabMenu.querySelectorAll<HTMLElement>('button.dropdown-item'));
      e.preventDefault();
      e.stopPropagation();
      e.stopImmediatePropagation();
      if (items.length === 0) {
        this.focusSearchInput_();
        return;
      }
      const focused = this.shadowRoot.activeElement as HTMLElement | null;
      const index = focused ? items.indexOf(focused) : -1;
      const movingBackward =
          e.key === 'ArrowUp' || (e.key === 'Tab' && e.shiftKey);
      if (movingBackward) {
        if (index <= 0) {
          this.focusSearchInput_();
        } else {
          this.focusMenuItem_(items[index - 1]!, /*isFirst=*/ index - 1 === 0);
        }
        return;
      }
      if (e.key === 'Tab' && index === items.length - 1) {
        this.$.tabMenu.close();
        this.$.shareTabsTrigger.focus();
        return;
      }
      const nextIndex = index === -1 ? 0 : (index + 1) % items.length;
      this.focusMenuItem_(items[nextIndex]!, /*isFirst=*/ nextIndex === 0);
    }
  }

  async onTabRowClick(e: Event, tab: chrome.glicPrivate.PinCandidateTab) {
    e.stopPropagation();
    if (!e.isTrusted || !this.isMenuInteractive_()) {
      return;
    }
    if (!this.connected_ || !this.documentId_) {
      return;
    }
    const isPinned = this.isTabPinned(tab);
    if (this.isTabRowDisabled(isPinned)) {
      return;
    }
    try {
      if (isPinned) {
        await chrome.glicPrivate.unpinTabs(this.documentId_, [tab.tabId], {
          unpinTrigger: 'candidates-toggle',
        });
      } else {
        await chrome.glicPrivate.pinTabs(this.documentId_, [tab.tabId]);
      }
    } catch {
      // Ignore transient errors (e.g. tab closed mid-click).
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'glic-tab-picker-app': GlicTabPickerAppElement;
  }
}

customElements.define(GlicTabPickerAppElement.is, GlicTabPickerAppElement);

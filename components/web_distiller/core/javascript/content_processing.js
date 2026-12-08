// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

const SVG_NAMESPACE = 'http://www.w3.org/2000/svg';
const XLINK_NAMESPACE = 'http://www.w3.org/1999/xlink';
const SMIL_TAG_NAMES = new Set([
  'animate',
  'animateColor',
  'animateMotion',
  'animateTransform',
  'discard',
  'set',
]);

/**
 * Classifies an anchor href attribute value.
 * @param {string} href The raw attribute value.
 * @return {'external'|'fragment'|'invalid'}
 */
function classifyHref(href) {
  if (!href) {
    return 'invalid';
  }
  if (href.startsWith('#')) {
    return href.length > 1 ? 'fragment' : 'invalid';
  }
  // Use a try-catch block to handle malformed URLs gracefully.
  try {
    const url = new URL(href, window.location.href);
    // In particular, reject javascript:.
    if (url.protocol === 'http:' || url.protocol === 'https:') {
      return 'external';
    }
  } catch (error) {
    // URL is malformed.
  }
  return 'invalid';
}

/**
 * Visits all links on the page, strip SVG SMIL animation elements, preserve
 * http and https links and have them open to new tab, and preserve non-empty
 * #in-page links. Remove (i.e., unwrap) otherwise.
 * @param {HTMLElement} element The element to sanitize links in.
 */
function sanitizeLinks(element) {
  // Remove SVG SMIL animation elements across the subtree before inspecting
  // links so they cannot animate href/xlink:href/target or discard nodes.
  // Use getElementsByTagNameNS() to avoid HTML/XML camelCase CSS selector
  // mismatches and leave non-SVG elements untouched.
  [...element.getElementsByTagNameNS(SVG_NAMESPACE, '*')].forEach(svgEl => {
    if (SMIL_TAG_NAMES.has(svgEl.localName)) {
      svgEl.remove();
    }
  });

  const unwrapElement = (el) => {
    const parent = el.parentNode;
    if (parent) {
      // Use Node.prototype.insertBefore directly so an HTMLFormElement parent
      // with a named child (e.g. <img name="insertBefore">) cannot clobber it.
      [...el.childNodes].forEach(node => {
        Node.prototype.insertBefore.call(parent, node, el);
      });

      // Remove the original anchor tag.
      el.remove();
    }
  };

  const allLinks = element.querySelectorAll('a, area');

  allLinks.forEach(linkElement => {
    const href = linkElement.getAttribute('href');
    const xlinkHref = linkElement.getAttributeNS(XLINK_NAMESPACE, 'href');

    if (href === null && xlinkHref === null) {
      // Without href, an HTML anchor can be a placeholder. Unwrap bare SVG
      // anchors and remove bare <area> elements as defense in depth.
      if (linkElement.namespaceURI === SVG_NAMESPACE ||
          linkElement.localName === 'area') {
        unwrapElement(linkElement);
      }
      return;
    }

    const hrefKind = href !== null ? classifyHref(href) : null;
    const xlinkHrefKind = xlinkHref !== null ? classifyHref(xlinkHref) : null;

    if (hrefKind === 'invalid' || xlinkHrefKind === 'invalid' ||
        (hrefKind !== null && xlinkHrefKind !== null &&
         hrefKind !== xlinkHrefKind)) {
      unwrapElement(linkElement);
      return;
    }

    const effectiveKind = hrefKind ?? xlinkHrefKind;
    // Strip xlink:show so SVG links cannot override target="_blank" or open
    // fragments in a new tab.
    linkElement.removeAttributeNS(XLINK_NAMESPACE, 'show');
    if (effectiveKind === 'external') {
      // Open to new tab. Use setAttribute() because SVGAElement.target is a
      // read-only SVGAnimatedString.
      linkElement.setAttribute('target', '_blank');
    } else {
      // Preserve non-empty #in-page links in the current document.
      linkElement.removeAttribute('target');
    }
  });
}

/**
 * Finds SVGs that use a local resource pointer (e.g. <use xlink:href="#...")
 * and adds a class to them for styling. This is necessary because CSS
 * selectors for namespaced attributes like `xlink:href` are not reliably
 * supported across all renderers.
 * @param {HTMLElement} element The element to search for SVGs in.
 */
function identifyEmptySVGs(element) {
  const svgs = element.getElementsByTagName('svg');
  for (const svg of svgs) {
    const useElement = svg.querySelector('use');
    if (!useElement) {
      continue;
    }

    const href = useElement.getAttribute('href');
    const xlinkHref = useElement.getAttribute('xlink:href');

    if (href?.startsWith('#') || xlinkHref?.startsWith('#')) {
      svg.classList.add('distilled-svg-with-local-ref');
    }
  }
}

// LINT.IfChange(AllowedIframeHosts)
const ALLOWED_IFRAME_HOSTS = new Set([
  'www.youtube.com',
  'youtube.com',
  'www.youtube-nocookie.com',
]);
// LINT.ThenChange(//components/web_distiller/core/viewer.h:AllowedIframeHosts)

/**
 * Strips disallowed embedded frame elements and non-allowlisted iframes, and
 * wraps surviving YouTube iframes with viewer styling.
 * @param {HTMLElement} element The element to sanitize iframes in.
 */
function sanitizeIframes(element) {
  const disallowedElements =
      element.querySelectorAll('frame, embed, object, fencedframe');
  for (const el of disallowedElements) {
    el.remove();
  }

  const iframes = element.querySelectorAll('iframe');
  for (const iframe of iframes) {
    const src = getAllowedYouTubeIframeSrc(iframe);
    if (!src) {
      iframe.remove();
      continue;
    }
    embedYoutubeIFrame(iframe, src);
  }
}

/**
 * Removes <meta> and <base> elements from a detached subtree before it is
 * inserted into the document, preventing <meta http-equiv="refresh">
 * navigations and base URL overrides.
 * @param {HTMLElement} element The detached element to sanitize.
 */
function sanitizeMetadataElements(element) {
  const metadataElements = element.querySelectorAll('meta, base');
  for (const el of metadataElements) {
    el.remove();
  }
}

/**
 * Returns the canonical URL string if an iframe element is an allowlisted
 * HTTPS YouTube video embed, or null otherwise.
 * @param {Element} iframe The iframe element to check.
 * @return {?string} The validated canonical URL, or null if disallowed.
 */
function getAllowedYouTubeIframeSrc(iframe) {
  if (!(iframe instanceof HTMLIFrameElement)) {
    return null;
  }

  if (iframe.hasAttribute('srcdoc')) {
    return null;
  }

  const src = iframe.getAttribute('src');
  if (!src) {
    return null;
  }

  try {
    const url = new URL(src);
    if (url.protocol === 'https:' && url.port === '' && url.username === '' &&
        url.password === '' && ALLOWED_IFRAME_HOSTS.has(url.hostname)) {
      return url.href;
    }
    return null;
  } catch (error) {
    return null;
  }
}

/**
 * Replaces the given YouTube iframe with a fresh, attribute-sanitized iframe
 * wrapped in a div.youtubeContainer for consistent viewer styling.
 * @param {HTMLElement} element The original iframe element to replace.
 * @param {string} src The validated canonical YouTube URL.
 */
function embedYoutubeIFrame(element, src) {
  const container = document.createElement('div');
  container.setAttribute('class', 'youtubeContainer');

  const cleanIframe = document.createElement('iframe');
  cleanIframe.setAttribute('class', 'youtubeIframe');
  cleanIframe.setAttribute('src', src);
  cleanIframe.setAttribute('allowfullscreen', '');
  cleanIframe.setAttribute('referrerpolicy', 'strict-origin-when-cross-origin');
  const title = element.getAttribute('title')?.trim();
  if (title) {
    cleanIframe.setAttribute('title', title);
  }
  const ariaLabel = element.getAttribute('aria-label')?.trim();
  if (ariaLabel) {
    cleanIframe.setAttribute('aria-label', ariaLabel);
  }

  container.appendChild(cleanIframe);
  element.replaceWith(container);
}

/**
 * Finds all tables within an element and wraps each in a div with the
 * 'scrollable-container' class to enable horizontal scrolling.
 * @param {HTMLElement} element The element to search for tables in.
*/
function wrapTables(element) {
  const containerClass = 'distilled-scrollable-container';
  const tables = element.querySelectorAll('table');
  tables.forEach(table => {
    const tableParent = table.parentElement;
    if (!tableParent || tableParent.classList.contains(containerClass)) {
      return;
    }

    const wrapper = document.createElement('div');
    wrapper.className = containerClass;

    tableParent.insertBefore(wrapper, table);
    wrapper.appendChild(table);
  });
}

/**
 * Removes descendants of the given container that are explicitly UI labels,
 * accessibility announcements, or visually hidden wrappers that survive
 * distillation. The container itself is never removed.
 * @param {HTMLElement} container The root element to search within.
 */
function removeExtraneousElementsFrom(container) {
  const accessibilitySelector =
      '[aria-live], [role="alert"], [role="status"], [role="log"]';
  const uiKeywords = [
    'advertisement',
    'sponsored',
    'supported by',
    'skip advertisement',
  ];
  const removableTags = [
    'DIV',     'SPAN', 'P',   'SECTION', 'ASIDE',      'HEADER', 'FOOTER',
    'ARTICLE', 'MAIN', 'NAV', 'FIGURE',  'FIGCAPTION', 'UL',     'OL',
    'LI',      'B',    'I',   'STRONG',  'EM',
  ];

  /**
   * Predicate to decide whether an Element can be removed.
   * @param {HTMLElement} elt The element to check.
   * @return {boolean}
   */
  const shouldRemoveNode = (elt) => {
    // 1. Remove short accessibility announcements.
    if (elt.matches(accessibilitySelector)) {
      if (elt.textContent.trim().length < 200) {
        return true;
      }
    }

    const textContent = elt.textContent;

    // 2. Remove short labels like "Advertisement" or "Sponsored".
    if (textContent.length > 0 && textContent.length < 100) {
      const text = textContent.trim().toLowerCase();
      if (text.length > 0 && text.length < 40 &&
          uiKeywords.some(keyword => text.includes(keyword))) {
        return true;
      }
    }

    // 3. Remove visually hidden elements.
    if (removableTags.includes(elt.tagName) &&
        !elt.classList.contains('youtubeContainer')) {
      const rect = elt.getBoundingClientRect();
      if (rect.width === 0 && rect.height === 0 &&
          textContent.trim().length === 0) {
        return true;
      }
    }

    return false;
  };

  const walker = document.createTreeWalker(container, NodeFilter.SHOW_ELEMENT);
  let prevElt = container;
  let elt = walker.nextNode();
  while (elt) {
    if (shouldRemoveNode(elt)) {
      walker.currentNode = prevElt;  // Rewind to safety.
      elt.remove();
    } else {
      prevElt = elt;  // Can advance.
    }
    elt = walker.nextNode();
  }
}

// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Test that the JS file is loaded and the test is running.
suite('AddClassesToYTIFramesTest', function() {
  test('Correctly transforms allowed https yt iframes', async function() {
    // Use a dynamic import since this file is not executed as a module from
    // distilled_page_js_browsertest.cc
    const {assert} = await import('./index.js');

    const allowedUrls = [
      'https://www.youtube.com',
      'https://www.youtube.com/embed/dQw4w9WgXcQ',
      'https://youtube.com/embed/dQw4w9WgXcQ',
      'https://www.youtube-nocookie.com/embed/dQw4w9WgXcQ',
    ];

    for (const url of allowedUrls) {
      const container = document.createElement('div');
      const iframe = document.createElement('iframe');
      iframe.setAttribute('src', url);
      container.appendChild(iframe);

      sanitizeIframes(container);

      const ytContainers = container.getElementsByClassName('youtubeContainer');
      assert.equal(1, ytContainers.length, `Expected wrapper for ${url}`);
      const rebuilt = container.querySelectorAll('iframe');
      assert.equal(1, rebuilt.length);
      assert.notEqual(iframe, rebuilt[0]);
      assert.equal(ytContainers[0], rebuilt[0].parentElement);
      assert.equal('youtubeIframe', rebuilt[0].className);
      assert.equal(new URL(url).href, rebuilt[0].getAttribute('src'));
      assert.isFalse(rebuilt[0].hasAttribute('frameborder'));
      assert.equal('', rebuilt[0].getAttribute('allowfullscreen'));
      assert.equal(
          'strict-origin-when-cross-origin',
          rebuilt[0].getAttribute('referrerpolicy'));
      assert.isFalse(rebuilt[0].hasAttribute('title'));
      assert.isFalse(rebuilt[0].hasAttribute('aria-label'));
    }
  });

  test(
      'Rebuilds allowed yt iframe and strips attacker attributes',
      async function() {
        const {assert} = await import('./index.js');

        const container = document.createElement('div');
        const original = document.createElement('iframe');
        original.setAttribute(
            'src', '  https://www.youtube.com/embed/dQw4w9WgXcQ  ');
        original.setAttribute('title', '  Demo video  ');
        original.setAttribute('aria-label', '  YouTube video player  ');
        original.setAttribute(
            'allow', 'camera; microphone; geolocation; autoplay');
        original.setAttribute('name', 'attackerFrame');
        original.setAttribute('referrerpolicy', 'unsafe-url');
        original.setAttribute('style', 'position:fixed;inset:0');
        original.setAttribute('id', 'spoofed-id');
        original.setAttribute('data-foo', 'bar');
        original.setAttribute('onload', 'alert(1)');
        container.appendChild(original);

        sanitizeIframes(container);

        const iframes = container.querySelectorAll('iframe');
        assert.equal(1, iframes.length);
        const rebuilt = iframes[0];
        assert.notEqual(original, rebuilt);
        assert.equal(
            'https://www.youtube.com/embed/dQw4w9WgXcQ',
            rebuilt.getAttribute('src'));
        assert.equal('youtubeIframe', rebuilt.className);
        assert.equal('Demo video', rebuilt.getAttribute('title'));
        assert.equal(
            'YouTube video player', rebuilt.getAttribute('aria-label'));
        assert.isFalse(rebuilt.hasAttribute('frameborder'));
        assert.equal('', rebuilt.getAttribute('allowfullscreen'));
        assert.equal(
            'strict-origin-when-cross-origin',
            rebuilt.getAttribute('referrerpolicy'));

        for (const attr
                 of ['allow', 'name', 'style', 'id', 'data-foo', 'onload']) {
          assert.isFalse(
              rebuilt.hasAttribute(attr),
              `Expected attribute ${attr} to be stripped`);
        }

        // Empty and whitespace-only title/aria-label attributes should not be
        // copied.
        for (const blank of ['', '   \t\n  ']) {
          const blankContainer = document.createElement('div');
          const blankIframe = document.createElement('iframe');
          blankIframe.setAttribute(
              'src', 'https://www.youtube.com/embed/dQw4w9WgXcQ');
          blankIframe.setAttribute('title', blank);
          blankIframe.setAttribute('aria-label', blank);
          blankContainer.appendChild(blankIframe);

          sanitizeIframes(blankContainer);

          const rebuiltBlank = blankContainer.querySelector('iframe');
          assert.isNotNull(rebuiltBlank);
          assert.isFalse(rebuiltBlank.hasAttribute('title'));
          assert.isFalse(rebuiltBlank.hasAttribute('aria-label'));
        }
      });

  test(
      'Replaces yt iframe inside form with clobbered replaceChild',
      async function() {
        const {assert} = await import('./index.js');

        const container = document.createElement('div');
        const form = document.createElement('form');
        const clobber = document.createElement('img');
        clobber.setAttribute('name', 'replaceChild');
        const original = document.createElement('iframe');
        original.setAttribute(
            'src', 'https://www.youtube.com/embed/dQw4w9WgXcQ');
        form.appendChild(clobber);
        form.appendChild(original);
        container.appendChild(form);

        sanitizeIframes(container);

        const ytContainers = form.getElementsByClassName('youtubeContainer');
        assert.equal(1, ytContainers.length);
        const iframes = form.querySelectorAll('iframe');
        assert.equal(1, iframes.length);
        assert.notEqual(original, iframes[0]);
        assert.equal(ytContainers[0], iframes[0].parentElement);
        assert.equal('youtubeIframe', iframes[0].className);
        assert.equal(
            'https://www.youtube.com/embed/dQw4w9WgXcQ',
            iframes[0].getAttribute('src'));
      });

  test('Removes non-yt iframes', async function() {
    const {assert} = await import('./index.js');

    const container = document.createElement('div');
    const iframe = document.createElement('iframe');
    iframe.setAttribute('src', 'https://www.tubeyou.com');
    container.appendChild(iframe);

    sanitizeIframes(container);

    assert.equal(0, container.querySelectorAll('iframe').length);
    assert.equal(
        0, container.getElementsByClassName('youtubeContainer').length);
  });

  test('Removes data-src bypass and spoofed-host iframes', async function() {
    const {assert} = await import('./index.js');

    const container = document.createElement('div');
    const dataSrcBypass = document.createElement('iframe');
    dataSrcBypass.setAttribute('src', 'https://evil.example/phish');
    dataSrcBypass.setAttribute(
        'data-src', 'https://www.youtube.com/embed/dQw4w9WgXcQ');
    container.appendChild(dataSrcBypass);

    const spoofedUrls = [
      'https://youtube.com.evil.example/embed/abc',
      'https://evil.example/?//www.youtube.com/embed/abc',
      'https://notyoutube.com/embed/abc',
    ];
    for (const url of spoofedUrls) {
      const iframe = document.createElement('iframe');
      iframe.setAttribute('src', url);
      container.appendChild(iframe);
    }

    sanitizeIframes(container);

    assert.equal(0, container.querySelectorAll('iframe').length);
  });

  test('Removes srcdoc iframes even with valid yt src', async function() {
    const {assert} = await import('./index.js');

    const container = document.createElement('div');
    const withValidSrc = document.createElement('iframe');
    withValidSrc.setAttribute('src', 'https://www.youtube.com/embed/abc');
    withValidSrc.setAttribute('srcdoc', '<p>phish</p>');
    container.appendChild(withValidSrc);

    const srcdocOnly = document.createElement('iframe');
    srcdocOnly.setAttribute('srcdoc', '<p>phish</p>');
    container.appendChild(srcdocOnly);

    sanitizeIframes(container);

    assert.equal(0, container.querySelectorAll('iframe').length);
  });

  test(
      'Removes non-https, malformed, port, credential, and empty src iframes',
      async function() {
        const {assert} = await import('./index.js');

        const disallowedUrls = [
          'http://www.youtube.com/embed/abc',
          '//www.youtube.com/embed/abc',
          'javascript:alert(1)',
          'data:text/html,<p>phish</p>',
          'about:blank',
          'https://www.youtube.com:8443/embed/abc',
          'https://user:pass@www.youtube.com/embed/abc',
          '',
        ];

        const container = document.createElement('div');
        for (const url of disallowedUrls) {
          const iframe = document.createElement('iframe');
          iframe.setAttribute('src', url);
          container.appendChild(iframe);
        }
        // Also test an iframe with no src attribute at all.
        container.appendChild(document.createElement('iframe'));

        sanitizeIframes(container);

        assert.equal(0, container.querySelectorAll('iframe').length);
      });

  test(
      'Removes consecutive attacker iframes while keeping valid yt iframe',
      async function() {
        const {assert} = await import('./index.js');

        const container = document.createElement('div');
        for (let i = 0; i < 3; i++) {
          const bad = document.createElement('iframe');
          bad.setAttribute('src', `https://evil${i}.example/phish`);
          container.appendChild(bad);
        }
        const good = document.createElement('iframe');
        good.setAttribute('src', 'https://www.youtube.com/embed/dQw4w9WgXcQ');
        container.appendChild(good);

        sanitizeIframes(container);

        const remaining = container.querySelectorAll('iframe');
        assert.equal(1, remaining.length);
        assert.notEqual(good, remaining[0]);
        assert.equal(
            'https://www.youtube.com/embed/dQw4w9WgXcQ',
            remaining[0].getAttribute('src'));
        assert.equal('youtubeIframe', remaining[0].className);
        assert.equal(
            1, container.getElementsByClassName('youtubeContainer').length);
      });

  test(
      'Removes frame, embed, object, and fencedframe elements',
      async function() {
        const {assert} = await import('./index.js');

        const container = document.createElement('div');

        const frame = document.createElement('frame');
        frame.setAttribute('src', 'https://www.youtube.com/embed/abc');
        container.appendChild(frame);

        const embed = document.createElement('embed');
        embed.setAttribute('src', 'https://www.youtube.com/embed/abc');
        container.appendChild(embed);

        const object = document.createElement('object');
        object.setAttribute('data', 'https://www.youtube.com/embed/abc');
        const nestedIframe = document.createElement('iframe');
        nestedIframe.setAttribute('src', 'https://www.youtube.com/embed/abc');
        object.appendChild(nestedIframe);
        container.appendChild(object);

        const fenced = document.createElement('fencedframe');
        fenced.setAttribute('src', 'https://www.youtube.com/embed/abc');
        container.appendChild(fenced);

        sanitizeIframes(container);

        assert.equal(
            0,
            container
                .querySelectorAll('frame, embed, object, fencedframe, iframe')
                .length);
      });

  test('Removes foreign-namespace svg iframe elements', async function() {
    const {assert} = await import('./index.js');

    const container = document.createElement('div');
    container.innerHTML =
        '<svg><iframe src="https://www.youtube.com/embed/dQw4w9WgXcQ">' +
        '</iframe></svg>';

    sanitizeIframes(container);

    assert.equal(0, container.querySelectorAll('iframe').length);
    assert.equal(
        0, container.getElementsByClassName('youtubeContainer').length);
  });
});

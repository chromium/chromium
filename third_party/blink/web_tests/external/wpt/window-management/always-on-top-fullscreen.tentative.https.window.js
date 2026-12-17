// META: global=window
// META: timeout=long
// META: script=/common/get-host-info.sub.js
// META: script=/common/utils.js
// META: script=/common/dispatcher/dispatcher.js
// META: script=/resources/testdriver.js
// META: script=/resources/testdriver-vendor.js
'use strict';

async function openWindowWithFeatures(t, features, targetWindow = window) {
  await test_driver.bless('window.open', null, targetWindow);
  const popup = targetWindow.open('/resources/blank.html', '', features);
  assert_not_equals(popup, null,
                    `window.open with '${features}' should succeed`);
  t.add_cleanup(() => {
    popup.close();
  });
  return popup;
}

function waitForLoad(targetWindow) {
  return new Promise(resolve => {
    if (targetWindow.location.href.endsWith('/resources/blank.html') &&
        targetWindow.document.readyState === 'complete') {
      resolve();
      return;
    }
    targetWindow.addEventListener('load', resolve, {once: true});
  });
}

promise_test(async t => {
  await test_driver.set_permission({name: 'window-management'}, 'granted');

  // Normal popups should still support fullscreen.
  const normalPopup = await openWindowWithFeatures(t, 'popup');
  await waitForLoad(normalPopup);
  assert_false(normalPopup.alwaysOnTopPopup);
  assert_true(normalPopup.document.fullscreenEnabled,
              'Normal popups should still support fullscreen');
  normalPopup.close();

  const popup = await openWindowWithFeatures(t, 'popup,alwaysOnTop=true');
  assert_implements_optional(
      popup.alwaysOnTopPopup,
      'User agent must support always-on-top popups for this test');
  assert_false(
      popup.document.fullscreenEnabled,
      'fullscreenEnabled should be false synchronously on an always-on-top popup');
  await waitForLoad(popup);
  assert_true(popup.alwaysOnTopPopup);
  assert_false(
      popup.document.fullscreenEnabled,
      'fullscreenEnabled should be false after load on an always-on-top popup');

  await test_driver.bless('request fullscreen', null, popup);
  await promise_rejects_js(
      t, popup.TypeError, popup.document.body.requestFullscreen(),
      'requestFullscreen should reject with TypeError in an always-on-top popup');

  // Same-origin iframe inside an always-on-top popup.
  const sameOriginIframe = popup.document.createElement('iframe');
  sameOriginIframe.allow = 'fullscreen';
  sameOriginIframe.src = '/resources/blank.html';
  popup.document.body.appendChild(sameOriginIframe);
  await new Promise(resolve => sameOriginIframe.addEventListener(
                        'load', resolve, {once: true}));
  assert_false(
      sameOriginIframe.contentDocument.fullscreenEnabled,
      'fullscreenEnabled should be false in a same-origin iframe inside an always-on-top popup');
  await test_driver.bless('request fullscreen in iframe', null,
                          sameOriginIframe.contentWindow);
  await promise_rejects_js(
      t, sameOriginIframe.contentWindow.TypeError,
      sameOriginIframe.contentDocument.body.requestFullscreen(),
      'requestFullscreen should reject with TypeError in a same-origin iframe inside an always-on-top popup');

  // Cross-origin iframe inside an always-on-top popup.
  const uuid = token();
  const remoteCtx = new RemoteContext(uuid);
  const crossOriginIframe = popup.document.createElement('iframe');
  crossOriginIframe.allow = 'fullscreen';
  crossOriginIframe.src = `${
      get_host_info()
          .HTTPS_REMOTE_ORIGIN}/common/dispatcher/remote-executor.html?uuid=${
      uuid}`;
  popup.document.body.appendChild(crossOriginIframe);
  const iframeResult = await remoteCtx.execute_script(async () => {
    const loadScript = src => new Promise((resolve, reject) => {
      const script = document.createElement('script');
      script.src = src;
      script.onload = resolve;
      script.onerror = reject;
      document.head.appendChild(script);
    });
    await loadScript('/resources/testdriver.js');
    await loadScript('/resources/testdriver-vendor.js');
    test_driver.set_test_context(window.top.opener);
    await test_driver.bless('request fullscreen in cross-origin iframe');
    const hadActivation = navigator.userActivation.isActive;
    let errorName = null;
    try {
      await document.body.requestFullscreen();
    } catch (error) {
      errorName = error.name;
    }
    return {
      hadActivation,
      fullscreenEnabled: document.fullscreenEnabled,
      errorName,
    };
  });
  assert_true(
      iframeResult.hadActivation,
      'cross-origin iframe should have transient user activation before requesting fullscreen');
  assert_false(
      iframeResult.fullscreenEnabled,
      'fullscreenEnabled should be false in a cross-origin iframe inside an always-on-top popup');
  assert_equals(
      iframeResult.errorName, 'TypeError',
      'requestFullscreen should reject with TypeError in a cross-origin iframe inside an always-on-top popup');
}, 'Fullscreen is disallowed in an always-on-top popup and its iframes');

promise_test(async t => {
  await test_driver.set_permission({name: 'window-management'}, 'granted');
  const popup = await openWindowWithFeatures(t, 'popup,alwaysOnTop=true');
  assert_implements_optional(
      popup.alwaysOnTopPopup,
      'User agent must support always-on-top popups for this test');
  await waitForLoad(popup);
  assert_true(popup.alwaysOnTopPopup);

  // Navigate the always-on-top popup cross-origin with COOP: same-origin.
  const uuid = token();
  const remoteCtx = new RemoteContext(uuid);
  t.add_cleanup(() => remoteCtx.execute_script(() => {
    executor.suspend(() => window.close());
  }));
  popup.location.href =
      `${
          get_host_info()
              .HTTPS_REMOTE_ORIGIN}/common/dispatcher/remote-executor.html` +
      `?uuid=${uuid}&pipe=header(Cross-Origin-Opener-Policy,same-origin)`;

  const fullscreenEnabled =
      await remoteCtx.execute_script(() => document.fullscreenEnabled);
  assert_false(
      fullscreenEnabled,
      'fullscreenEnabled should remain false after cross-origin COOP navigation');
}, 'Fullscreen remains disallowed after cross-origin COOP navigation');

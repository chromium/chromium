(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  var {session, dp} = await testRunner.startBlank(
      'Tests Emulation.setDeviceMetricsOverride(scrollbarType) affects scrollbar width.');

  await session.navigate('../resources/set-scrollbars-hidden.html');

  async function getScrollbarWidth() {
    return await session.evaluate(`
      (function() {
        var outer = document.querySelector('.outer');
        // Force layout
        outer.scrollTop = 200;
        return outer.offsetWidth - outer.clientWidth;
      })()
    `);
  }

  const initialScrollbarWidth = await getScrollbarWidth();
  testRunner.log(`Initial scrollbar width: ${initialScrollbarWidth}`);

  // Test 1: Mobile: false, ScrollbarType: overlay
  testRunner.log('1. Mobile: false, ScrollbarType: overlay');
  await dp.Emulation.setDeviceMetricsOverride({
    width: 0,
    height: 0,
    deviceScaleFactor: 0,
    mobile: false,
    scrollbarType: 'overlay'
  });
  const overlayWidth = await getScrollbarWidth();
  testRunner.log(
      overlayWidth === 0 ?
          'Scrollbar width is 0 (overlay)' :
          `ERROR: Scrollbar width is expected to be 0, but got ${
              overlayWidth}`);

  // Test 2: Mobile: true, ScrollbarType: default
  testRunner.log('2. Mobile: true, ScrollbarType: default');
  await dp.Emulation.setDeviceMetricsOverride({
    width: 400,
    height: 600,
    deviceScaleFactor: 2,
    mobile: true,
    scrollbarType: 'default'
  });
  const mobileDefaultWidth = await getScrollbarWidth();
  testRunner.log(
      mobileDefaultWidth === 0 ?
          'Scrollbar width is 0 (overlay forced by mobile)' :
          `ERROR: Scrollbar width is expected to be 0, but got ${
              mobileDefaultWidth}`);

  // Test 3: Mobile: true, ScrollbarType: overlay
  testRunner.log('3. Mobile: true, ScrollbarType: overlay');
  await dp.Emulation.setDeviceMetricsOverride({
    width: 400,
    height: 600,
    deviceScaleFactor: 2,
    mobile: true,
    scrollbarType: 'overlay'
  });
  const mobileOverlayWidth = await getScrollbarWidth();
  testRunner.log(
      mobileOverlayWidth === 0 ?
          'Scrollbar width is 0 (overlay)' :
          `ERROR: Scrollbar width is expected to be 0, but got ${
              mobileOverlayWidth}`);

  // Test 4: Mobile: false, ScrollbarType: default
  testRunner.log('4. Mobile: false, ScrollbarType: default');
  // Explicitly clear override to see if it resets.
  // Although setDeviceMetricsOverride should handle it.
  await dp.Emulation.clearDeviceMetricsOverride();
  await dp.Emulation.setDeviceMetricsOverride({
    width: 0,
    height: 0,
    deviceScaleFactor: 0,
    mobile: false,
    scrollbarType: 'default'
  });
  const defaultWidth = await getScrollbarWidth();
  testRunner.log(
      defaultWidth === initialScrollbarWidth ?
          'Scrollbar width is restored to initial (default)' :
          `ERROR: Scrollbar width is expected to be ${
              initialScrollbarWidth}, but got ${defaultWidth}`);

  // Test 5: Mobile: false, ScrollbarType: classic
  testRunner.log('5. Mobile: false, ScrollbarType: classic');
  await dp.Emulation.setDeviceMetricsOverride({
    width: 0,
    height: 0,
    deviceScaleFactor: 0,
    mobile: false,
    scrollbarType: 'classic'
  });
  const classicWidth = await getScrollbarWidth();
  testRunner.log(
      classicWidth > 0 ?
          'Scrollbar width is non-zero (classic)' :
          `ERROR: Scrollbar width is expected to be non-zero, but got ${
              classicWidth}`);

  // Test 6: Mobile: true, ScrollbarType: classic
  testRunner.log('6. Mobile: true, ScrollbarType: classic');
  await dp.Emulation.setDeviceMetricsOverride({
    width: 400,
    height: 600,
    deviceScaleFactor: 2,
    mobile: true,
    scrollbarType: 'classic'
  });
  const mobileClassicWidth = await getScrollbarWidth();
  testRunner.log(
      mobileClassicWidth > 0 ?
          'Scrollbar width is non-zero (classic overrides mobile)' :
          `ERROR: Scrollbar width is expected to be non-zero, but got ${
              mobileClassicWidth}`);

  // Test 7: Mobile: true, ScrollbarType: classic
  // clientWidth on the viewport element must still be layout-updated, even
  // though mobile emulation sets the global overlay flag.
  // Regression test for the element.cc fast path that previously skipped
  // UpdateStyleAndLayoutForNode() when the global flag was set.
  testRunner.log(
      '7. Mobile: true, ScrollbarType: classic; clientWidth is layout-updated');
  // Set override before navigating so the page loads at the emulated size.
  await dp.Emulation.setDeviceMetricsOverride({
    width: 400,
    height: 600,
    deviceScaleFactor: 2,
    mobile: true,
    scrollbarType: 'classic'
  });
  await session.navigate('data:text/html,<!DOCTYPE html><body></body>');
  const clientWidthResult = await session.evaluate(`
    (function() {
      // Record baseline (clean layout), then create vertical overflow without
      // any intervening forced layout. clientWidth must reflect the classic
      // scrollbar taking space, so it must be less than the baseline.
      const baseline = document.documentElement.clientWidth;
      const div = document.createElement('div');
      div.style.height = '2000px';
      document.body.appendChild(div);
      return {baseline, withOverflow: document.documentElement.clientWidth};
    })()
  `);
  testRunner.log(
      clientWidthResult.withOverflow < clientWidthResult.baseline ?
          'clientWidth is reduced by classic scrollbar (layout updated correctly)' :
          `ERROR: clientWidth should decrease when overflow is added, ` +
              `baseline=${clientWidthResult.baseline}, got ${
                  clientWidthResult.withOverflow}`);

  await dp.Emulation.clearDeviceMetricsOverride();
  testRunner.completeTest();
})

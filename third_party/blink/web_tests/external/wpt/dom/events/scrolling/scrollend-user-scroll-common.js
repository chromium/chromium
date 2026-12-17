
function getViewportOffset(element) {
  let offsetX = 0;
  let offsetY = 0;
  let win = element.ownerDocument.defaultView;
  while (win && win.frameElement) {
    const frame = win.frameElement;
    const frameRect = frame.getBoundingClientRect();
    const frameStyle = frame.ownerDocument.defaultView.getComputedStyle(frame);
    offsetX += frameRect.left + (parseFloat(frameStyle.borderLeftWidth) || 0) +
        (parseFloat(frameStyle.paddingLeft) || 0);
    offsetY += frameRect.top + (parseFloat(frameStyle.borderTopWidth) || 0) +
        (parseFloat(frameStyle.paddingTop) || 0);
    win = win.parent;
  }
  return {x: offsetX, y: offsetY};
}

async function test_scrollend_on_touch_drag(t, target_div) {
  await waitForScrollReset(t, target_div);
  await waitForCompositorReady();

  const targetScrollendPromise = waitForScrollendEventNoTimeout(target_div);
  verifyNoScrollendOnDocument(t);

  let scrollend_count = 0;
  const scrollend_listener = () => {
    scrollend_count += 1;
  };
  target_div.addEventListener("scrollend", scrollend_listener);
  t.add_cleanup(() => {
    target_div.removeEventListener('scrollend', scrollend_listener);
  });

  // Perform a touch drag on target div and wait for target_div to get
  // a scrollend event.
  await new test_driver.Actions()
    .addPointer('TestPointer', 'touch')
    .pointerMove(0, 0, { origin: target_div }) // 0, 0 is center of element.
    .pointerDown()
    .addTick()
    .pointerMove(0, -40, { origin: target_div }) //  Drag up to move down.
    .addTick()
    .pause(200) //  Prevent inertial scroll.
    .pointerMove(0, -60, { origin: target_div })
    .addTick()
    .pause(200) //  Prevent inertial scroll.
    .pointerUp()
    .send();

  await targetScrollendPromise;

  assert_true(target_div.scrollTop > 0);
  await verifyScrollStopped(t, target_div);
  assert_equals(scrollend_count, 1);
}

async function test_scrollend_on_scrollbar_gutter_click(t, target_div) {
  const scrollbar_width = getVerticalScrollbarWidth(target_div);
  assert_greater_than(scrollbar_width, 0,
                      'Expected visible vertical scrollbar');

  await waitForScrollReset(t, target_div);
  await waitForCompositorReady();

  const targetScrollendPromise = waitForScrollendEventNoTimeout(target_div);
  verifyNoScrollendOnDocument(t);

  const bounds = target_div.getBoundingClientRect();
  const offset = getViewportOffset(target_div);
  const styles =
      target_div.ownerDocument.defaultView.getComputedStyle(target_div);
  const borderRight = parseFloat(styles.borderRightWidth) || 0;
  const borderTop = parseFloat(styles.borderTopWidth) || 0;
  const borderBottom = parseFloat(styles.borderBottomWidth) || 0;
  const horizontal_scrollbar_height = target_div.offsetHeight -
      target_div.clientHeight - borderTop - borderBottom;
  // Some versions of webdriver have been known to frown at non-int arguments
  // to pointerMove.
  const x =
      Math.round(offset.x + bounds.right - borderRight - scrollbar_width / 2);
  const y = Math.round(offset.y + bounds.bottom - borderBottom -
                       horizontal_scrollbar_height - scrollbar_width - 10);
  await new test_driver.Actions()
    .addPointer('TestPointer', 'mouse')
    .pointerMove(x, y, { origin: 'viewport' })
    .pointerDown()
    .addTick()
    .pointerUp()
    .send();

  await targetScrollendPromise;
  assert_true(target_div.scrollTop > 0);
  await verifyScrollStopped(t, target_div);
}

async function test_scrollend_on_scrollbar_thumb_drag(t, target_div) {
  const scrollbar_width = getVerticalScrollbarWidth(target_div);
  assert_greater_than(scrollbar_width, 0,
                      'Expected visible vertical scrollbar');

  await waitForScrollReset(t, target_div);
  await waitForCompositorReady();

  const targetScrollendPromise = waitForScrollendEventNoTimeout(target_div);
  verifyNoScrollendOnDocument(t);

  const bounds = target_div.getBoundingClientRect();
  const offset = getViewportOffset(target_div);
  const styles =
      target_div.ownerDocument.defaultView.getComputedStyle(target_div);
  const borderRight = parseFloat(styles.borderRightWidth) || 0;
  const borderTop = parseFloat(styles.borderTopWidth) || 0;
  // Some versions of webdriver have been known to frown at non-int arguments
  // to pointerMove.
  const x =
      Math.round(offset.x + bounds.right - borderRight - scrollbar_width / 2);
  const y =
      Math.round(offset.y + bounds.top + borderTop + scrollbar_width + 15);
  const dy = 30;
  await new test_driver.Actions()
    .addPointer('TestPointer', 'mouse')
    .pointerMove(x, y, { origin: 'viewport' })
    .pointerDown()
    .pointerMove(x, y + dy, { origin: 'viewport' })
    .addTick()
    .pointerUp()
    .send();

  await targetScrollendPromise;
  assert_true(target_div.scrollTop > 0);
  await verifyScrollStopped(t, target_div);
}

async function test_scrollend_on_mousewheel_scroll(t, target_div, frame) {
  await waitForScrollReset(t, target_div);
  await waitForCompositorReady();

  const targetScrollendPromise = waitForScrollendEventNoTimeout(target_div);
  verifyNoScrollendOnDocument(t);

  let scroll_origin = target_div;
  if (frame) {
    // chromedriver doesn't support passing { origin: element }
    // for an element within a subframe. Use the frame element itself.
    scroll_origin = frame;
  }
  const x = 0;
  const y = 0;
  const dx = 0;
  const dy = 40;
  await new test_driver.Actions()
  .scroll(x, y, dx, dy, { origin: scroll_origin })
  .send();

  await targetScrollendPromise;
  assert_true(target_div.scrollTop > 0);
  await verifyScrollStopped(t, target_div);
}

async function test_scrollend_on_keyboard_scroll(t, target_div) {
  await waitForScrollReset(t, target_div);
  await waitForCompositorReady();

  verifyNoScrollendOnDocument(t);
  const targetScrollendPromise = waitForScrollendEventNoTimeout(target_div);

  target_div.focus();
  await window.test_driver.send_keys(target_div, '\ue015');

  await targetScrollendPromise;
  assert_true(target_div.scrollTop > 0);
  await verifyScrollStopped(t, target_div);
}

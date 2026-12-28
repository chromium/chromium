# META: timeout=long

# Longer timeout, so that a browser that waits for a navigation timeout in each
# subtest still reports each subtest's result.

import time

import pytest
from webdriver import error

from tests.support.classic.asserts import assert_success
from tests.support.sync import Poll


def forward(session):
    return session.transport.send(
        "POST", "session/{session_id}/forward".format(**vars(session)))


def frame_url(session, frame):
    session.switch_to_frame(frame)
    try:
        return session.execute_script("return document.URL;")
    finally:
        session.switch_to_parent_frame()


def wait_for_frame_url(session, frame, url, message):
    # The frame may be navigating while it's polled.
    Poll(session, ignored_exceptions=error.WebDriverException, message=message).until(
        lambda s: frame_url(s, frame) == url)


def navigate_frame(session, frame, url):
    # Navigating the frame from its parent adds a session history entry.
    session.execute_script("arguments[0].src = arguments[1];", args=[frame, url])
    wait_for_frame_url(session, frame, url, "The frame did not navigate")


def slow_content(url, html, domain):
    # The document loads a slow image with a URL of its own each time, so that no cache makes a load fast.
    image_url = url("/webdriver/tests/support/html/default.html", domain=domain, query="pipe=trickle(d1)")
    return """{}<script>
        const image = document.createElement('img');
        image.src = '{}&' + Math.random();
        document.body.append(image);
    </script>""".format(html, image_url)


@pytest.mark.parametrize("domain", ["", "alt"], ids=["same_origin", "cross_origin"])
def test_navigated_iframe(session, inline, iframe, domain):
    frame_contents = ["<p>frame 1</p>", "<p>frame 2</p>"]
    frame_pages = [inline(content, domain=domain) for content in frame_contents]
    page = inline(iframe(frame_contents[0], domain=domain))

    session.url = page
    frame = session.find.css("iframe", all=False)
    navigate_frame(session, frame, frame_pages[1])
    session.back()
    wait_for_frame_url(session, frame, frame_pages[0], "Back did not go back")

    response = forward(session)
    assert_success(response)

    assert session.url == page
    wait_for_frame_url(session, frame, frame_pages[1], "The frame did not go forward")


@pytest.mark.parametrize("domain", ["", "alt"], ids=["same_origin", "cross_origin"])
def test_navigated_iframe_with_child_frame(session, inline, iframe, domain):
    child_frame = iframe("<p>child</p>", domain=domain)
    frame_contents = ["<p>frame 1</p>" + child_frame, "<p>frame 2</p>" + child_frame]
    frame_pages = [inline(content, domain=domain) for content in frame_contents]
    page = inline(iframe(frame_contents[0], domain=domain))

    session.url = page
    frame = session.find.css("iframe", all=False)
    navigate_frame(session, frame, frame_pages[1])
    session.back()
    wait_for_frame_url(session, frame, frame_pages[0], "Back did not go back")

    response = forward(session)
    assert_success(response)

    assert session.url == page
    wait_for_frame_url(session, frame, frame_pages[1], "The frame did not go forward")


@pytest.mark.parametrize("domain", ["", "alt"], ids=["same_origin", "cross_origin"])
def test_fragment_navigation_in_iframe(session, inline, iframe, domain):
    frame_content = "<p>frame</p>"
    frame_page = inline(frame_content, domain=domain)
    frame_pages = [frame_page, frame_page + "#foo"]
    page = inline(iframe(frame_content, domain=domain))

    session.url = page
    frame = session.find.css("iframe", all=False)
    navigate_frame(session, frame, frame_pages[1])
    session.back()
    wait_for_frame_url(session, frame, frame_pages[0], "Back did not go back")

    response = forward(session)
    assert_success(response)

    assert session.url == page
    wait_for_frame_url(session, frame, frame_pages[1], "The frame did not go forward")


@pytest.mark.parametrize("domain", ["", "alt"], ids=["same_origin", "cross_origin"])
def test_waits_for_navigated_iframe_to_load(session, inline, iframe, url, domain):
    # "If the previous step completed results in a pageHide event firing, wait until pageShow event fires": the
    # document that Forward loads in the frame fires pageshow after its load event.
    frame_contents = ["<p>frame 1</p>", slow_content(url, "<p>frame 2</p>", domain)]
    frame_pages = [inline(content, domain=domain) for content in frame_contents]
    page = inline(iframe(frame_contents[0], domain=domain))

    session.url = page
    frame = session.find.css("iframe", all=False)
    navigate_frame(session, frame, frame_pages[1])
    session.back()
    wait_for_frame_url(session, frame, frame_pages[0], "Back did not go back")

    start = time.monotonic()
    response = forward(session)
    assert_success(response)
    # The image takes a second to load, so a Forward that waits for the frame's load takes at least that long. Checking
    # the frame's state after the command doesn't tell, since a command in the frame waits for its load to end.
    assert time.monotonic() - start >= 1

    session.switch_to_frame(frame)
    assert session.execute_script("return [document.URL, document.readyState];") == [frame_pages[1], "complete"]

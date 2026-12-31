// META: title=EventSource: null character in response
      var test = async_test()
      test.step(function() {
        var source = new EventSource("resources/message.py?message=data%3A%00%0A%0A")
        source.onmessage = function(e) {
          test.step(function() {
            assert_equals("\x00", e.data)
            source.close()
          }, this)
          test.done()
        }
        source.onerror = function() {
          test.step(function() { assert_unreached() })
          test.done()
        }
      });

[
  {
    name: "in the middle of data",
    stream: "data: a\0b\n\n",
    expected: [["a\0b", ""]],
  },
  {
    name: "after the space in data",
    stream: "data: \0\n\n",
    expected: [["\0", ""]],
  },
  {
    name: "at the start of a field name",
    stream: "data: a\n\0data: b\ndata: c\n\n",
    expected: [["a\nc", ""]],
  },
  {
    name: "in an id that is followed by data",
    stream: "id: 1\ndata: a\n\nid: 2\x003\ndata: b\n\n",
    expected: [["a", "1"], ["b", "1"]],
  },
  {
    name: "at the start of an id without a space",
    stream: "id: 1\ndata: a\n\nid:\x002\ndata: b\n\n",
    expected: [["a", "1"], ["b", "1"]],
  },
].forEach(({ name, stream, expected }) => {
  async_test(t => {
    const message = encodeURIComponent(`${stream}data: end\n\n`);
    const source = new EventSource(`resources/message.py?newline=none&message=${message}`);
    t.add_cleanup(() => source.close());
    const received = [];
    source.onmessage = t.step_func(e => {
      if (e.data != "end") {
        received.push([e.data, e.lastEventId]);
        return;
      }
      assert_equals(JSON.stringify(received), JSON.stringify(expected));
      t.done();
    });
    source.onerror = t.unreached_func("The stream should not be interrupted");
  }, `EventSource: null character ${name}`);
});

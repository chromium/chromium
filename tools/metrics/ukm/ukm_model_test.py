#!/usr/bin/env python3
# Copyright 2017 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import textwrap
import unittest

import setup_modules  # pylint: disable=unused-import


import chromium_src.tools.metrics.ukm.ukm_model as ukm_model


PRETTY_XML = """
<!-- Comment1 -->

<ukm-configuration>

<event name="Event1">
  <owner>owner@chromium.org</owner>
  <owner>anotherowner@chromium.org</owner>
  <summary>
    Event1 summary.
  </summary>
  <metric name="Metric1">
    <owner>owner2@chromium.org</owner>
    <summary>
      Metric1 summary.
    </summary>
    <aggregation>
      <history>
        <index fields="profile.country"/>
        <index fields="profile.form_factor"/>
        <statistics>
          <quantiles type="std-percentiles"/>
        </statistics>
      </history>
    </aggregation>
  </metric>
  <metric name="Metric2">
    <aggregation>
      <history>
        <statistics export="False">
          <enumeration/>
        </statistics>
      </history>
    </aggregation>
  </metric>
  <metric name="Metric3"/>
</event>

</ukm-configuration>
""".strip()

UNPRETTIFIED_XML = """
<!-- Comment1 -->
<ukm-configuration>
<event name="Event1">
<metric name="Metric3"/>
<metric name="Metric1">
  <owner>owner2@chromium.org</owner>
  <summary>
    Metric1 summary.
  </summary>
  <aggregation>
    <history>
      <index fields="profile.form_factor"/>
      <statistics>
        <quantiles type="std-percentiles"/>
      </statistics>
      <index fields="profile.country"/>

    </history>
  </aggregation>
</metric>
        <metric name="Metric2">
          <aggregation>
            <history>
              <statistics export="False"><enumeration/></statistics>
            </history>
          </aggregation>
        </metric>

  <summary>Event1 summary.</summary>
  <owner>owner@chromium.org</owner>
  <owner>anotherowner@chromium.org</owner>

</event>
</ukm-configuration>
""".strip()

CONFIG_EVENT_NAMES_SORTED = """
<ukm-configuration>

<event name="Event1"/>

<event name="Event2"/>

<event name="Event3"/>

</ukm-configuration>
""".strip()

CONFIG_EVENT_NAMES_UNSORTED = """
<ukm-configuration>

<event name="Event2"/>

<event name="Event3"/>

<event name="Event1"/>

</ukm-configuration>
""".strip()

OBSOLETE_EVENTS_PARSED = {
  'event': {
    'obsolete': 'Some message',
    'metric': {
      'summary': 'Some summary',
    },
    'metric': {
      'summary': 'Some summary',
    },
  },
  'event': {
    'obsolete': 'Some message',
    'metric': {
      'summary': 'Some summary',
    },
  },
}


class UkmXmlTest(unittest.TestCase):
  def __init__(self, *args, **kwargs):
    super().__init__(*args, **kwargs)
    self.maxDiff = None

  def test_prettify(self):
    result = ukm_model.prettify_xml_and_trim_obsolete(PRETTY_XML)
    self.assertMultiLineEqual(PRETTY_XML, result.strip())
    result = ukm_model.prettify_xml_and_trim_obsolete(UNPRETTIFIED_XML)
    self.assertMultiLineEqual(PRETTY_XML, result.strip())

  def test_has_bad_event_name(self):
    # Name containing illegal character.
    bad_xml = PRETTY_XML.replace('Event1', 'Event:1')
    with self.assertRaises(ValueError) as context:
      ukm_model.prettify_xml_and_trim_obsolete(bad_xml)
    self.assertIn('Event:1', str(context.exception))
    self.assertIn('does not match regex', str(context.exception))

    # Name starting with a digit.
    bad_event_name_xml = PRETTY_XML.replace('Event1', '1Event')
    with self.assertRaises(ValueError) as context:
      ukm_model.prettify_xml_and_trim_obsolete(bad_event_name_xml)
    self.assertIn('1Event', str(context.exception))
    self.assertIn('does not match regex', str(context.exception))

    # Name containing a trailing newline.
    bad_newline_xml = PRETTY_XML.replace('name="Event1"', 'name="Event1&#10;"')
    with self.assertRaises(ValueError) as context:
      ukm_model.prettify_xml_and_trim_obsolete(bad_newline_xml)
    self.assertIn('Event1\n', str(context.exception))
    self.assertIn('does not match regex', str(context.exception))

  def test_has_bad_metric_name(self):
    # Name containing illegal character.
    bad_xml = PRETTY_XML.replace('Metric1', 'Metric:1')
    with self.assertRaises(ValueError) as context:
      ukm_model.prettify_xml_and_trim_obsolete(bad_xml)
    self.assertIn('Metric:1', str(context.exception))
    self.assertIn('does not match regex', str(context.exception))

    # Name starting with a digit.
    bad_metric_name_xml = PRETTY_XML.replace('Metric3', '3rdPartyCookie')
    with self.assertRaises(ValueError) as context:
      ukm_model.prettify_xml_and_trim_obsolete(bad_metric_name_xml)
    self.assertIn('3rdPartyCookie', str(context.exception))
    self.assertIn('does not match regex', str(context.exception))

    # Name containing a trailing newline.
    bad_newline_xml = PRETTY_XML.replace(
      'name="Metric1"', 'name="Metric1&#10;"'
    )
    with self.assertRaises(ValueError) as context:
      ukm_model.prettify_xml_and_trim_obsolete(bad_newline_xml)
    self.assertIn('Metric1\n', str(context.exception))
    self.assertIn('does not match regex', str(context.exception))

  def test_metric_enum_validation(self):
    # Omitted enum and valid enum names are accepted.
    self.assertMultiLineEqual(
      PRETTY_XML, ukm_model.prettify_xml_and_trim_obsolete(PRETTY_XML).strip()
    )
    for valid_enum in ('Boolean', 'My.Enum_1'):
      xml_with_enum = PRETTY_XML.replace(
        '<metric name="Metric3"/>',
        f'<metric name="Metric3" enum="{valid_enum}"/>',
      )
      result = ukm_model.prettify_xml_and_trim_obsolete(xml_with_enum)
      self.assertMultiLineEqual(xml_with_enum, result.strip())

    # Illegal characters and trailing newlines in enum are rejected.
    for raw_enum, expected_value in (
      ('Bad:Enum', 'Bad:Enum'),
      ('Bad Enum', 'Bad Enum'),
      ('BadEnum&#10;', 'BadEnum\n'),
    ):
      bad_xml = PRETTY_XML.replace(
        '<metric name="Metric3"/>',
        f'<metric name="Metric3" enum="{raw_enum}"/>',
      )
      with self.assertRaises(ValueError) as context:
        ukm_model.prettify_xml_and_trim_obsolete(bad_xml)
      self.assertIn(expected_value, str(context.exception))
      self.assertIn('does not match regex', str(context.exception))

  def test_metric_semantic_type_validation(self):
    valid_xml = PRETTY_XML.replace(
      '<metric name="Metric3"/>',
      '<metric name="Metric3" semantic_type="ST_DEMOGRAPHIC_INFO"/>',
    )
    result = ukm_model.prettify_xml_and_trim_obsolete(valid_xml)
    self.assertMultiLineEqual(valid_xml, result.strip())

    for raw_st, expected_value in (
      ('ST_BAD]; injected', 'ST_BAD]; injected'),
      ('ST_BAD&#10;', 'ST_BAD\n'),
    ):
      bad_xml = PRETTY_XML.replace(
        '<metric name="Metric3"/>',
        f'<metric name="Metric3" semantic_type="{raw_st}"/>',
      )
      with self.assertRaises(ValueError) as context:
        ukm_model.prettify_xml_and_trim_obsolete(bad_xml)
      self.assertIn(expected_value, str(context.exception))
      self.assertIn('does not match regex', str(context.exception))

  def test_boolean_attributes_reject_trailing_newline(self):
    # Trailing newline in <statistics export> is rejected.
    bad_export_xml = PRETTY_XML.replace('export="False"', 'export="False&#10;"')
    with self.assertRaises(ValueError) as context:
      ukm_model.prettify_xml_and_trim_obsolete(bad_export_xml)
    self.assertIn('False\n', str(context.exception))
    self.assertIn('does not match regex', str(context.exception))

    # Trailing newline in <event singular> is rejected.
    bad_singular_xml = PRETTY_XML.replace(
      '<event name="Event1">', '<event name="Event1" singular="False&#10;">'
    )
    with self.assertRaises(ValueError) as context:
      ukm_model.prettify_xml_and_trim_obsolete(bad_singular_xml)
    self.assertIn('False\n', str(context.exception))
    self.assertIn('does not match regex', str(context.exception))

  def test_sort_by_event_name(self):
    result = ukm_model.prettify_xml_and_trim_obsolete(CONFIG_EVENT_NAMES_SORTED)
    self.assertMultiLineEqual(CONFIG_EVENT_NAMES_SORTED, result.strip())
    result = ukm_model.prettify_xml_and_trim_obsolete(
      CONFIG_EVENT_NAMES_UNSORTED
    )
    self.assertMultiLineEqual(CONFIG_EVENT_NAMES_SORTED, result.strip())

  def test_is_not_obsolete(self):
    for event in OBSOLETE_EVENTS_PARSED.values():
      self.assertFalse(ukm_model.is_not_obsolete(event))
      for metric in event.values():
        self.assertTrue(ukm_model.is_not_obsolete(metric))

  def test_trim_obsolete_event(self):
    xml_with_obsolete_event = PRETTY_XML.replace(
      '<event name="Event1">',
      '<event name="Event1"><obsolete>Some obsoletion message.</obsolete>',
    )
    result = ukm_model.prettify_xml_and_trim_obsolete(xml_with_obsolete_event)

    # The event marked obsolete is trimmed from the prettified XML.
    expected = textwrap.dedent("""\
    <!-- Comment1 -->

    <ukm-configuration/>""")

    self.assertMultiLineEqual(expected, result.strip())

  def test_trim_obsolete_metric(self):
    xml_with_obsolete_metrics = PRETTY_XML.replace(
      '<metric name="Metric1">',
      '<metric name="Metric1"><obsolete>Some obsoletion message.</obsolete>',
    )
    xml_with_obsolete_metrics = xml_with_obsolete_metrics.replace(
      '<metric name="Metric2">',
      '<metric name="Metric2"><obsolete>Some obsoletion message.</obsolete>',
    )
    result = ukm_model.prettify_xml_and_trim_obsolete(xml_with_obsolete_metrics)

    # The metrics marked obsolete are trimmed from the prettified XML.
    expected = textwrap.dedent("""\
    <!-- Comment1 -->

    <ukm-configuration>

    <event name="Event1">
      <owner>owner@chromium.org</owner>
      <owner>anotherowner@chromium.org</owner>
      <summary>
        Event1 summary.
      </summary>
      <metric name="Metric3"/>
    </event>

    </ukm-configuration>""")

    self.assertMultiLineEqual(expected, result.strip())


if __name__ == '__main__':
  unittest.main()

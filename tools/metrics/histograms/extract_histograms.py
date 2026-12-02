# Copyright 2013 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Extract histogram names from the description XML file.

For more information on the format of the XML file, which is self-documenting,
see histograms.xml; example path:
tools/metrics/histograms/metadata/uma/histograms.xml
"""

import bisect
import collections.abc
import datetime
import itertools
import logging
import re
from typing import Optional, TypedDict
import xml.dom.minidom
import xml.etree.ElementTree as ET

import setup_modules  # pylint: disable=unused-import


import chromium_src.tools.metrics.common.xml_utils as xml_utils


BASIC_EMAIL_REGEXP = r'^[\w\-\+\%\.]+\@[\w\-\+\%\.]+$'

EXPIRY_DATE_PATTERN = '%Y-%m-%d'
EXPIRY_MILESTONE_RE = re.compile(r'M[0-9]{2,3}\Z')
_TOKEN_PLACEHOLDER_RE = re.compile(r'\{\{|\}\}|\{([^{}]*)\}|[{}]')

# Anchored with \A...\Z rather than ^...$ so trailing newlines are rejected.
# Dots are excluded inside {...} placeholders and <token key> as
# defense-in-depth against Python str.format attribute traversal (such as
# {a.__doc__}) in downstream tools.
_TOKEN_KEY_CHARS = r'[A-Za-z0-9_\-]'
HISTOGRAM_NAME_RE = rf'\A(?:[A-Za-z0-9_.\-:~+]|\{{{_TOKEN_KEY_CHARS}+\}})+\Z'
VARIANT_NAME_RE = r'\A[A-Za-z0-9_.\-:~+ ]*\Z'
VARIANTS_NAME_RE = r'\A[A-Za-z0-9_.\-]+\Z'
TOKEN_KEY_RE = rf'\A{_TOKEN_KEY_CHARS}+\Z'
TOKEN_VARIANTS_RE = r'\A[A-Za-z0-9_.\-]*\Z'
ENUM_NAME_RE = r'\A[A-Za-z0-9_.]+\Z'
HISTOGRAM_ENUM_RE = r'\A[A-Za-z0-9_.]*\Z'

_ATTRIBUTE_NAME_RULES: tuple[tuple[str, str, re.Pattern[str], bool], ...] = (
  ('histogram', 'name', re.compile(HISTOGRAM_NAME_RE), True),
  ('variant', 'name', re.compile(VARIANT_NAME_RE), True),
  ('variants', 'name', re.compile(VARIANTS_NAME_RE), True),
  ('token', 'key', re.compile(TOKEN_KEY_RE), True),
  ('token', 'variants', re.compile(TOKEN_VARIANTS_RE), False),
  ('enum', 'name', re.compile(ENUM_NAME_RE), True),
  ('histogram', 'enum', re.compile(HISTOGRAM_ENUM_RE), False),
)

IMPROVEMENT_DIRECTION_HIGHER_IS_BETTER = 'HIGHER_IS_BETTER'
IMPROVEMENT_DIRECTION_LOWER_IS_BETTER = 'LOWER_IS_BETTER'
IMPROVEMENT_DIRECTION_NEITHER_IS_BETTER = 'NEITHER_IS_BETTER'

IMPROVEMENT_DIRECTION_VALID_VALUES = (
  IMPROVEMENT_DIRECTION_HIGHER_IS_BETTER,
  IMPROVEMENT_DIRECTION_LOWER_IS_BETTER,
  IMPROVEMENT_DIRECTION_NEITHER_IS_BETTER,
)


class Error(Exception):
  pass


class ExtractionErrors(list[str]):
  """A list of error strings, with new entries also logged."""

  def AppendAndLog(self, error: str) -> None:
    """Appends an error to the list after logging it."""
    logging.error(error)
    self.append(error)


# Public dictionaries representing data structures derived from histogram.xml
# files, also referenced in google3.


class VariantDict(TypedDict, total=False):
  """A dict representing a variant."""

  name: str
  summary: str
  obsolete: str
  owners: list[str]


class TokenDict(TypedDict):
  """A dict representing a token."""

  key: str
  variants: list[VariantDict]


class BucketDict(TypedDict):
  """A dict representing a bucket in an enum."""

  key: int
  label: str
  summary: str


class EnumDict(TypedDict, total=False):
  """A dict representing an enum."""

  name: str
  type: Optional[str]
  buckets: list[BucketDict]
  summary: str


# TODO: crbug.com/443050753 - Rename CapCase names to using snake_case.
class HistogramDict(TypedDict, total=False):
  """A dict representing a histogram."""

  histogramName: str
  description: str
  owners: list[str]
  enumDetails: EnumDict
  units: str
  components: list[str]
  obsoletionMessage: str
  expires_after: str
  improvement: str
  enum_attr: str


def _XmlToET(tree: xml.dom.minidom.Node | ET.Element) -> ET.Element:
  """Converts a minidom Node to an ElementTree Element if needed."""
  if isinstance(tree, ET.Element):
    return tree
  return ET.fromstring(tree.toxml())


def ValidateAttributeNames(tree: ET.Element) -> list[str]:
  """Validates histogram, variant, variants, token, and enum attribute names."""
  if tree.tag != 'histogram-configuration':
    return []
  errors: list[str] = []
  for tag, attr, pattern, required in _ATTRIBUTE_NAME_RULES:
    for elem in tree.iter(tag):
      value = elem.get(attr)
      if value is None:
        if required:
          errors.append(f'<{tag}> is missing required attribute {attr!r}.')
        continue
      if not pattern.match(value):
        errors.append(
          f'<{tag} {attr}={value!r}> does not match regex {pattern.pattern!r}.'
        )
  return errors


def ExtractEnumsFromXmlTree(
  tree: ET.Element,
) -> tuple[dict[str, EnumDict], ExtractionErrors]:
  """Extracts all <enum> nodes in the tree into a dictionary.

  Args:
    tree: The XML Element tree.

  Returns:
    A tuple with:
      * A mapping of name -> enum metadata proto.
      * Any errors accumulated during extraction.

    An enum metadata dictionary looks like this:
    {
      'name': string
      'values': {
        (int cast to string) : {
          'summary': string,
          'label': string
        }
        ...
      }
      ...
    },
  """
  enums: dict[str, EnumDict] = {}
  errors = ExtractionErrors()
  tree = _XmlToET(tree)

  for enum in xml_utils.IterElementsWithTag(tree, 'enum'):
    name = enum.get('name')
    if name is None:
      errors.AppendAndLog('Missing name attribute for enum tag.')
      continue
    if name in enums:
      errors.AppendAndLog(f'Duplicate enum {name}')
      continue

    enum_dict: EnumDict = {}
    enum_dict['name'] = name
    enum_dict['type'] = enum.get('type') or None
    enum_dict['buckets'] = []
    labels = set()
    processed_keys = set()

    nodes = list(xml_utils.IterElementsWithTag(enum, 'int'))

    obsolete_nodes = list(xml_utils.IterElementsWithTag(enum, 'obsolete', 1))
    if not nodes and not obsolete_nodes:
      errors.AppendAndLog(
        f'Non-obsolete enum {name} should have at least one <int>'
      )
      continue

    for int_tag in nodes:
      val_str = int_tag.get('value')
      if val_str is None:
        errors.AppendAndLog(f'Missing value attribute in enum {name}.')
        continue
      try:
        int_value = int(val_str)
      except ValueError:
        errors.AppendAndLog(f'Invalid enum value {val_str} for enum {name}')
        continue
      if int_value in processed_keys:
        errors.AppendAndLog(f'Duplicate enum value {int_value} for enum {name}')
        continue
      processed_keys.add(int_value)

      label = int_tag.get('label')
      if label is None:
        errors.AppendAndLog(
          f'Missing label attribute for value {int_value} in enum {name}.'
        )
        continue
      if label in labels:
        errors.AppendAndLog(f'Duplicate enum label {label} for enum {name}')
        continue
      labels.add(label)

      bucket: BucketDict = {
        'key': int_value,
        'label': label,
        'summary': xml_utils.GetTextFromChildNodes(int_tag),
      }
      enum_dict['buckets'].append(bucket)

    # Sort buckets by key
    enum_dict['buckets'].sort(key=lambda b: b['key'])
    enum_int_values = [b['key'] for b in enum_dict['buckets']]

    # Check that the int values are in numerical order in the XML.
    last_int_value = None
    for int_tag in nodes:
      # We've already validated that the value is an int.
      val_str = int_tag.get('value')
      assert val_str is not None
      int_value = int(val_str)
      if last_int_value is not None and int_value < last_int_value:
        errors.AppendAndLog(
          f'Enum {name} int values {last_int_value} and '
          f'{int_value} are not in numerical order'
        )
        left_item_index = bisect.bisect_left(enum_int_values, int_value)
        if left_item_index == 0:
          logging.warning('Insert value %d at the beginning', int_value)
        else:
          left_int_value = enum_int_values[left_item_index - 1]
          left_label = enum_dict['buckets'][left_item_index - 1]['label']
          logging.warning(
            'Insert value %d after %d ("%s")',
            int_value,
            left_int_value,
            left_label,
          )
      else:
        last_int_value = int_value

    for summary in xml_utils.IterElementsWithTag(enum, 'summary'):
      enum_dict['summary'] = xml_utils.GetTextFromChildNodes(summary)
      break

    enums[name] = enum_dict

  return enums, errors


def _ExtractOwners(node: ET.Element) -> tuple[list[str], bool]:
  """Extracts owners information from the given node, if exists.

  Args:
    node: An Element.

  Returns:
    A tuple of owner-related info, e.g. (['alice@chromium.org'], True)

    The first element is a list of owners' email addresses.
    The second element is a boolean indicating whether there is an owner node.
  """
  email_pattern = re.compile(BASIC_EMAIL_REGEXP)
  owners = []
  has_owner = False

  owner_nodes = list(xml_utils.IterElementsWithTag(node, 'owner', 1))
  for owner_node in owner_nodes:
    owner_text = xml_utils.GetTextFromChildNodes(owner_node)
    if email_pattern.match(owner_text):
      has_owner = True
      owners.append(owner_text)

  return owners, has_owner


def _ExtractImprovementDirection(
  histogram_node: ET.Element,
) -> tuple[Optional[str], ExtractionErrors]:
  """Extracts improvement direction from the given histogram element, if any.

  Args:
    histogram_node: An Element corresponding to a histogram.

  Returns:
    A tuple, where the first element is the improvement direction, if any;
    the second element is an error message if the given direction is invalid.
  """
  errors = ExtractionErrors()
  improvement_nodes = histogram_node.findall('improvement')
  if not improvement_nodes:
    return None, errors
  if len(improvement_nodes) > 1:
    histogram_name = histogram_node.get('name')
    errors.AppendAndLog(
      f'Histogram "{histogram_name}" has multiple <improvement> tags.'
    )
    return None, errors

  improvement_node = improvement_nodes[0]
  direction = improvement_node.get('direction')
  if direction not in IMPROVEMENT_DIRECTION_VALID_VALUES:
    histogram_name = histogram_node.get('name')
    errors.AppendAndLog(
      f'Histogram "{histogram_name}" has an invalid direction '
      f'"{direction}" in its <improvement> tag.'
    )
    return None, errors

  return direction, errors


def _ExtractComponents(histogram: ET.Element) -> list[str]:
  """Extracts component information from the given histogram element.

  Components are present when a histogram has a component tag, e.g.
  <component>UI&gt;Browser</component>. Components may also be present when an
  OWNERS file is given as a histogram owner, e.g. <owner>src/dir/OWNERS</owner>;
  in this case the component is extracted from adjacent DIR_METADATA files.
  See _ExtractComponentViaDirmd() in the following file for details:
  chromium/src/tools/metrics/histograms/expand_owners.py.

  Args:
    histogram: An Element corresponding to a histogram.

  Returns:
    A list of the components associated with the histogram, e.g.
    ['UI>Browser>Spellcheck'].
  """
  component_nodes = histogram.findall('component')
  return [
    xml_utils.GetTextFromChildNodes(component_node)
    for component_node in component_nodes
  ]


def _ValidateDateString(date_str: str) -> bool:
  """Checks if |date_str| matches 'YYYY-MM-DD'.

  Args:
    date_str: string

  Returns:
    True iff |date_str| matches 'YYYY-MM-DD' format.
  """
  try:
    _ = datetime.datetime.strptime(date_str, EXPIRY_DATE_PATTERN).date()
  except ValueError:
    return False
  return True


def _ValidateMilestoneString(milestone_str: str) -> bool:
  """Checks if |milestone_str| matches 'M*'."""
  return EXPIRY_MILESTONE_RE.match(milestone_str) is not None


def ExtractTokens(
  histogram: xml.dom.minidom.Element | ET.Element,
  variants_dict: dict[str, list[VariantDict]],
) -> tuple[list[TokenDict], ExtractionErrors]:
  """Extracts tokens and variants from the given histogram element.

  Args:
    histogram: An Element corresponding to a histogram.
    variants_dict: A dictionary of variants extracted from the tree.

  Returns:
    A tuple where the first element is a list of extracted Tokens, and the
    second indicates if any errors were detected while extracting them.
  """
  tokens_seen = set()
  tokens: list[TokenDict] = []
  errors = ExtractionErrors()
  histogram = _XmlToET(histogram)
  assert isinstance(histogram, ET.Element)
  histogram_name = histogram.get('name')
  if histogram_name is None:
    errors.AppendAndLog('Missing name attribute for histogram.')
    return [], errors

  for token_node in xml_utils.IterElementsWithTag(histogram, 'token', 1):
    token_key = token_node.get('key')
    if token_key is None:
      errors.AppendAndLog(
        f'Histogram {histogram_name} has a token missing key attribute.'
      )
      continue
    if token_key in tokens_seen:
      errors.AppendAndLog(
        f'Histogram {histogram_name} contains duplicate token key '
        f'{token_key}, please ensure token keys are unique.'
      )
      continue
    tokens_seen.add(token_key)

    token_key_format = '{' + token_key + '}'
    if token_key_format not in histogram_name:
      errors.AppendAndLog(
        f'Histogram {histogram_name} includes a token tag but the token key '
        'is not present in histogram name. Please insert the token key into '
        'the histogram name in order for the token to be added.'
      )
      continue

    token: TokenDict = {'key': token_key, 'variants': []}

    # If 'variants' attribute is set for the <token>, get the list of Variant
    # objects from from the |variants_dict|. Else, extract the <variant>
    # children nodes of the |token_node| as a list of Variant objects.
    if 'variants' in token_node.attrib:
      variants_name = token_node.get('variants')
      if variants_name is None:
        errors.AppendAndLog(
          f'Missing variants attribute in token key {token_key} '
          f'of histogram {histogram_name}.'
        )
        continue
      variant_list = variants_dict.get(variants_name)
      if variant_list:
        token['variants'] = variant_list[:]
      else:
        errors.AppendAndLog(
          f'The variants attribute {variants_name} of token key {token_key} '
          f'of histogram {histogram_name} does not have a corresponding '
          '<variants> tag.'
        )
        token['variants'] = []
    # Inline and out-of-line variants can be combined.
    token['variants'].extend(_ExtractVariantNodes(token_node))

    tokens.append(token)

  # A histogram name may also reference external tokens implicitly, when the
  # name includes patterns (e.g. Foo.{Bar}) without a corresponding token tag.
  # These are treated as implicit reference to variants with the same name.
  tokens_in_name = re.findall(r'\{(.+?)\}', histogram_name)
  for token_key in tokens_in_name:
    # If the key has been seen already, it means we've already added the
    # variants for the token to |tokens|, for example if it had an explicit
    # <token> tag.
    if token_key in tokens_seen:
      continue
    tokens_seen.add(token_key)
    variant_list = variants_dict.get(token_key)
    if not variant_list:
      errors.AppendAndLog(
        f'Could not find variant "{token_key}" specified by histogram'
        f' "{histogram_name}".'
      )
      variant_list = []
    implicit_token: TokenDict = {'key': token_key, 'variants': variant_list}
    tokens.append(implicit_token)

  return tokens, errors


def _ExtractVariantNodes(node: ET.Element) -> list[VariantDict]:
  """Extracts the variants of a given node into a list of variant dictionaries.

  Args:
    node: An element corresponding to <token> node

  Returns:
    A list of Variants.
  """
  variant_list: list[VariantDict] = []
  for variant_node in xml_utils.IterElementsWithTag(node, 'variant', 1):
    name = variant_node.get('name')
    if name is None:
      continue
    summary_attr = variant_node.get('summary')
    summary = summary_attr if summary_attr is not None else name
    variant: VariantDict = {'name': name, 'summary': summary}

    obsolete_text = _GetObsoleteReason(variant_node)
    if obsolete_text:
      variant['obsolete'] = obsolete_text

    owners, has_owner = _ExtractOwners(variant_node)
    if has_owner:
      variant['owners'] = owners

    variant_list.append(variant)

  return variant_list


def ExtractHistogramsFromXmlTree(
  tree: ET.Element, enums: dict[str, EnumDict]
) -> tuple[
  dict[str, HistogramDict], dict[str, list[TokenDict]], ExtractionErrors
]:
  """Extracts histogram definitions from an XML tree.

  Parses all <histogram> nodes in the XML `tree` to extract definitions before
  suffix or token expansion. It also validates core requirements like owners,
  expiry, and units/enum.

  Args:
    tree: The <histograms> XML element.
    enums: A dict of parsed enum definitions, used to link to histograms.

  Returns:
    A tuple (histograms, tokens_dict, errors):
      - histograms: A dict mapping histogram names to their definitions.
      - tokens_dict: A dict mapping tokenized histogram names to their tokens
        for later expansion.
      - errors: A list of any validation errors.
  """
  histograms: dict[str, HistogramDict] = {}
  tokens_dict: dict[str, list[TokenDict]] = {}
  tree = _XmlToET(tree)
  variants_dict, errors = ExtractVariantsFromXmlTree(tree)

  for histogram in xml_utils.IterElementsWithTag(tree, 'histogram'):
    name = histogram.get('name')
    if name is None:
      errors.AppendAndLog('Missing name attribute for histogram.')
      continue
    if name in histograms:
      errors.AppendAndLog(f'Duplicate histogram definition {name}')
      continue
    histogram_entry: HistogramDict = {}
    histograms[name] = histogram_entry
    histogram_entry['histogramName'] = name

    # Handle expiry attribute.
    if 'expires_after' in histogram.attrib:
      expiry_str = histogram.get('expires_after')
      if expiry_str is None:
        errors.AppendAndLog(f'Histogram {name} is missing expires_after value.')
        continue
      if (
        expiry_str == 'never'
        or _ValidateMilestoneString(expiry_str)
        or _ValidateDateString(expiry_str)
      ):
        histogram_entry['expires_after'] = expiry_str
      else:
        errors.AppendAndLog(
          f'Expiry of histogram {name} does not match expected date format '
          f'("{EXPIRY_DATE_PATTERN}"), milestone format (M*), or "never": '
          f'found {expiry_str}'
        )
    else:
      errors.AppendAndLog(f'Your histogram {name} must have an expiry date.')

    # Handle <owner> tags.
    owners, has_owner = _ExtractOwners(histogram)
    if owners:
      histogram_entry['owners'] = owners

    # Handle <improvement> tags.
    improvement_direction, improvement_errors = _ExtractImprovementDirection(
      histogram
    )
    errors.extend(improvement_errors)
    if improvement_direction:
      histogram_entry['improvement'] = improvement_direction

    # Find <component> tag.
    components = _ExtractComponents(histogram)
    if components:
      histogram_entry['components'] = components

    # Find <summary> tag.
    summary_nodes = list(xml_utils.IterElementsWithTag(histogram, 'summary'))
    if summary_nodes:
      summary_text = xml_utils.GetTextFromChildNodes(summary_nodes[0])
    else:
      summary_text = 'TBD'
    histogram_entry['description'] = summary_text

    # Find <obsolete> tag.
    obsolete_nodes = list(
      xml_utils.IterElementsWithTag(histogram, 'obsolete', 1)
    )
    if obsolete_nodes:
      reason = xml_utils.GetTextFromChildNodes(obsolete_nodes[0])
      histogram_entry['obsoletionMessage'] = reason

    # Non-obsolete histograms should provide a non-empty <summary>.
    has_summary = (
      histogram_entry.get('description')
      and histogram_entry.get('description') != 'TBD'
    )
    if not obsolete_nodes and not has_summary:
      errors.AppendAndLog(
        f'histogram {name} should provide a non-empty <summary>'
      )

    # Non-obsolete histograms should specify <owner>s.
    if not obsolete_nodes and not has_owner:
      errors.AppendAndLog(f'histogram {name} should specify <owner>s')

    # Histograms should have either units or enum.
    if 'units' not in histogram.attrib and 'enum' not in histogram.attrib:
      errors.AppendAndLog(f'histogram {name} should have either units or enum')

    # Histograms should not have both units and enum.
    if 'units' in histogram.attrib and 'enum' in histogram.attrib:
      errors.AppendAndLog(
        f'histogram {name} should not have both units and enum'
      )

    # Handle units.
    if 'units' in histogram.attrib:
      units_val = histogram.get('units')
      if units_val is None:
        errors.AppendAndLog(f'Histogram {name} is missing units value.')
        continue
      histogram_entry['units'] = units_val

    # Handle enum types.
    if 'enum' in histogram.attrib:
      enum_name = histogram.get('enum')
      if enum_name is None:
        errors.AppendAndLog(f'Histogram {name} is missing enum name.')
        continue
      histogram_entry['enum_attr'] = enum_name
      if enum_name in enums:
        histogram_entry['enumDetails'] = enums[enum_name]
      elif enums:
        errors.AppendAndLog(f'Unknown enum {enum_name} in histogram {name}.')

    # Find <token> tag.
    tokens, token_errors = ExtractTokens(histogram, variants_dict)
    if tokens:
      tokens_dict[name] = tokens
    errors.extend(token_errors)

  return histograms, tokens_dict, errors


def ExtractVariantsFromXmlTree(
  tree: xml.dom.minidom.Node | ET.Element,
) -> tuple[dict[str, list[VariantDict]], ExtractionErrors]:
  """Extracts all <variants> nodes in the tree into a dictionary.

  Args:
    tree: An Element containing histograms and variants nodes.

  Returns:
    A tuple where the first element is a dictionary of extracted Variants, where
    the key is the variants name and the value is a list of Variant objects. The
    second element indicates if any errors were detected while extracting them.
  """
  variants_dict = {}
  errors = ExtractionErrors()
  tree = _XmlToET(tree)
  assert isinstance(tree, ET.Element)
  for variants_node in xml_utils.IterElementsWithTag(tree, 'variants'):
    variants_name = variants_node.get('name')
    if variants_name is None:
      errors.AppendAndLog('Missing name attribute for variants tag.')
      continue
    if variants_name in variants_dict:
      errors.AppendAndLog(f'Duplicate variants definition {variants_name}')
      continue

    variants_dict[variants_name] = _ExtractVariantNodes(variants_node)

  return variants_dict, errors


def _GetObsoleteReason(node: ET.Element) -> Optional[str]:
  """If the node's histogram is obsolete, returns a string explanation.

  Otherwise, returns None.

  Args:
    node: An Element associated with a histogram.

  Returns:
    A string explaining why the histogram is obsolete, or None if it is not.
  """
  for child in node:
    if child.tag == 'obsolete':
      # There can be at most 1 obsolete element per node.
      return xml_utils.GetTextFromChildNodes(child)
  return None


class TokenAssignment:
  """Assignment of a Variant for each Token of histogram pattern.

  Attributes:
    pairings: A token_name to Variant map.
  """

  def __init__(self, pairings):
    self.pairings = pairings


def GetTokenAssignments(tokens: list[TokenDict]) -> list[TokenAssignment]:
  """Gets all possible TokenAssignments for the listed tokens.

  Args:
    tokens: The list of Tokens to create assignments for.

  Returns:
    A list of TokenAssignments.
  """
  token_keys = [token['key'] for token in tokens]
  token_variants = [token['variants'] for token in tokens]

  return [
    TokenAssignment(pairings=dict(zip(token_keys, selected_variants)))
    for selected_variants in itertools.product(*token_variants)
  ]


def ExpandTokenPlaceholders(
  text: str, pairings: collections.abc.Mapping[str, str]
) -> str:
  """Expands `{key}` placeholders literally without Python's str.format().

  Preserves `{{` and `}}` as literal `{` and `}` without evaluating format
  specs, conversions, indexing, or attribute traversal.

  Args:
    text: Input string containing `{key}` placeholders or escaped braces.
    pairings: Mapping from placeholder key names to replacement strings.

  Returns:
    String with all placeholders replaced and escaped braces unescaped.

  Raises:
    KeyError: If a `{key}` placeholder is not present in `pairings`.
    ValueError: If `text` contains an unmatched `{` or `}`.
  """

  def _Replace(match: re.Match[str]) -> str:
    token = match.group(0)
    if token == '{{':
      return '{'
    if token == '}}':
      return '}'
    key = match.group(1)
    if key is None:
      raise ValueError(f'Single {token!r} encountered in format string')
    if key not in pairings:
      raise KeyError(key)
    return pairings[key]

  return _TOKEN_PLACEHOLDER_RE.sub(_Replace, text)


def _AddHistogramOrExpandedVariants(
  histogram_name: str,
  histogram_node: HistogramDict,
  tokens: list[TokenDict],
  new_histograms_dict: dict[str, HistogramDict],
) -> ExtractionErrors:
  """Adds histogram or all variant expanded histograms to |new_histograms_dict|.

    If the histogram does not reference any variants, it's added directly to the
    new histograms dict. Else, the tokens are expanded to produce all the
    variants of that histogram and these are added to the new histogram dict.

  Args:
    histogram_name: The name of the histogram.
    histogram_node: The histogram node to add.
    tokens: The list of tokens to expand.
    new_histograms_dict: The dictionary of histograms to add to.

  Returns:
    List of errors, if any.
  """
  errors = ExtractionErrors()

  if not tokens:
    # If the histogram references no variants, simply copy it over.
    new_histograms_dict[histogram_name] = histogram_node
    return errors

  # |token_assignments| contains all the cross-product combinations of token
  # variants, representing all the possible histogram names that could be
  # generated.
  token_assignments = GetTokenAssignments(tokens)
  summary_text = histogram_node['description']

  # Each |token_assignment| contains one of the cross-product combinations and
  # corresponds to one new generated histogram.
  for token_assignment in token_assignments:
    new_histogram_node = histogram_node.copy()
    new_obsolete_reason = ''
    new_owners = []
    # Dictionaries of pairings used for string formatting of histogram name and
    # summary.
    token_name_pairings = {}
    token_summary_pairings = {}

    for token_key, variant in token_assignment.pairings.items():
      token_name_pairings[token_key] = variant['name']
      token_summary_pairings[token_key] = variant['summary']

      # If a variant has owner(s), append to |new_owners|, overwriting the
      # owners of the original histogram.
      if 'owners' in variant:
        new_owners += variant['owners']

      # If a variant has an obsolete reason, the new reason overwrites the
      # obsolete reason of the original histogram.
      if 'obsolete' in variant:
        new_obsolete_reason = variant['obsolete']

    # Replace token in histogram name with variant name.
    try:
      new_histogram_name = ExpandTokenPlaceholders(
        histogram_name, token_name_pairings
      )
    except (KeyError, ValueError) as e:
      errors.AppendAndLog(
        f'Could not format histogram name {histogram_name}: {e}. Please check '
        'that all token placeholders are valid and balanced.'
      )
      return errors
    if new_histogram_name in new_histograms_dict:
      errors.AppendAndLog(
        f'Duplicate histogram name {new_histogram_name} generated. '
        'Please remove identical variants in different tokens in '
        f'{histogram_name}.'
      )
      continue

    # Replace token in summary with variant summary.
    try:
      new_summary_text = ExpandTokenPlaceholders(
        summary_text, token_summary_pairings
      )
      new_histogram_node['description'] = new_summary_text
    except (KeyError, ValueError) as e:
      errors.AppendAndLog(
        'Could not format summary text when expanding histogram '
        f'{histogram_name}: {e}. Please check that all token placeholders are '
        'valid and balanced (escape literal braces as {{ or }}).'
      )
      return errors

    if new_owners:
      new_histogram_node['owners'] = new_owners

    if new_obsolete_reason:
      new_histogram_node['obsoletionMessage'] = new_obsolete_reason

    new_histograms_dict[new_histogram_name] = new_histogram_node

  return errors


def _UpdateHistogramsWithTokens(
  histograms_dict: dict[str, HistogramDict],
  tokens_dict: dict[str, list[TokenDict]],
) -> tuple[dict[str, HistogramDict], ExtractionErrors]:
  """Processes histograms and combines with variants of tokens.

  Args:
    histograms_dict: A dictionary of all the histograms extracted from the tree.
    tokens_dict: A dictionary mapping a histogram name to its tokens.

  Returns:
    A tuple where the first element is the new histograms dictionary,
    containing the original histograms without tokens and histograms whose
    tokens are replaced by newly variant combinations. The second element is a
    list of errors detected while extracting them.
  """
  errors = ExtractionErrors()
  # Create new dict instead of modify in place because newly generated
  # histograms will be added when iterating through |histograms_dict|.
  new_histograms_dict: dict[str, HistogramDict] = {}
  for histogram_name, histogram_node in histograms_dict.items():
    if tokens := tokens_dict.get(histogram_name, []):
      errors.extend(
        _AddHistogramOrExpandedVariants(
          histogram_name, histogram_node, tokens, new_histograms_dict
        )
      )
    # For histograms without tokens, copy to new histograms dict.
    else:
      new_histograms_dict[histogram_name] = histogram_node

  return new_histograms_dict, errors


def ExtractHistogramsFromDom(
  tree: xml.dom.minidom.Document,
) -> tuple[dict[str, HistogramDict], ExtractionErrors]:
  """Computes the histogram names and descriptions from the DOM representation.

  This is a deprecated wrapper API for legacy minidom callers. Use
  ExtractHistogramsFromXmlET instead.
  """
  xml_string = tree.toxml()
  root = ET.fromstring(xml_string)
  return ExtractHistogramsFromXmlET(root)


def ExtractHistogramsFromXmlET(
  tree: xml.dom.minidom.Node | ET.Element,
) -> tuple[dict[str, HistogramDict], ExtractionErrors]:
  """Computes the histogram names and descriptions from the XML representation.

  Args:
    tree: An ElementTree Element containing histograms, enums and suffixes.

  Returns:
    A tuple of (histograms, errors) where histograms is a dictionary mapping
    histogram names to dictionaries containing histogram descriptions and
    errors is a list of errors encountered in processing, if any.
  """
  tree = _XmlToET(tree)
  xml_utils.NormalizeAllAttributeValues(tree)

  enums_tree = xml_utils.GetTagSubTree(tree, 'enums', 2)
  histograms_tree = xml_utils.GetTagSubTree(tree, 'histograms', 2)
  enums, enum_errors = ExtractEnumsFromXmlTree(enums_tree)
  histograms, tokens_dict, histogram_errors = ExtractHistogramsFromXmlTree(
    histograms_tree, enums
  )
  histograms, update_token_errors = _UpdateHistogramsWithTokens(
    histograms, tokens_dict
  )
  errors = ExtractionErrors(
    [
      *enum_errors,
      *histogram_errors,
      *update_token_errors,
    ]
  )

  return histograms, errors


def ExtractHistograms(filename: str) -> dict[str, HistogramDict]:
  """Loads histogram definitions from a disk file.

  Args:
    filename: a file path to load data from.

  Returns:
    a dictionary of histogram descriptions.

  Raises:
    Error: if the file is not well-formatted.
  """
  tree = ET.parse(filename).getroot()
  histograms, errors = ExtractHistogramsFromXmlET(tree)
  if errors:
    error_details = '\n * ' + '\n * '.join(errors)
    raise ValueError(f'Failed to parse {filename}:{error_details}')
  return histograms


def ExtractNames(histograms: dict[str, HistogramDict]) -> list[str]:
  """Returns all the names of extracted histograms."""
  return sorted(histograms.keys())

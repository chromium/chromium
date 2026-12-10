#!/usr/bin/env vpython3
# Copyright 2020 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""
Tests for the Traffic Annotation Auditor.
"""

import argparse
import itertools
import os
import platform
import sys
import tempfile
import unittest
from unittest import mock

from typing import cast, Tuple, List

from auditor import *
from error import *
import util
from util import *

# Path to the test_data/ dir.
TEST_DATA_DIR = SCRIPT_DIR.parent / "test_data"


class AuditorTest(unittest.TestCase):
  def setUp(self):
    build_path = TEST_DATA_DIR / "out" / "Debug"

    unittest.TestCase.setUp(self)

    path_filters = [
      (TEST_DATA_DIR / "test_sample_annotations.cc")
      .relative_to(SRC_DIR)
      .as_posix(),
      (
        TEST_DATA_DIR
        / "missing_new_field_sample_data/test_new_field_safelisted.cc"
      )
      .relative_to(SRC_DIR)
      .as_posix(),
      (
        TEST_DATA_DIR
        / "missing_new_field_sample_data/sample_new_field_not_safelisted.cc"
      )
      .relative_to(SRC_DIR)
      .as_posix(),
    ]
    self.auditor_ui = AuditorUI(
      build_path,
      path_filters,
      no_filtering=False,
      test_only=True,
      skip_stale_build_check=True,
    )
    self.auditor = self.auditor_ui.auditor
    self.auditor.file_filter.git_file_for_testing = (
      TEST_DATA_DIR / "git_list.txt"
    )

    all_annotations = self.auditor.run_extractor(
      self.auditor_ui.build_path, self.auditor_ui.path_filters, skip_compdb=True
    )

    self.sample_annotations = {}
    for annotation in all_annotations:
      self.sample_annotations[annotation.unique_id] = annotation

    # Expose the traffic_annotation_pb2.py import from auditor.py.
    global traffic_annotation
    traffic_annotation = self.auditor_ui.traffic_annotation

  def deserialize(
    self, file_name: str
  ) -> Tuple[Annotation, List[AuditorError]]:
    file_path = TEST_DATA_DIR / "extractor_outputs" / file_name
    lines = file_path.read_text(encoding="utf-8").splitlines()

    annotation = Annotation()
    language = extractor.LANGUAGE_MAPPING[Path(lines[0]).suffix]
    type_name = extractor.AnnotationType(lines[2])
    extracted_annotation = extractor.Annotation(
      language=language,
      file_path=Path(lines[0]),
      line_number=int(lines[1]),
      type_name=type_name,
      unique_id=lines[3],
      extra_id=lines[4],
      text="\n".join(lines[5:]),
    )
    errors = annotation.deserialize(extracted_annotation)
    return annotation, errors

  def create_annotation_sample(
    self, type=Annotation.Type.COMPLETE, unique_id=0, second_id=0
  ) -> Annotation:
    if not unique_id:
      instance, errors = self.deserialize("good_complete_annotation.txt")
      assert not errors
      return instance
    instance = Annotation()
    instance.type = type
    instance.unique_id = UniqueId("S{}".format(unique_id))
    if second_id:
      instance.second_id = UniqueId("S{}".format(second_id))
    else:
      instance.second_id = UniqueId("")
    return instance

  def run_id_checker(self, annotation: Annotation) -> List[AuditorError]:
    id_checker = IdChecker(RESERVED_IDS)
    return id_checker.check_ids([annotation])

  def test_iterative_hash(self):
    """Tests that the hash computation is identical to the C++ version."""
    # Reference values obtained from recursive_hash() in C++.
    self.assertEqual(3556498, iterative_hash("test"))
    self.assertEqual(10236504, iterative_hash("unique_id"))
    self.assertEqual(70581310, iterative_hash("123_id"))
    self.assertEqual(69491511, iterative_hash("ID123"))
    self.assertEqual(
      98652091,
      iterative_hash(
        "a_unique_looooooooooooooooooooooooooooooooooooooooooooooooooooooong_id"
      ),
    )
    self.assertEqual(124751853, iterative_hash("bébé"))

  def test_get_files_from_git(self):
    """Tests that FileFilter.get_files_from_git() returns correct files given
    a mock git_list.txt file."""
    filter = FileFilter()
    filter.git_file_for_testing = TEST_DATA_DIR / "git_list.txt"
    filter.get_files_from_git()

    all_files = [
      "tools/traffic_annotation/scripts/test_data/git_list.txt",
      "tools/traffic_annotation/scripts/test_data/irrelevant_file_name.txt",
      "tools/traffic_annotation/scripts/test_data/objective_cpp.mm",
      "tools/traffic_annotation/scripts/test_data/test_sample_annotations.cc",
      "tools/traffic_annotation/scripts/test_data/"
      "missing_new_field_sample_data/test_new_field_safelisted.cc",
      "tools/traffic_annotation/scripts/test_data/"
      "missing_new_field_sample_data/sample_new_field_not_safelisted.cc",
    ]
    self.assertCountEqual([Path(f) for f in all_files], filter.git_files)

  def test_get_filtered_files(self):
    """Tests that FileFilter.get_filtered_files() gives the correct list of
    files, given a mock git_list.txt file."""
    filter = FileFilter()
    filter.git_file_for_testing = TEST_DATA_DIR / "git_list.txt"
    filter.get_files_from_git()

    relevant_files = [
      Path("tools/traffic_annotation/scripts/test_data/objective_cpp.mm"),
      Path(
        "tools/traffic_annotation/scripts/test_data/test_sample_annotations.cc"
      ),
      Path(
        "tools/traffic_annotation/scripts/test_data/"
        "missing_new_field_sample_data/test_new_field_safelisted.cc"
      ),
      Path(
        "tools/traffic_annotation/scripts/test_data/"
        "missing_new_field_sample_data/sample_new_field_not_safelisted.cc"
      ),
    ]

    # Check if all relevant files are returned with no ignore list and prefix.
    ignore_list = {}
    self.assertCountEqual(
      relevant_files, filter.get_filtered_files([".cc", ".mm"], ignore_list, "")
    )

    # Check if a file is ignored when added to the ignore list.
    ignore_list = {
      ExceptionType.ALL: [re.compile(relevant_files[0].as_posix())]
    }
    self.assertCountEqual(
      set(relevant_files) - set(relevant_files[:1]),
      filter.get_filtered_files([".cc", ".mm"], ignore_list, ""),
    )

    # Check if files are filtered based on given directory.
    ignore_list = {}
    self.assertCountEqual(
      relevant_files,
      filter.get_filtered_files(
        [".cc", ".mm"], ignore_list, "tools/traffic_annotation"
      ),
    )
    self.assertEqual(
      [], filter.get_filtered_files([".cc", ".mm"], ignore_list, "content")
    )

  def test_get_filtered_files_sequential(self):
    """Tests that FileFilter.get_filtered_files() correctly respects different
    accepted_suffixes when called sequentially."""
    filter = FileFilter()
    filter.git_file_for_testing = TEST_DATA_DIR / "git_list.txt"
    filter.get_files_from_git()

    cc_files = filter.get_filtered_files([".cc"], {}, "")
    for f in cc_files:
      self.assertEqual(".cc", f.suffix)
    self.assertTrue(
      any(f.name == "test_sample_annotations.cc" for f in cc_files)
    )

    mm_files = filter.get_filtered_files([".mm"], {}, "")
    for f in mm_files:
      self.assertEqual(".mm", f.suffix)
    self.assertTrue(any(f.name == "objective_cpp.mm" for f in mm_files))

  def test_is_safelisted(self):
    """Tests if Auditor._is_safe_listed() works as expected. Inherently checks
    Auditor.load_safe_list() as well."""
    auditor = Auditor(get_current_platform())  # use the real safe_list.txt
    for t in ExceptionType:
      # Anything in /tools directory is safelisted for all types.
      self.assertTrue(auditor._is_safe_listed(Path("tools/something.cc"), t))
      self.assertTrue(
        auditor._is_safe_listed(Path("tools/somewhere/something.mm"), t)
      )

      # Anything in a general folder is not safelisted for any type.
      self.assertFalse(auditor._is_safe_listed(Path("something.cc"), t))
      self.assertFalse(auditor._is_safe_listed(Path("content/something.mm"), t))

    # Files defining missing annotation functions in net/ are exception of
    # 'missing' type.
    self.assertFalse(
      auditor._is_safe_listed(
        Path("net/url_request/url_fetcher.cc"), ExceptionType.MISSING
      )
    )
    self.assertTrue(
      auditor._is_safe_listed(
        Path("net/url_request/url_request_context.cc"), ExceptionType.MISSING
      )
    )

    # Files with the word "test" in their path can have the "test" annotation.
    self.assertFalse(
      auditor._is_safe_listed(
        Path("net/url_request/url_fetcher.cc"), ExceptionType.TEST_ANNOTATION
      )
    )
    self.assertTrue(
      auditor._is_safe_listed(
        Path("chrome/browser/test_something.cc"), ExceptionType.TEST_ANNOTATION
      )
    )
    self.assertTrue(
      auditor._is_safe_listed(
        Path("test/send_something.cc"), ExceptionType.TEST_ANNOTATION
      )
    )

  def test_annotation_deserialization(self) -> None:
    test_cases = [
      ("good_complete_annotation.txt", None, Annotation.Type.COMPLETE),
      (
        "good_branched_completing_annotation.txt",
        None,
        Annotation.Type.BRANCHED_COMPLETING,
      ),
      ("good_completing_annotation.txt", None, Annotation.Type.COMPLETING),
      ("good_partial_annotation.txt", None, Annotation.Type.PARTIAL),
      ("good_test_annotation.txt", ErrorType.TEST_ANNOTATION, None),
      ("missing_annotation.txt", ErrorType.MISSING_TAG_USED, None),
      ("good_no_annotation.txt", ErrorType.NO_ANNOTATION, None),
      ("bad_syntax_annotation1.txt", ErrorType.SYNTAX, None),
      ("bad_syntax_annotation2.txt", ErrorType.SYNTAX, None),
      ("bad_syntax_annotation3.txt", ErrorType.SYNTAX, None),
      ("bad_syntax_annotation4.txt", ErrorType.SYNTAX, None),
      ("bad_syntax_annotation5.txt", ErrorType.SYNTAX, None),
      ("bad_syntax_annotation6.txt", ErrorType.SYNTAX, None),
      # "fatal" means a Python exception gets raised.
      ("fatal_annotation1.txt", "fatal", None),
      ("fatal_annotation2.txt", "fatal", None),
      ("fatal_annotation3.txt", "fatal", None),
    ]

    for test_case in test_cases:
      logger.debug("Testing: {}".format(test_case))

      (file_name, error_type, annotation_type) = test_case

      if error_type == "fatal":
        # Should raise a Python exception.
        with self.assertRaises(Exception):
          annotation, errors = self.deserialize(file_name)
      elif error_type:
        # Should raise an AuditorError of the specified type.
        annotation, errors = self.deserialize(file_name)
        self.assertEqual(1, len(errors))
        self.assertEqual(error_type, errors[0].type)
      else:
        # Should not raise an error.
        annotation, errors = self.deserialize(file_name)
        self.assertEqual([], errors)
        self.assertEqual(annotation_type, annotation.type, file_name)

      # Check contents for one complete sample.
      if file_name != "good_complete_annotation.txt":
        continue

      self.assertEqual(
        annotation.unique_id, "supervised_user_refresh_token_fetcher"
      )
      self.assertEqual(
        annotation.file,
        Path(
          "chrome/browser/supervised_user/legacy/"
          "supervised_user_refresh_token_fetcher.cc"
        ),
      )
      self.assertEqual(annotation.line, 166)
      self.assertEqual(annotation.proto.semantics.sender, "Supervised Users")
      self.assertEqual(annotation.proto.policy.cookies_allowed, 1)

  def test_get_reserved_ids_coverage(self):
    """Tests if RESERVED_IDS has all known ids."""
    self.assertEqual(
      ["test", "test_partial", "missing", "undefined"], RESERVED_IDS
    )

  def test_reserved_ids_usage_detection(self):
    """Tests if use of reserved ids are detected."""
    for reserved_id in RESERVED_IDS:
      annotation = Annotation()
      annotation.type = Annotation.Type.COMPLETE
      annotation.unique_id = reserved_id
      errors = self.run_id_checker(annotation)
      self.assertEqual(1, len(errors))
      self.assertEqual(ErrorType.RESERVED_ID_HASH_CODE, errors[0].type)

      annotation.type = Annotation.Type.PARTIAL
      annotation.unique_id = "nonempty"
      annotation.second_id = reserved_id
      errors = self.run_id_checker(annotation)
      self.assertEqual(1, len(errors))
      self.assertEqual(ErrorType.RESERVED_ID_HASH_CODE, errors[0].type)

  def test_repeated_ids_detection(self):
    """Tests if use of repeated ids are detected."""
    id_checker = IdChecker([])

    # Check if several different hash codes result in no error.
    annotations = [
      self.create_annotation_sample(unique_id=i) for i in range(10)
    ]
    errors = id_checker.check_ids(annotations)
    self.assertEqual([], errors)

    # Check if repeating the same hash codes results in errors.
    annotations = [
      self.create_annotation_sample(unique_id=i // 2) for i in range(20)
    ]
    errors = id_checker.check_ids(annotations)
    self.assertCountEqual(
      [ErrorType.REPEATED_ID] * 10, [e.type for e in errors]
    )

  def test_similar_unique_and_second_ids_detection(self):
    """Tests if having the same unique id and second id is detected."""
    for t in Annotation.Type:
      annotation = Annotation()
      annotation.type = t
      annotation.unique_id = "the_same"
      annotation.second_id = "the_same"
      errors = self.run_id_checker(annotation)
      if annotation.needs_two_ids():
        self.assertEqual(1, len(errors), t)
      else:
        self.assertEqual(0, len(errors), t)

  def test_duplicate_ids_detection(self):
    """Tests unique id and second id collision cases."""
    T = Annotation.Type
    annotation_types = list(T)
    for type1, type2 in itertools.product(*[list(T)] * 2):
      if annotation_types.index(type2) < annotation_types.index(type1):
        continue

      for id1, id2, id3, id4 in itertools.product(
        *[range(1, 5) for i in range(4)]
      ):
        logger.debug(
          "Testing ({}, {}, {}, {}, {}, {})".format(
            type1, type2, id1, id2, id3, id4
          )
        )

        annotation1 = Annotation()
        annotation1.type = type1
        annotation1.unique_id = str(id1)
        annotation1.second_id = str(id2)

        annotation2 = Annotation()
        annotation2.type = type2
        annotation2.unique_id = str(id3)
        annotation2.second_id = str(id4)

        id_checker = IdChecker([])
        errors = id_checker.check_ids([annotation1, annotation2])

        first_needs_two = annotation1.needs_two_ids()
        second_needs_two = annotation2.needs_two_ids()

        unique_ids = set(
          id for a in [annotation1, annotation2] for id in a.get_ids()
        )

        if first_needs_two and second_needs_two:
          # If both need 2 ids, either the 4 ids should be different, or the
          # second ids should be equal and both annotations should be of types
          # partial/branched-completing.
          if len(unique_ids) == 4:
            self.assertFalse(errors)
          elif len(unique_ids) == 3:
            acceptable = (
              id2 == id4
              and type1 in [T.PARTIAL, T.BRANCHED_COMPLETING]
              and type2 in [T.PARTIAL, T.BRANCHED_COMPLETING]
            )
            self.assertEqual(not acceptable, bool(errors))
          else:
            self.assertTrue(errors)
        elif first_needs_two and not second_needs_two:
          # If just the first one needs two ids, then either the 3 ids should be
          # different or the first annotation would be partial and the second
          # completing, with one common id.
          if len(unique_ids) == 3:
            self.assertFalse(errors)
          elif len(unique_ids) == 2:
            acceptable = (
              id2 == id3 and type1 == T.PARTIAL and type2 == T.COMPLETING
            )
            self.assertEqual(not acceptable, bool(errors))
          else:
            self.assertTrue(errors)
        elif not first_needs_two and second_needs_two:
          # Can only be valid if all 3 are different.
          self.assertEqual(len(unique_ids) != 3, bool(errors))
        else:
          # If none requires 2 ids, it can only be valid if ids are different.
          self.assertEqual(len(unique_ids) != 2, bool(errors))

  def test_check_ids_format(self):
    """Tests if IDs' format is correctly checked."""
    test_cases = [
      ("ID1", True),
      ("id2", True),
      ("Id_3", True),
      ("ID?4", False),
      ("ID:5", False),
      ("ID>>6", False),
    ]

    annotation = self.create_annotation_sample()
    for test_case in test_cases:
      # Set type to complete to require just unique ID.
      annotation.type = Annotation.Type.COMPLETE
      annotation.unique_id = test_case[0]
      errors = self.run_id_checker(annotation)
      self.assertEqual(not test_case[1], bool(errors), test_case[0])

      # Set type to partial to require both ids.
      annotation.type = Annotation.Type.PARTIAL
      annotation.unique_id = "Something_Good"
      annotation.second_id = test_case[0]
      self.run_id_checker(annotation)
      self.assertEqual(not test_case[1], bool(errors), test_case[0])

    # Test all cases together.
    annotations = []

    false_sample_count = 0
    for test_case in test_cases:
      annotation = self.create_annotation_sample()
      annotation.type = Annotation.Type.COMPLETE
      annotation.unique_id = test_case[0]
      annotations.append(annotation)
      if not test_case[1]:
        false_sample_count += 1

    id_checker = IdChecker([])
    errors = id_checker.check_ids(annotations)
    self.assertEqual(false_sample_count, len(errors))

  def test_check_complete_annotations(self):
    """Tests if Auditor.check_annotation_contents() works as expected for
    COMPLETE annotations. It also inherently checks
    Auditor.is_annotation_complete(), Auditor.is_annotation_consistent(), and
    Auditor.is_in_grouping_xml()."""
    annotations = []
    expected_errors_count = 0

    Destination = traffic_annotation.TrafficSemantics.Destination
    CookiesAllowed = traffic_annotation.TrafficPolicy.CookiesAllowed

    test_no = 0
    while True:
      annotation = self.create_annotation_sample()
      annotation.unique_id = "foobar_policy_fetcher{}".format(test_no)
      test_description = ""
      expect_error = True
      logger.info(
        "test_check_complete_annotations test number {}".format(test_no)
      )
      if test_no == 0:
        test_description = "All fields OK."
        expect_error = False
      elif test_no == 1:
        test_description = "Missing semantics::sender"
        annotation.proto.semantics.sender = ""
      elif test_no == 2:
        test_description = "Missing semantics::description"
        annotation.proto.semantics.description = ""
      elif test_no == 3:
        test_description = "Missing semantics::trigger"
        annotation.proto.semantics.trigger = ""
      elif test_no == 4:
        test_description = "Missing semantics::data"
        annotation.proto.semantics.data = ""
      elif test_no == 5:
        test_description = "Missing semantics::destination"
        annotation.proto.semantics.destination = Destination.UNSPECIFIED
      elif test_no == 6:
        test_description = "Missing policy::cookies_allowed"
        annotation.proto.policy.cookies_allowed = CookiesAllowed.UNSPECIFIED
      elif test_no == 7:
        test_description = (
          "policy::cookies_allowed = NO with existing policy::cookies_store."
        )
        annotation.proto.policy.cookies_allowed = CookiesAllowed.NO
        annotation.proto.policy.cookies_store = "somewhere"
      elif test_no == 8:
        test_description = (
          "policy::cookies_allowed = NO and no policy::cookies_store."
        )
        annotation.proto.policy.cookies_allowed = CookiesAllowed.NO
        annotation.proto.policy.cookies_store = ""
        expect_error = False
      elif test_no == 9:
        test_description = (
          "policy::cookies_allowed = YES and policy::cookies_store exists."
        )
        annotation.proto.policy.cookies_allowed = CookiesAllowed.YES
        annotation.proto.policy.cookies_store = "somewhere"
        expect_error = False
      elif test_no == 10:
        test_description = (
          "policy::cookies_allowed = YES and no policy::cookies_store."
        )
        annotation.proto.policy.cookies_allowed = CookiesAllowed.YES
        annotation.proto.policy.cookies_store = ""
      elif test_no == 11:
        test_description = "Missing policy::setting."
        annotation.proto.policy.setting = ""
        expect_error = False
      elif test_no == 12:
        test_description = (
          "Missing chrome policy and policy::policy_exception_justification."
        )
        annotation.proto.policy.ClearField("chrome_policy")
        annotation.proto.policy.ClearField("chrome_device_policy")
        annotation.proto.policy.policy_exception_justification = ""
      elif test_no == 13:
        test_description = (
          "Missing chrome policy and existing "
          "policy::policy_exception_justification."
        )
        annotation.proto.policy.ClearField("chrome_policy")
        annotation.proto.policy.ClearField("chrome_device_policy")
        annotation.proto.policy.policy_exception_justification = "Because!"
        expect_error = False
      elif test_no == 14:
        test_description = (
          "Existing chrome policy and no "
          "policy::policy_exception_justification."
        )
        self.assertTrue(annotation.proto.policy.chrome_policy)
        annotation.proto.policy.policy_exception_justification = ""
        expect_error = False
      elif test_no == 15:
        test_description = (
          "Existing chrome policy and existing "
          "policy::policy_exception_justification."
        )
        self.assertTrue(annotation.proto.policy.chrome_policy)
        annotation.proto.policy.policy_exception_justification = "Because!"
      elif test_no == 16:
        test_description = "Missing semantics::internal::contacts"
        annotation.proto.semantics.internal.Clear()
      elif test_no == 17:
        test_description = "Missing semantics::internal::contacts::email"
        annotation.proto.semantics.internal.ClearField("contacts")
      elif test_no == 18:
        test_description = "Missing semantics::internal::user_data::type"
        annotation.proto.semantics.user_data.Clear()
      elif test_no == 19:
        test_description = "Empty value semantics::internal::user_data::type"
        annotation.proto.semantics.user_data.ClearField("type")
      elif test_no == 20:
        test_description = "Invalid format semantics::last_reviewed"
        annotation.proto.semantics.last_reviewed = "23-12-2023"
      elif test_no == 21:
        test_description = (
          "Existing chrome policy (device policy only) and "
          "missing policy::policy_exception_justification."
        )
        self.assertTrue(annotation.proto.policy.chrome_device_policy)
        annotation.proto.policy.ClearField("chrome_policy")
        annotation.proto.policy.policy_exception_justification = ""
        expect_error = False
      else:
        # Done checking individual test cases.
        break

      logger.debug("Testing: {}".format(test_description))

      self.auditor.extracted_annotations = [annotation]
      errors = self.auditor.check_annotation_contents()

      if expect_error:
        self.assertEqual(
          1, len(errors), "test_no={}, errors={}".format(test_no, errors)
        )
      else:
        self.assertEqual(
          [], errors, "test_no={}, errors={}".format(test_no, errors)
        )

      annotations.append(annotation)

      if expect_error:
        expected_errors_count += 1

      test_no += 1

    # Check all.
    self.auditor.extracted_annotations = annotations
    errors = self.auditor.check_annotation_contents()
    self.assertEqual(expected_errors_count, len(errors))

  def test_is_completable_with(self):
    """Tests is Annotation.is_completable_with() works as expected."""
    T = Annotation.Type
    for type1, type2 in itertools.product(*[list(T)] * 2):
      for ids in range(256):
        annotation1 = self.create_annotation_sample(
          type1, ids % 4, (ids >> 2) % 4
        )
        annotation2 = self.create_annotation_sample(
          type2, (ids >> 4) % 4, (ids >> 6)
        )
        expectation = False
        if annotation1.type == T.PARTIAL and annotation1.second_id:
          expectation = expectation or (
            annotation2.type == T.COMPLETING
            and annotation1.second_id_hash_code
            == annotation2.unique_id_hash_code
          )
          expectation = expectation or (
            annotation2.type == T.BRANCHED_COMPLETING
            and annotation1.second_id_hash_code
            == annotation2.second_id_hash_code
          )
        self.assertEqual(
          annotation1.is_completable_with(annotation2),
          expectation,
          "{} <=> {}".format(type1, type2),
        )

  def test_create_complete_annotation(self):
    """Tests is Annotation.create_complete_annotation() works as
    expected."""
    instance = self.create_annotation_sample()
    other = self.create_annotation_sample()

    instance.proto.semantics.Clear()
    instance.proto.policy.ClearField('chrome_policy')
    other.proto.policy.ClearField('chrome_device_policy')

    instance.type = Annotation.Type.PARTIAL
    other.type = Annotation.Type.COMPLETING

    # Partial and Completing.
    instance.second_id = "SomeID"
    other.unique_id = "SomeID"
    combination, errors = instance.create_complete_annotation(other)
    self.assertEqual([], errors)
    self.assertEqual(
      combination.unique_id_hash_code, instance.unique_id_hash_code
    )

    # Partial and Branched-completing.
    other.type = Annotation.Type.BRANCHED_COMPLETING
    other.second_id = "SomeID"
    instance.second_id = "SomeID"
    self.assertEqual(len(instance.proto.policy.chrome_policy), 0)
    self.assertEqual(len(instance.proto.policy.chrome_device_policy), 1)
    self.assertEqual(len(other.proto.policy.chrome_policy), 1)
    self.assertEqual(len(other.proto.policy.chrome_device_policy), 0)
    combination, errors = instance.create_complete_annotation(other)
    self.assertEqual([], errors)
    self.assertEqual(combination.unique_id_hash_code, other.unique_id_hash_code)
    self.assertEqual(len(combination.proto.policy.chrome_policy), 1)
    self.assertEqual(len(combination.proto.policy.chrome_device_policy), 1)

    # Inconsistent field.
    Destination = traffic_annotation.TrafficSemantics.Destination
    other.proto.MergeFrom(instance.proto)
    other.type = Annotation.Type.BRANCHED_COMPLETING
    other.second_id = "SomeID"
    instance.second_id = "SomeID"
    instance.proto.semantics.destination = Destination.WEBSITE
    other.proto.semantics.destination = Destination.LOCAL
    annotation, errors = instance.create_complete_annotation(other)
    self.assertEqual(1, len(errors))

  def test_load_from_archive(self):
    """Tests that Annotation.load_from_archive() works as expected."""
    archived = ArchivedAnnotation(
      type=Annotation.Type.PARTIAL,
      id=UniqueId("foobar"),
      second_id=UniqueId("baz"),
      content_hash_code=HashCode(32),
      os_list=["linux", "windows"],
      added_in_milestone=62,
      semantics_fields=[2, 3],
      policy_fields=[-1, 3, 4],
      file_path=Path("foobar.cc"),
    )
    annotation = Annotation.load_from_archive(archived)
    self.assertTrue(annotation.is_loaded_from_archive)
    self.assertEqual(annotation.type, archived.type)
    self.assertEqual(annotation.unique_id, archived.id)
    self.assertEqual(annotation.unique_id_hash_code, archived.hash_code)
    self.assertEqual(annotation.second_id, archived.second_id)
    self.assertEqual(annotation.archived_content_hash_code, 32)
    self.assertEqual(annotation.archived_added_in_milestone, 62)
    self.assertEqual(
      annotation.get_semantics_field_numbers(), archived.semantics_fields
    )
    self.assertEqual(
      annotation.get_policy_field_numbers(), archived.policy_fields
    )
    self.assertEqual(annotation.file, archived.file_path)

  def test_annotations_xml(self):
    """Tests is annotations.xml has proper content."""
    # annotations.xml should parse without errors.
    exporter = Exporter(get_current_platform())
    exporter.load_annotations_xml()
    errors = exporter.check_archived_annotations()
    self.assertEqual([], errors)

    # The content of annotations.xml shouldn't change when writing it.
    old_xml = Exporter.ANNOTATIONS_XML_PATH.read_text(encoding="utf-8")
    new_xml = exporter._generate_serialized_xml()
    self.assertEqual(old_xml, new_xml)

  def test_grouping_xml(self):
    """Tests is grouping.xml has proper content."""
    # grouping.xml should parse without errors.
    exporter = Exporter(get_current_platform())
    exporter.load_grouping_xml(Exporter.GROUPING_XML_PATH)

    # The content of grouping.xml shouldn't change when writing it.
    old_xml = Exporter.GROUPING_XML_PATH.read_text(encoding="utf-8")
    new_xml = exporter._generate_serialized_grouping_xml()
    self.assertEqual(old_xml, new_xml)

  def test_grouping_required_fields_errors(self) -> None:
    """Tests is grouping.xml has no content."""
    # grouping.xml should parse with errors.
    grouping_erro_xml_path = (
      TEST_DATA_DIR / "test_required_field_error_grouping.xml"
    )
    exporter = Exporter(get_current_platform())
    self.assertRaises(
      ValueError, lambda: exporter.load_grouping_xml(grouping_erro_xml_path)
    )

  def test_annotations_xml_differences(self):
    """Tests if annotations.xml changes are correctly reported."""
    exporter = Exporter(get_current_platform())

    xml1 = (TEST_DATA_DIR / "annotations_sample1.xml").read_text(
      encoding="utf-8"
    )
    xml2 = (TEST_DATA_DIR / "annotations_sample2.xml").read_text(
      encoding="utf-8"
    )
    xml3 = (TEST_DATA_DIR / "annotations_sample3.xml").read_text(
      encoding="utf-8"
    )

    diff12 = exporter._get_xml_differences(xml1, xml2)
    diff13 = exporter._get_xml_differences(xml1, xml3)
    diff23 = exporter._get_xml_differences(xml2, xml3)

    expected_diff12 = (TEST_DATA_DIR / "annotations_diff12.txt").read_text(
      encoding="utf-8"
    )
    expected_diff13 = (TEST_DATA_DIR / "annotations_diff13.txt").read_text(
      encoding="utf-8"
    )
    expected_diff23 = (TEST_DATA_DIR / "annotations_diff23.txt").read_text(
      encoding="utf-8"
    )

    self.assertEqual(expected_diff12, diff12)
    self.assertEqual(expected_diff13, diff13)
    self.assertEqual(expected_diff23, diff23)

  def test_annotation_grouping(self):
    """Tests if an annotation is in test_grouping.xml or not."""
    grouping_xml_path = TEST_DATA_DIR / "test_grouping.xml"
    errors = self.auditor.run_all_checks([], True, grouping_xml_path)
    self.assertTrue(errors)
    grouping_xml_ids = self.auditor._get_grouping_xml_ids(grouping_xml_path)
    self.assertCountEqual(
      [
        "foobar_policy_fetcher",
        "foobar_info_fetcher",
        "fizzbuzz_handle_front_end_messages",
        "fizzbuzz_hard_coded_data_source",
        "fizzbuzz_http_handler",
        "widget_grabber",
      ],
      grouping_xml_ids,
    )

  def test_setup(self) -> None:
    """|self.sample_annotations| should include all those inside
    test_data/test_sample_annotations.cc"""
    expected = [
      "ok_annotation",
      "ok_annotation_pa_api",
      "ok_annotation_legacy_api",
      "ok_annotation_only_owner",
      "syntax_error_annotation",
      "incomplete_error_annotation",
      "invalid_assignment_annotation",
      "partially_populated_safe_listed",
      "missing_all_new_field_safe_listed",
      "ok_new_fields_safe_listed",
      "missing_new_fields_not_safe_listed",
      "missing_email_not_safe_listed",
      "invalid_userdata_not_safe_listed",
      "invalid_api_service_name",
      "invalid_api_service_name_subdomain",
      "invalid_legacy_api_url_googleapis",
      "invalid_legacy_api_url_format",
    ]
    self.assertCountEqual(expected, self.sample_annotations.keys())

  def test_ensure_errors(self) -> None:
    """In the |test_sample_annotations.cc| there are some broken annotations.

    This test ensures that AuditorUI catches these errors by
    running from start to finish via |.main()|
    """
    # Suppress |self.auditor_ui.main()| prints to stdout.
    with open(os.devnull, "w") as devnull:
      sys.stdout = devnull
      self.assertEqual(1, self.auditor_ui.main())  # 1 indicates errors caught.
      sys.stdout = sys.__stdout__

  def test_result_ok(self) -> None:
    errors = self.auditor.parse_extractor_output(
      [self.sample_annotations["ok_annotation"]]
    )
    errors.extend(
      self.auditor.run_all_checks([], False, Exporter.GROUPING_XML_PATH)
    )

    # Assert that correct annotation has been extracted and is OK (no errors).
    self.assertFalse(errors)
    self.assertTrue(self.auditor.extracted_annotations)

  def test_result_ok_pa_api(self) -> None:
    errors = self.auditor.parse_extractor_output(
      [self.sample_annotations["ok_annotation_pa_api"]]
    )
    errors.extend(
      self.auditor.run_all_checks([], False, Exporter.GROUPING_XML_PATH)
    )

    # Assert that correct annotation has been extracted and is OK (no errors).
    self.assertFalse(errors)
    self.assertTrue(self.auditor.extracted_annotations)

  def test_result_ok_legacy_api(self) -> None:
    errors = self.auditor.parse_extractor_output(
      [self.sample_annotations["ok_annotation_legacy_api"]]
    )
    errors.extend(
      self.auditor.run_all_checks([], False, Exporter.GROUPING_XML_PATH)
    )

    # Assert that correct annotation has been extracted and is OK (no errors).
    self.assertFalse(errors)
    self.assertTrue(self.auditor.extracted_annotations)

  def test_syntax_error(self) -> None:
    errors = self.auditor.parse_extractor_output(
      [self.sample_annotations["syntax_error_annotation"]]
    )

    self.assertTrue(errors)
    result = errors[0]
    self.assertEqual(ErrorType.SYNTAX, result.type)
    self.assertTrue("sender: \"Cloud Policy\"': Expected \"{\"" in str(result))

  def test_incomplete_error(self) -> None:
    self.auditor.parse_extractor_output(
      [self.sample_annotations["incomplete_error_annotation"]]
    )

    self.assertTrue(self.auditor.extracted_annotations)
    errors = self.auditor.run_all_checks([], True, Exporter.GROUPING_XML_PATH)
    self.assertTrue(errors)
    result = errors[0]
    self.assertEqual(ErrorType.INCOMPLETE_ANNOTATION, result.type)

    expected_missing_fields = [
      "sender",
      "chrome_policy",
      "chrome_device_policy",
      "cookies_store",
      "policy_exception_justification",
    ]
    missing_fields = (
      str(result).split("missing fields:", 1)[1].lstrip().split(", ")
    )
    self.assertCountEqual(expected_missing_fields, missing_fields)

  def test_invalid_date_format_errors(self) -> None:
    self.auditor.parse_extractor_output(
      [self.sample_annotations["invalid_assignment_annotation"]]
    )

    self.assertTrue(self.auditor.extracted_annotations)
    errors = self.auditor.run_all_checks([], True, Exporter.GROUPING_XML_PATH)
    self.assertTrue(errors)
    result = errors[0]
    self.assertEqual(ErrorType.INVALID_DATE_FORMAT, result.type)

  def test_missing_new_fields_errors(self) -> None:
    """Annotation is Missing new fields, related class is not in safe_list.txt.
    Annotation check returns MISSING_NEW_FIELDS error."""
    self.auditor.parse_extractor_output(
      [self.sample_annotations["missing_new_fields_not_safe_listed"]]
    )
    expected_error_msg = [
      'last_reviewed',
      'internal::contacts',
      'user_data::type',
    ]

    self.assertTrue(self.auditor.extracted_annotations)
    errors = self.auditor.run_all_checks([], True, Exporter.GROUPING_XML_PATH)
    self.assertTrue(errors)
    self.assertEqual(ErrorType.MISSING_NEW_FIELDS, errors[0].type)
    for text in expected_error_msg:
      self.assertTrue(errors[0].message.find(text) >= 0)

  def test_missing_email_error(self) -> None:
    """Annotation is Missing email value, related class is not in safe_list.txt.
    Annotation check returns MISSING_NEW_FIELDS error."""
    self.auditor.parse_extractor_output(
      [self.sample_annotations["missing_email_not_safe_listed"]]
    )
    self.assertTrue(self.auditor.extracted_annotations)
    errors = self.auditor.run_all_checks([], True, Exporter.GROUPING_XML_PATH)
    self.assertTrue(errors)
    self.assertEqual(ErrorType.MISSING_NEW_FIELDS, errors[0].type)
    self.assertTrue(
      errors[0].message.find(
        'internal::contacts::email or internal::contacts::owners'
      )
      >= 0
    )

  def test_user_data_unspecified(self) -> None:
    """Annotation user_data::type contains UNSPECIFIED value. Annotation Check
    returns INVALID_USER_DATA_TYPE error."""
    self.auditor.parse_extractor_output(
      [self.sample_annotations["invalid_userdata_not_safe_listed"]]
    )
    self.assertTrue(self.auditor.extracted_annotations)
    errors = self.auditor.run_all_checks([], True, Exporter.GROUPING_XML_PATH)
    self.assertTrue(errors)
    self.assertEqual(ErrorType.INVALID_USER_DATA_TYPE, errors[0].type)

  def test_invalid_api_service_name(self) -> None:
    """Annotation traffic_semantics::api_service_name contains INVALID value.
    Annotation Check returns INVALID_API_SERVICE_NAME error."""
    self.auditor.parse_extractor_output(
      [self.sample_annotations["invalid_api_service_name"]]
    )
    self.assertTrue(self.auditor.extracted_annotations)
    errors = self.auditor.run_all_checks([], True, Exporter.GROUPING_XML_PATH)
    self.assertTrue(errors)
    self.assertEqual(ErrorType.INVALID_API_SERVICE_NAME, errors[0].type)

  def test_invalid_api_service_name_subdomain(self) -> None:
    """Annotation traffic_semantics::api_service_name uses a subdomain other
    than 'pa' or 'corp'. Annotation Check returns INVALID_API_SERVICE_NAME
    error."""
    self.auditor.parse_extractor_output(
      [self.sample_annotations["invalid_api_service_name_subdomain"]]
    )
    self.assertTrue(self.auditor.extracted_annotations)
    errors = self.auditor.run_all_checks([], True, Exporter.GROUPING_XML_PATH)
    self.assertTrue(errors)
    self.assertEqual(ErrorType.INVALID_API_SERVICE_NAME, errors[0].type)

  def test_check_api_service_name_format(self) -> None:
    """Tests Annotation.check_api_service_name_format() directly on valid and
    invalid inputs."""
    valid_names = [
      "",
      "foobar.googleapis.com",
      "foobar.pa.googleapis.com",
      "remotedesktop.corp.googleapis.com",
      "foo-bar_1.pa.googleapis.com",
      "pa.googleapis.com",
    ]
    for name in valid_names:
      annotation = self.create_annotation_sample()
      annotation.proto.semantics.api_service_name = name
      self.assertEqual([], annotation.check_api_service_name_format(), name)

    invalid_names = [
      "googleapis.com",
      ".pa.googleapis.com",
      "foobar.other.googleapis.com",
      "foobar.PA.googleapis.com",
      "foo.bar.pa.googleapis.com",
      "foobar.pa.pa.googleapis.com",
      "https://foobar.pa.googleapis.com",
      "foobar.pa.googleapis.com/v1",
    ]
    for name in invalid_names:
      annotation = self.create_annotation_sample()
      annotation.proto.semantics.api_service_name = name
      errors = annotation.check_api_service_name_format()
      self.assertEqual(1, len(errors), name)
      self.assertEqual(ErrorType.INVALID_API_SERVICE_NAME, errors[0].type)

  def test_invalid_legacy_api_url_googleapis(self) -> None:
    """Annotation traffic_semantics::legacy_api_url uses a googleapis.com
    subdomain. Annotation Check returns INVALID_LEGACY_API_URL error."""
    self.auditor.parse_extractor_output(
      [self.sample_annotations["invalid_legacy_api_url_googleapis"]]
    )
    self.assertTrue(self.auditor.extracted_annotations)
    errors = self.auditor.run_all_checks([], True, Exporter.GROUPING_XML_PATH)
    self.assertTrue(errors)
    self.assertEqual(ErrorType.INVALID_LEGACY_API_URL, errors[0].type)
    self.assertIn("use api_service_name instead", str(errors[0]))

  def test_invalid_legacy_api_url_format(self) -> None:
    """Annotation traffic_semantics::legacy_api_url is not a valid URL.
    Annotation Check returns INVALID_LEGACY_API_URL error."""
    self.auditor.parse_extractor_output(
      [self.sample_annotations["invalid_legacy_api_url_format"]]
    )
    self.assertTrue(self.auditor.extracted_annotations)
    errors = self.auditor.run_all_checks([], True, Exporter.GROUPING_XML_PATH)
    self.assertTrue(errors)
    self.assertEqual(ErrorType.INVALID_LEGACY_API_URL, errors[0].type)
    self.assertIn("is not a valid URL", str(errors[0]))

  def test_check_static_content_format(self) -> None:
    """Tests static_content validation, oneof exclusivity, and archive load."""
    # Unset is valid.
    annotation = self.create_annotation_sample()
    self.assertEqual([], annotation.check_static_content_format())

    # static_content: true is valid.
    annotation.proto.semantics.static_content = True
    self.assertEqual([], annotation.check_static_content_format())
    self.assertEqual([], self.auditor._check_complete_annotation(annotation))

    # static_content: false is rejected.
    annotation.proto.semantics.static_content = False
    errors = self.auditor._check_complete_annotation(annotation)
    self.assertEqual(1, len(errors))
    self.assertEqual(ErrorType.INVALID_STATIC_CONTENT, errors[0].type)
    self.assertIn("static_content must be true", str(errors[0]))

    # Oneof rejects setting static_content alongside api_service_name.
    conflict = extractor.Annotation(
      language=extractor.CPP_LANGUAGE,
      file_path=Path("chrome/browser/foobar.cc"),
      line_number=1,
      type_name=extractor.AnnotationType.COMPLETE,
      unique_id="test_oneof_conflict",
      text=(
        'semantics { api_service_name: "foo.googleapis.com" '
        'static_content: true }'
      ),
    )
    errors = Annotation().deserialize(conflict)
    self.assertEqual(1, len(errors))
    self.assertEqual(ErrorType.SYNTAX, errors[0].type)

    # Non-boolean literal in textproto is rejected as syntax error.
    bad_type = extractor.Annotation(
      language=extractor.CPP_LANGUAGE,
      file_path=Path("chrome/browser/foobar.cc"),
      line_number=1,
      type_name=extractor.AnnotationType.COMPLETE,
      unique_id="test_bad_static_content_type",
      text='semantics { static_content: "yes" }',
    )
    errors = Annotation().deserialize(bad_type)
    self.assertEqual(1, len(errors))
    self.assertEqual(ErrorType.SYNTAX, errors[0].type)

    # Archiving/reloading a partial annotation with static_content (tag 12).
    archived = ArchivedAnnotation(
      type=Annotation.Type.PARTIAL,
      id=UniqueId("static_partial"),
      second_id=UniqueId("static_completing"),
      content_hash_code=HashCode(1),
      os_list=["linux"],
      added_in_milestone=153,
      semantics_fields=[12],
      policy_fields=[],
      file_path=Path("foobar.cc"),
    )
    loaded = Annotation.load_from_archive(archived)
    self.assertTrue(loaded.proto.semantics.static_content)
    self.assertEqual([], loaded.check_static_content_format())

  def test_missing_new_fields_safe_listed_file(self) -> None:
    """Check annotation without new fields, related class is
    in safe_list.txt. Annotation Check does not return
    an new fields related error."""

    ## use real safe_list.txt
    auditor = Auditor(get_current_platform())
    auditor.parse_extractor_output(
      [self.sample_annotations["missing_all_new_field_safe_listed"]]
    )
    self.assertTrue(auditor.extracted_annotations)
    errors = auditor.run_all_checks([], False, Exporter.GROUPING_XML_PATH)
    self.assertFalse(errors)

  def test_partially_populated_safe_listed_file(self) -> None:
    """Check annotation with last_reviewed but missing email fields,
    related class is in safe_list.txt. Check returns MISSING_NEW_FIELDS
    annotation error."""
    auditor = Auditor(get_current_platform())
    auditor.parse_extractor_output(
      [self.sample_annotations["partially_populated_safe_listed"]]
    )
    self.assertTrue(auditor.extracted_annotations)
    errors = auditor.run_all_checks([], True, Exporter.GROUPING_XML_PATH)
    self.assertTrue(errors)
    for error in errors:
      self.assertEqual(ErrorType.MISSING_NEW_FIELDS, error.type)

  def test_ok_new_fields_safe_listed_file(self) -> None:
    """Annotation is complete with all new fields but still present in
    safe_list.txt. Check returns error to REMOVE_FROM_SAFE_LIST."""
    auditor = Auditor(get_current_platform())
    auditor.parse_extractor_output(
      [self.sample_annotations["ok_new_fields_safe_listed"]]
    )
    self.assertTrue(auditor.extracted_annotations)
    errors = auditor.run_all_checks([], True, Exporter.GROUPING_XML_PATH)
    self.assertTrue(errors)
    self.assertEqual(ErrorType.REMOVE_FROM_SAFE_LIST, errors[0].type)

  def test_get_current_platform(self) -> None:
    """Tests that the platform comes from the host OS, or from `target_os` in
    args.gn when the host can cross-compile to it."""
    debug_path = TEST_DATA_DIR / "out" / "Debug"
    android_path = TEST_DATA_DIR / "out" / "Android"
    ios_path = TEST_DATA_DIR / "out" / "Ios"

    # The host OS is mocked so that every host's logic is tested on every
    # host: no bot runs these tests on Mac.
    with mock.patch.object(
      platform, "system", autospec=True, return_value="Windows"
    ):
      self.assertEqual("windows", get_current_platform(debug_path))

    with mock.patch.object(
      platform, "system", autospec=True, return_value="Linux"
    ):
      self.assertEqual("linux", get_current_platform(debug_path))
      self.assertEqual("android", get_current_platform(android_path))

    with mock.patch.object(
      platform, "system", autospec=True, return_value="Darwin"
    ):
      self.assertEqual("mac", get_current_platform(debug_path))
      self.assertEqual("ios", get_current_platform(ios_path))
      # Android can't be built on a Mac host, so `target_os` is not trusted.
      self.assertEqual("mac", get_current_platform(android_path))

  def test_unsupported_platform_rejected_before_proto_import(self) -> None:
    """Tests that a build directory for an unsupported platform is reported as
    unsupported, rather than as missing the compiled proto."""
    with (
      mock.patch.object(
        util, "get_current_platform", autospec=True, return_value="ios"
      ),
      mock.patch.object(
        util, "import_compiled_proto", autospec=True
      ) as mock_import_proto,
    ):
      with self.assertRaisesRegex(ValueError, "Unsupported platform ios"):
        AuditorUI(TEST_DATA_DIR / "out" / "Ios", [])
      mock_import_proto.assert_not_called()

  def test_write_annotations_tsv_file(self) -> None:
    annotation, errors = self.deserialize("good_complete_annotation.txt")
    self.assertEqual([], errors)
    annotations = [annotation]

    self.maxDiff = None
    tsv_path = Path(tempfile.mktemp())
    write_annotations_tsv_file(tsv_path, annotations, [])
    self.assertTrue(tsv_path.exists())
    tsv_contents = tsv_path.read_text(encoding="utf-8")
    expected_contents = """Unique ID\tLast Update\tSender\tDescription\tTrigger\tData\tDestination\tCookies Allowed\tCookies Store\tSetting\tChrome Policy\tComments\tSource File
supervised_user_refresh_token_fetcher\t\tSupervised Users\tFetches an OAuth2 refresh token scoped down to the Supervised User Sync scope and tied to the given Supervised User ID, identifying the Supervised User Profile to be created.\tCalled when creating a new Supervised User profile in Chromium to fetch OAuth credentials for using Sync with the new profile.\t"The request is authenticated with an OAuth2 access token identifying the Google account and contains the following information:
* The Supervised User ID, a randomly generated 64-bit identifier for the profile.
* The device name, to identify the refresh token in account management."\tGoogle\tNo\t\tUsers can disable this feature by toggling 'Let anyone add a person to Chrome' in Chromium settings, under People.\tSupervisedUserCreationEnabled: false, external_policy: ""\t\thttps://cs.chromium.org/chromium/src/chrome/browser/supervised_user/legacy/supervised_user_refresh_token_fetcher.cc?l=166
"""
    self.assertEqual(expected_contents, tsv_contents)

  def test_result_ok_only_owner(self) -> None:
    """Annotation is complete with all new fields, and uses an owners file
    instead of email for contact info. Check returns no errors related to
    contact email or other new fields."""
    self.auditor.parse_extractor_output(
      [self.sample_annotations["ok_annotation_only_owner"]]
    )
    errors = self.auditor.run_all_checks([], False, Exporter.GROUPING_XML_PATH)

    # Assert that correct annotation has been extracted and is OK (no errors).
    self.assertTrue(self.auditor.extracted_annotations)
    self.assertFalse(errors)

  def test_run_all_checks_with_path_filter(self):
    """Test run_all_checks with a path filter defined. This simulates how the
    CQ auditor performs tests, since we only check updated files."""
    path_filter = [
      (TEST_DATA_DIR / "test_sample_annotations.cc")
      .relative_to(SRC_DIR)
      .as_posix()
    ]
    errors = self.auditor.run_all_checks(
      path_filter, True, Exporter.GROUPING_XML_PATH
    )
    self.assertFalse(errors)

  def test_get_gn_file_mtime_max(self):
    with tempfile.TemporaryDirectory() as tmp_dir:
      src_path = Path(tmp_dir)
      build_path = src_path / "out" / "Default"
      build_path.mkdir(parents=True)
      (src_path / "dir with space").mkdir()

      gn_file = src_path / "BUILD.gn"
      gni_file = src_path / "dir with space" / "foo.gni"
      unused_gn_file = src_path / "unused" / "BUILD.gn"
      unused_gn_file.parent.mkdir()
      for mtime, path in enumerate([gn_file, gni_file, unused_gn_file], 1000):
        path.write_text("", encoding="utf-8")
        os.utime(path, (mtime, mtime))

      # unused/BUILD.gn is the newest file, but it's not part of this build.
      # deleted.gni is, but it doesn't exist anymore.
      (build_path / "build.ninja.d").write_text(
        "build.ninja.stamp: ../../BUILD.gn ../../dir\\ with\\ space/foo.gni "
        "../../deleted.gni\n",
        encoding="utf-8",
      )

      self.assertEqual(
        os.path.getmtime(gni_file),
        self.auditor._get_gn_file_mtime_max(build_path),
      )

  def test_get_gn_file_mtime_max_without_ninja_deps(self):
    with tempfile.TemporaryDirectory() as tmp_dir:
      with self.assertRaisesRegex(FileNotFoundError, "build.ninja.d"):
        self.auditor._get_gn_file_mtime_max(Path(tmp_dir))

  def test_get_files_without_git_repo(self):
    """Tests throwaway --git-dir file discovery for Cog / non-git worktrees."""
    with tempfile.TemporaryDirectory() as outer_tmp:
      outer_path = Path(outer_tmp)
      src_path = outer_path / "chromium"
      src_path.mkdir()

      # DEPS-managed CIPD/GCS directories are gitignored in Chromium, which is
      # how they are kept out of the listing (no .gclient_entries parsing).
      (src_path / ".gitignore").write_text(
        "out/\n*.gen.cc\n/third_party/cipd_pkg/\n", encoding="utf-8"
      )
      (src_path / "chrome").mkdir()
      (src_path / "chrome" / ".gitignore").write_text(
        "ignored_dir/\n", encoding="utf-8"
      )
      (src_path / ".gitmodules").write_text(
        '[submodule "third_party/submod"]\n\tpath = third_party/submod\n'
        # A submodule whose *name* contains "path": its url/branch keys must
        # not leak into the excludes (regression test for the --get-regexp
        # anchoring in _build_worktree_excludes()).
        '[submodule "third_party/xpath"]\n'
        "\tpath = third_party/xpath\n"
        "\turl = https://example.com/xpath.git\n"
        "\tbranch = main\n",
        encoding="utf-8",
      )

      files_to_create = [
        "chrome/browser/foo.cc",
        "chrome/browser/UPPERCASE_TEST.cc",
        "chrome/browser/my_test_helper.cc",
        "chrome/browser/foo.gen.cc",
        "chrome/ignored_dir/bar.cc",
        "out/Default/obj.cc",
        "third_party/submod/sub.cc",
        "third_party/xpath/x.cc",
        "third_party/cipd_pkg/lib.cc",
        "tools/tool.cc",
        "ui/v1.0/dotted_dir.cc",
      ]
      for rel in files_to_create:
        full_path = src_path / rel
        full_path.parent.mkdir(parents=True, exist_ok=True)
        full_path.write_text("", encoding="utf-8")

      auditor = Auditor(get_current_platform())
      auditor._get_safe_list()
      self.assertIn("/tools/", auditor._safe_list_all_git_excludes)
      self.assertIn("*test*", auditor._safe_list_all_git_excludes)

      with (
        mock.patch("auditor.SRC_DIR", src_path),
        mock.patch("auditor.is_cog", return_value=True),
      ):
        file_filter = FileFilter()

        # Only `submodule.<name>.path` values become excludes; the url/branch
        # of the "xpath" submodule must not.
        excludes = file_filter._build_worktree_excludes("git")
        self.assertEqual(
          ["/third_party/submod/", "/third_party/xpath/"], excludes
        )

        file_filter.get_files_from_git(
          extra_excludes=auditor._safe_list_all_git_excludes
        )
        # Submodules, .gitignore (top-level & nested, incl. the CIPD dir),
        # /tools/, and lowercase *test* are excluded; UPPERCASE_TEST.cc stays
        # because core.ignoreCase=false matches safe_list.txt's case-sensitive
        # regexes.
        self.assertCountEqual(
          [
            Path(".gitignore"),
            Path(".gitmodules"),
            Path("chrome/.gitignore"),
            Path("chrome/browser/foo.cc"),
            Path("chrome/browser/UPPERCASE_TEST.cc"),
            Path("ui/v1.0/dotted_dir.cc"),
          ],
          file_filter.git_files,
        )

        # Scoping to a directory/prefix.
        file_filter.get_files_from_git(
          path_filters=["chrome/browser"],
          extra_excludes=auditor._safe_list_all_git_excludes,
        )
        self.assertCountEqual(
          [
            Path("chrome/browser/foo.cc"),
            Path("chrome/browser/UPPERCASE_TEST.cc"),
          ],
          file_filter.git_files,
        )

        # Scoping to a directory whose name contains a ".", with and without
        # the trailing slash (AuditorUI strips it). Must not be mistaken for a
        # nonexistent file and dropped.
        for dotted_dir_filter in ["ui/v1.0/", "ui/v1.0"]:
          file_filter.get_files_from_git(
            path_filters=[dotted_dir_filter],
            extra_excludes=auditor._safe_list_all_git_excludes,
          )
          self.assertEqual(
            [Path("ui/v1.0/dotted_dir.cc")],
            file_filter.git_files,
            msg=dotted_dir_filter,
          )

        # Scoping to a single existing file.
        file_filter.get_files_from_git(
          path_filters=["chrome/browser/foo.cc"],
          extra_excludes=auditor._safe_list_all_git_excludes,
        )
        self.assertEqual([Path("chrome/browser/foo.cc")], file_filter.git_files)

        # Scoping to a deleted/nonexistent file should return [] and still mark
        # FileFilter initialized so get_filtered_files() does not raise.
        deleted_filter = FileFilter()
        deleted_filter.get_files_from_git(
          path_filters=["chrome/browser/deleted_file.cc"],
          extra_excludes=auditor._safe_list_all_git_excludes,
        )
        self.assertEqual([], deleted_filter.git_files)
        self.assertEqual([], deleted_filter.get_filtered_files([".cc"], {}, ""))

        # Results must not depend on the caller's cwd: `git ls-files` lists
        # paths relative to (and only below) the current directory when run
        # from inside the worktree, so the listing must always run from
        # SRC_DIR. Regression test for running the auditor from a subdirectory.
        original_cwd = os.getcwd()
        os.chdir(src_path / "chrome" / "browser")
        try:
          subdir_filter = FileFilter()
          subdir_filter.get_files_from_git(
            extra_excludes=auditor._safe_list_all_git_excludes
          )
          self.assertCountEqual(
            [
              Path(".gitignore"),
              Path(".gitmodules"),
              Path("chrome/.gitignore"),
              Path("chrome/browser/foo.cc"),
              Path("chrome/browser/UPPERCASE_TEST.cc"),
              Path("ui/v1.0/dotted_dir.cc"),
            ],
            subdir_filter.git_files,
          )
          subdir_filter.get_files_from_git(
            path_filters=["chrome/browser/foo.cc"],
            extra_excludes=auditor._safe_list_all_git_excludes,
          )
          self.assertEqual(
            [Path("chrome/browser/foo.cc")], subdir_filter.git_files
          )
        finally:
          os.chdir(original_cwd)

        # An empty .gitmodules (git config exits with 1 = "no matches") is not
        # an error; it just contributes no excludes.
        gitmodules_path = src_path / ".gitmodules"
        gitmodules_path.write_text("", encoding="utf-8")
        self.assertEqual(
          ["/tools/"], file_filter._build_worktree_excludes("git", ["/tools/"])
        )

        # A malformed .gitmodules must fail loudly rather than silently
        # dropping the submodule excludes (which would make the listing
        # include every file of every submodule).
        gitmodules_path.write_text(
          '[submodule "third_party/submod"\n\tpath = third_party/submod\n',
          encoding="utf-8",
        )
        with self.assertRaisesRegex(RuntimeError, "submodule paths"):
          file_filter._build_worktree_excludes("git")

  def test_header_annotations_error(self):
    """Check that header files are rejected during deserialization."""
    annotation = extractor.Annotation(
      language=extractor.CPP_LANGUAGE,
      file_path=Path("chrome/browser/foobar.h"),
      line_number=42,
      type_name=extractor.AnnotationType.COMPLETE,
      unique_id="test_header_id",
      text='sender: "foobar"',
    )
    errors = Annotation().deserialize(annotation)
    self.assertEqual(1, len(errors))
    self.assertEqual(ErrorType.HEADER_ANNOTATION, errors[0].type)
    self.assertTrue("not header files" in str(errors[0]))

  def _run_extractor_on_files(
    self, file_paths: List[Path]
  ) -> List[extractor.Annotation]:
    """Runs Auditor.run_extractor() on file_paths."""
    with tempfile.TemporaryDirectory() as tmpdir:
      git_list_path = Path(tmpdir) / "git_list.txt"
      git_list_path.write_text(
        "".join(f"{p}\n" for p in file_paths), encoding="utf-8"
      )
      auditor = Auditor(get_current_platform())
      auditor.file_filter.git_file_for_testing = git_list_path
      return auditor.run_extractor(Path(tmpdir), [], skip_compdb=True)

  def test_run_extractor_parallelism(self):
    """Check that run_extractor() returns the annotations of all files, in
    order, when the files are split into several chunks for worker
    processes."""
    sample_files = [
      TEST_DATA_DIR / "test_sample_annotations.cc",
      TEST_DATA_DIR / "valid_file.cc",
      TEST_DATA_DIR / "objective_cpp.mm",
    ]
    # Enough files for several chunks.
    num_files = 2 * EXTRACTOR_CHUNK_SIZE + 20
    file_paths = [sample_files[i % len(sample_files)] for i in range(num_files)]

    expected = []
    for path in file_paths:
      for annotation in extractor.extract_annotations(
        path, path.read_text(encoding="utf-8")
      ):
        expected.append(
          (annotation.file_path, annotation.line_number, annotation.unique_id)
        )
    self.assertTrue(expected)

    annotations = self._run_extractor_on_files(file_paths)
    self.assertEqual(
      expected,
      [(a.file_path, a.line_number, a.unique_id) for a in annotations],
    )

  def test_run_extractor_parse_error(self):
    """Check that a parsing error in one of the files, which are parsed in
    worker processes, is raised by run_extractor() as-is: AuditorUI's caller
    relies on its type."""
    with tempfile.TemporaryDirectory() as tmpdir:
      good_path = Path(tmpdir) / "good.cc"
      good_path.write_text("int main() { return 0; }\n", encoding="utf-8")
      bad_path = Path(tmpdir) / "bad.cc"
      bad_path.write_text(
        'auto tag = net::DefineNetworkTrafficAnnotation("id", 12345 oops;\n',
        encoding="utf-8",
      )
      # Enough files for several chunks, with the bad one last.
      num_good_files = 2 * EXTRACTOR_CHUNK_SIZE + 19
      file_paths = [good_path] * num_good_files + [bad_path]

      with self.assertRaisesRegex(
        extractor.SourceCodeParsingError, r"bad\.cc:1"
      ):
        self._run_extractor_on_files(file_paths)

  def test_check_annotations_cli_length_threshold(self):
    """Check that long file-path lists trigger a full run ([]), staying below
    Windows cmd.exe's 8191-character command-line limit."""
    sys.path.insert(0, str(SCRIPT_DIR.parent))
    try:
      import check_annotations

      with mock.patch.object(
        check_annotations, "NetworkTrafficAnnotationTools"
      ) as mock_tools_cls:
        checker = check_annotations.NetworkTrafficAnnotationChecker(
          build_path="out/Debug"
        )
        # 10 short paths (~180 chars total) -> partial run returns file_paths.
        short_paths = [f"chrome/foo_{i}.java" for i in range(10)]
        mock_tools_cls.return_value.GetModifiedFiles.return_value = short_paths
        self.assertEqual(short_paths, checker.GetFilePaths(False))

        # 60 long Java paths (< 100 files, but > 6000 chars total) -> full run ([]).
        long_paths = [
          f"chrome/browser/ui/android/toolbar/java/src/org/chromium/chrome/browser/toolbar/SomeVeryLongClassName_{i:02d}Test.java"
          for i in range(60)
        ]
        mock_tools_cls.return_value.GetModifiedFiles.return_value = long_paths
        self.assertEqual([], checker.GetFilePaths(False))
    finally:
      sys.path.pop(0)

  def test_uses_in_tree_protobuf(self):
    """Verify google.protobuf and its submodules are loaded from
    //third_party/protobuf/python rather than the root //vpython.toml wheel."""
    from google.protobuf.internal import api_implementation

    expected_dir = (SRC_DIR / "third_party" / "protobuf" / "python").resolve()
    required_modules = (
      "google.protobuf",
      "google.protobuf.text_format",
      "google.protobuf.descriptor",
      "google.protobuf.message",
      "google.protobuf.runtime_version",
    )
    for mod_name in required_modules:
      self.assertIn(mod_name, sys.modules)
    for mod_name, mod in sys.modules.items():
      if mod_name == "google.protobuf" or mod_name.startswith(
        "google.protobuf."
      ):
        mod_file = getattr(mod, "__file__", None)
        self.assertIsNotNone(
          mod_file, f"Expected {mod_name} to be a file-backed in-tree module"
        )
        resolved = Path(mod_file).resolve()
        self.assertTrue(
          resolved.is_relative_to(expected_dir),
          f"Expected {mod_name} under {expected_dir}, got {resolved}",
        )
    self.assertNotIn("google._upb", sys.modules)
    self.assertEqual(api_implementation.Type(), "python")
    self.assertTrue(sys.dont_write_bytecode)


if __name__ == "__main__":
  unittest.main()

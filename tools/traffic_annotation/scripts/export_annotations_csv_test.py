#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Unit tests for export_annotations_csv.py."""

import csv
from pathlib import Path
import sys
import tempfile
import unittest

SCRIPT_DIR = Path(__file__).resolve().parent
SRC_DIR = SCRIPT_DIR.parent.parent.parent
TEST_BUILD_PATH = SCRIPT_DIR / "test_data/out/Debug"
sys.path.insert(0, str(SCRIPT_DIR))

import export_annotations_csv


class _StaleDescriptor:
  fields_by_name = {}


class _StaleSemantics:
  DESCRIPTOR = _StaleDescriptor()


class ExportAnnotationsCsvTest(unittest.TestCase):
  @classmethod
  def setUpClass(cls):
    cls.traffic_annotation_pb2 = (
      export_annotations_csv.import_traffic_annotation_proto(
        SRC_DIR, build_path=TEST_BUILD_PATH
      )
    )

  def test_import_traffic_annotation_proto_missing_explicit_build_path(self):
    with tempfile.TemporaryDirectory() as tmp_dir:
      with self.assertRaises(FileNotFoundError):
        export_annotations_csv.import_traffic_annotation_proto(
          SRC_DIR, build_path=Path(tmp_dir)
        )

  def test_format_destination(self):
    proto = self.traffic_annotation_pb2.NetworkTrafficAnnotation()
    Destination = proto.TrafficSemantics.Destination

    proto.semantics.destination = Destination.GOOGLE_OWNED_SERVICE
    self.assertEqual(
      "Google",
      export_annotations_csv.format_destination(
        proto.semantics, self.traffic_annotation_pb2
      ),
    )

    proto.semantics.destination = Destination.WEBSITE
    self.assertEqual(
      "Website",
      export_annotations_csv.format_destination(
        proto.semantics, self.traffic_annotation_pb2
      ),
    )

    proto.semantics.destination = Destination.OTHER
    proto.semantics.destination_other = "Custom Server"
    self.assertEqual(
      "Other: Custom Server",
      export_annotations_csv.format_destination(
        proto.semantics, self.traffic_annotation_pb2
      ),
    )

  def test_format_cookies_allowed(self):
    proto = self.traffic_annotation_pb2.NetworkTrafficAnnotation()
    CookiesAllowed = proto.TrafficPolicy.CookiesAllowed

    proto.policy.cookies_allowed = CookiesAllowed.YES
    self.assertEqual(
      "Yes",
      export_annotations_csv.format_cookies_allowed(
        proto.policy, self.traffic_annotation_pb2
      ),
    )

    proto.policy.cookies_allowed = CookiesAllowed.NO
    self.assertEqual(
      "No",
      export_annotations_csv.format_cookies_allowed(
        proto.policy, self.traffic_annotation_pb2
      ),
    )

  def test_format_policy(self):
    proto = self.traffic_annotation_pb2.NetworkTrafficAnnotation()
    proto.policy.policy_exception_justification = "Not implemented."
    self.assertEqual(
      "Not implemented.", export_annotations_csv.format_policy(proto.policy)
    )

  def test_extract_api_identifier_fields(self):
    # Unset fields return api_identifier="false" and blank detail columns.
    proto = self.traffic_annotation_pb2.NetworkTrafficAnnotation()
    self.assertEqual(
      {
        "api_identifier": "false",
        "service_name": "",
        "legacy_api_url": "",
        "static_content": "",
      },
      export_annotations_csv.extract_api_identifier_fields(proto.semantics),
    )

    # api_service_name via protobuf.
    proto.semantics.api_service_name = "cloudpolicy.googleapis.com"
    self.assertEqual(
      {
        "api_identifier": "true",
        "service_name": "cloudpolicy.googleapis.com",
        "legacy_api_url": "",
        "static_content": "",
      },
      export_annotations_csv.extract_api_identifier_fields(proto.semantics),
    )

    # legacy_api_url via protobuf.
    proto = self.traffic_annotation_pb2.NetworkTrafficAnnotation()
    proto.semantics.legacy_api_url = "https://clients4.google.com/chrome-sync"
    self.assertEqual(
      {
        "api_identifier": "true",
        "service_name": "",
        "legacy_api_url": "https://clients4.google.com/chrome-sync",
        "static_content": "",
      },
      export_annotations_csv.extract_api_identifier_fields(proto.semantics),
    )

    # static_content: true via protobuf.
    proto = self.traffic_annotation_pb2.NetworkTrafficAnnotation()
    proto.semantics.static_content = True
    self.assertEqual(
      {
        "api_identifier": "true",
        "service_name": "",
        "legacy_api_url": "",
        "static_content": "true",
      },
      export_annotations_csv.extract_api_identifier_fields(proto.semantics),
    )

    # static_content: false stays blank and does not count as set.
    proto = self.traffic_annotation_pb2.NetworkTrafficAnnotation()
    proto.semantics.static_content = False
    self.assertEqual(
      {
        "api_identifier": "false",
        "service_name": "",
        "legacy_api_url": "",
        "static_content": "",
      },
      export_annotations_csv.extract_api_identifier_fields(proto.semantics),
    )

  def test_extract_api_identifier_fields_stale_proto_fallback(self):
    # Ignores strings, comments, nested blocks, and policy block.
    raw_text = """
      semantics {
        sender: "Test"
        description: "Mentions static_content: true "
                     "and api_service_name: \\"x\\""
        # legacy_api_url: "https://commented.example.com"
        internal {
          contacts {
            email: "test@example.com"
          }
        }
        static_content: true
      }
      policy {
        setting: "static_content: false"
      }
    """
    self.assertEqual(
      {
        "api_identifier": "true",
        "service_name": "",
        "legacy_api_url": "",
        "static_content": "true",
      },
      export_annotations_csv.extract_api_identifier_fields(
        _StaleSemantics(), raw_text
      ),
    )

    # static_content: false maps to blank.
    self.assertEqual(
      {
        "api_identifier": "false",
        "service_name": "",
        "legacy_api_url": "",
        "static_content": "",
      },
      export_annotations_csv.extract_api_identifier_fields(
        _StaleSemantics(), "semantics { static_content: false }"
      ),
    )

    # Adjacent string literals concatenate for api_service_name.
    self.assertEqual(
      {
        "api_identifier": "true",
        "service_name": "pubsub.googleapis.com",
        "legacy_api_url": "",
        "static_content": "",
      },
      export_annotations_csv.extract_api_identifier_fields(
        _StaleSemantics(),
        'semantics { api_service_name: "pubsub." "googleapis.com" }',
      ),
    )

    # legacy_api_url via fallback.
    self.assertEqual(
      {
        "api_identifier": "true",
        "service_name": "",
        "legacy_api_url": "https://clients4.google.com/chrome-sync",
        "static_content": "",
      },
      export_annotations_csv.extract_api_identifier_fields(
        _StaleSemantics(),
        'semantics { legacy_api_url: "https://clients4.google.com/chrome-sync" }',
      ),
    )

  def test_export_traffic_annotations_to_csv(self):
    with tempfile.TemporaryDirectory() as tmp_dir:
      tmp_path = Path(tmp_dir)
      test_src_dir = tmp_path / "src"
      test_src_dir.mkdir()

      # Create a dummy source file with annotations covering api_identifier.
      source_rel = "net/test_traffic.cc"
      source_file = test_src_dir / source_rel
      source_file.parent.mkdir(parents=True)
      source_file.write_text(
        """
          // Sample source file.
          net::DefineNetworkTrafficAnnotation("test_feature", R"(
            semantics {
              sender: "Test Sender"
              description: "Test Description"
              trigger: "On startup"
              data: "None"
              destination: GOOGLE_OWNED_SERVICE
            }
            policy {
              cookies_allowed: NO
              setting: "Cannot be disabled"
              policy_exception_justification: "Test policy justification"
            }
            comments: "No comments"
          )");
          net::DefineNetworkTrafficAnnotation("test_api_service", R"(
            semantics {
              sender: "API Service Sender"
              description: "Uses api_service_name"
              trigger: "On demand"
              data: "None"
              destination: GOOGLE_OWNED_SERVICE
              api_service_name: "pubsub.googleapis.com"
            }
            policy {
              cookies_allowed: NO
              setting: "Cannot be disabled"
              policy_exception_justification: "Test policy justification"
            }
          )");
          net::DefineNetworkTrafficAnnotation("test_legacy_url", R"(
            semantics {
              sender: "Legacy URL Sender"
              description: "Uses legacy_api_url"
              trigger: "On demand"
              data: "None"
              destination: GOOGLE_OWNED_SERVICE
              legacy_api_url: "https://clients4.google.com/chrome-sync"
            }
            policy {
              cookies_allowed: NO
              setting: "Cannot be disabled"
              policy_exception_justification: "Test policy justification"
            }
          )");
          net::DefineNetworkTrafficAnnotation("test_static_content", R"(
            semantics {
              sender: "Static Content Sender"
              description: "Fetches static content"
              trigger: "On demand"
              data: "None"
              destination: GOOGLE_OWNED_SERVICE
              static_content: true
            }
            policy {
              cookies_allowed: NO
              setting: "Cannot be disabled"
              policy_exception_justification: "Test policy justification"
            }
          )");
          net::DefineNetworkTrafficAnnotation("test_mac_only", R"(
            semantics {
              sender: "Mac Only Sender"
              description: "macOS-specific request"
              trigger: "On demand"
              data: "None"
              destination: OTHER
              destination_other: "System proxy"
            }
            policy {
              cookies_allowed: NO
              setting: "Cannot be disabled"
              policy_exception_justification: "Test policy justification"
            }
          )");
          """,
        encoding="utf-8",
      )

      # Create a test annotations.xml file.
      xml_path = tmp_path / "annotations.xml"
      xml_path.write_text(
        '<?xml version="1.0"?>\n'
        '<annotations>\n'
        f'  <item id="test_feature" added_in_milestone="100" hash_code="12345"'
        f' content_hash_code="67890" os_list="linux,windows"'
        f' file_path="{source_rel}"/>\n'
        f'  <item id="test_api_service" added_in_milestone="150"'
        f' hash_code="22345" content_hash_code="67891" os_list="linux"'
        f' file_path="{source_rel}"/>\n'
        f'  <item id="test_legacy_url" added_in_milestone="150"'
        f' hash_code="32345" content_hash_code="67892" os_list="windows"'
        f' file_path="{source_rel}"/>\n'
        f'  <item id="test_static_content" added_in_milestone="155"'
        f' hash_code="42345" content_hash_code="67893" os_list="android"'
        f' file_path="{source_rel}"/>\n'
        f'  <item id="test_mac_only" added_in_milestone="161"'
        f' hash_code="52345" content_hash_code="67894" os_list="mac"'
        f' file_path="{source_rel}"/>\n'
        '  <item id="test_reserved" added_in_milestone="100" reserved="1"'
        ' os_list="linux"/>\n'
        '  <item id="chromeos_feature" added_in_milestone="100"'
        ' hash_code="11111" content_hash_code="22222" os_list="chromeos"'
        ' file_path="ash/test.cc"/>\n'
        '</annotations>\n',
        encoding="utf-8",
      )

      output_csv = tmp_path / "output.csv"
      ret = export_annotations_csv.export_traffic_annotations_to_csv(
        annotations_xml_path=xml_path,
        output_csv_path=output_csv,
        src_dir=test_src_dir,
        build_path=TEST_BUILD_PATH,
      )
      self.assertEqual(0, ret)
      self.assertTrue(output_csv.exists())

      with open(output_csv, encoding="utf-8") as f:
        reader = csv.DictReader(f)
        fieldnames = reader.fieldnames
        rows = {r["Unique ID"]: r for r in reader}

      self.assertEqual(
        [
          "Unique ID",
          "OS List",
          "Last Update",
          "Sender",
          "Description",
          "Trigger",
          "Data",
          "Destination",
          "Cookies Allowed",
          "Cookies Store",
          "Setting",
          "Chrome Policy",
          "Comments",
          "Source File",
          "API Identifier",
          "Service Name",
          "Legacy API URL",
          "Static Content",
        ],
        fieldnames,
      )

      # ChromeOS-only item should be filtered out; the 6 target items included.
      self.assertEqual(6, len(rows))

      row = rows["test_feature"]
      self.assertEqual("linux,windows", row["OS List"])
      self.assertEqual("Test Sender", row["Sender"])
      self.assertEqual("Test Description", row["Description"])
      self.assertEqual("On startup", row["Trigger"])
      self.assertEqual("None", row["Data"])
      self.assertEqual("Google", row["Destination"])
      self.assertEqual("No", row["Cookies Allowed"])
      self.assertEqual("Cannot be disabled", row["Setting"])
      self.assertEqual("Test policy justification", row["Chrome Policy"])
      self.assertEqual("No comments", row["Comments"])
      self.assertTrue(row["Source File"].startswith("https://cs.chromium.org/"))
      self.assertEqual("false", row["API Identifier"])
      self.assertEqual("", row["Service Name"])
      self.assertEqual("", row["Legacy API URL"])
      self.assertEqual("", row["Static Content"])

      self.assertEqual("true", rows["test_api_service"]["API Identifier"])
      self.assertEqual(
        "pubsub.googleapis.com", rows["test_api_service"]["Service Name"]
      )
      self.assertEqual("", rows["test_api_service"]["Legacy API URL"])
      self.assertEqual("", rows["test_api_service"]["Static Content"])

      self.assertEqual("true", rows["test_legacy_url"]["API Identifier"])
      self.assertEqual("", rows["test_legacy_url"]["Service Name"])
      self.assertEqual(
        "https://clients4.google.com/chrome-sync",
        rows["test_legacy_url"]["Legacy API URL"],
      )
      self.assertEqual("", rows["test_legacy_url"]["Static Content"])

      self.assertEqual("true", rows["test_static_content"]["API Identifier"])
      self.assertEqual("", rows["test_static_content"]["Service Name"])
      self.assertEqual("", rows["test_static_content"]["Legacy API URL"])
      self.assertEqual("true", rows["test_static_content"]["Static Content"])

      self.assertEqual("mac", rows["test_mac_only"]["OS List"])
      self.assertEqual("Mac Only Sender", rows["test_mac_only"]["Sender"])
      self.assertEqual(
        "Other: System proxy", rows["test_mac_only"]["Destination"]
      )
      self.assertEqual("false", rows["test_mac_only"]["API Identifier"])

      # Reserved/unextracted entries keep extracted columns blank.
      self.assertEqual("", rows["test_reserved"]["API Identifier"])
      self.assertEqual("", rows["test_reserved"]["Service Name"])
      self.assertEqual("", rows["test_reserved"]["Legacy API URL"])
      self.assertEqual("", rows["test_reserved"]["Static Content"])


if __name__ == "__main__":
  unittest.main()

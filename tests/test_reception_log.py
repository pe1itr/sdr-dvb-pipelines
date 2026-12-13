"""Exercise real CSV reading and ADI export with an independent tag parser."""
import base64
import csv
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
HEADER = ["timestamp_utc", "frequency_hz", "service_name", "provider_name", "mode", "tii", "source",
          "symbol_rate_baud", "bandwidth_hz", "fec", "atv_points", "atv_direction", "my_callsign", "my_locator", "rds_pi", "rds_ps", "atv_rx_code",
          "his_callsign", "his_report", "his_serial", "my_report", "my_serial", "his_locator", "contest_edition", "atv_tx_code", "my_email"]


def read_adif(path):
    text = Path(path).read_text(encoding="ascii")
    pos = text.index("<")
    records, record = [], {}
    while pos < len(text):
        if text[pos].isspace():
            pos += 1
            continue
        match = re.match(r"<([A-Z0-9_]+)(?::(\d+))?>", text[pos:])
        if not match:
            raise AssertionError(f"Malformed ADI at {pos}: {text[pos:pos+50]!r}")
        name, length = match.groups()
        pos += len(match.group())
        if name == "EOH":
            assert record["PROGRAMID"] == "LINRADDVB"
            record = {}
        elif name == "EOR":
            records.append(record)
            record = {}
        else:
            assert length is not None
            length = int(length)
            record[name] = text[pos:pos+length]
            assert len(record[name]) == length
            pos += length
    assert not record
    return records


class ReceptionLogTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        cls.probe = Path(cls.build.name, "probe")
        flags = shlex.split(subprocess.check_output(
            ["pkg-config", "--cflags", "--libs", "gio-2.0"], text=True))
        subprocess.run(shlex.split(os.environ.get("CC", "cc")) + ["-std=c11",
            str(ROOT / "tests/reception_log_probe.c"), "-o", str(cls.probe)] + flags + ["-lm"], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.log = Path(self.tmp.name, "log.csv")
        self.out = Path(self.tmp.name, "export.adi")

    def write(self, rows):
        with self.log.open("w", newline="", encoding="utf-8") as f:
            writer = csv.writer(f)
            writer.writerow(HEADER)
            writer.writerows(row + [""] * (len(HEADER) - len(row)) for row in rows)

    def run_export(self, ok=True):
        result = subprocess.run([self.probe, self.log, self.out], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0 if ok else 1, result.stderr)
        return result

    def test_utc_units_names_and_lengths(self):
        service = 'Télé, "TV" <EOR> 日本'
        provider = "Provider\nTwo"
        self.write([["2026-11-06T23:59:58.123456+01:00", "436125000", service,
                     provider, "DVB-T2", "", "file", "", "8000000", "3/5"]])
        self.run_export()
        row, = read_adif(self.out)
        self.assertEqual(row["QSO_DATE"], "20261106")
        self.assertEqual(row["TIME_ON"], "225958")
        self.assertEqual(row["FREQ"], "436.125000")
        self.assertEqual(row["FREQ_RX"], "436.125000")
        self.assertEqual(row["MODE"], "ATV")
        self.assertEqual(row["SWL"], "Y")
        self.assertEqual(row["APP_LINRADDVB_MODE"], "DVB-T2")
        self.assertEqual(row["APP_LINRADDVB_SOURCE"], "file")
        self.assertNotIn("CALL", row)
        self.assertNotIn("SUBMODE", row)
        self.assertNotIn("APP_LINRADDVB_TII", row)
        self.assertIn("BW (Hz): 8000000; FEC: 3/5", row["COMMENT"])
        self.assertNotIn("APP_LINRADDVB_FEC", row)
        self.assertNotIn("APP_LINRADDVB_BANDWIDTH", row)
        self.assertNotIn("APP_VERON_ATV_POINTS", row)
        self.assertNotIn("APP_VERON_ATV_DIRECTION", row)
        for field, original in [("SERVICE", service), ("PROVIDER", provider)]:
            self.assertEqual(base64.b64decode(row[f"APP_LINRADDVB_{field}_UTF8_B64"]).decode(), original)

    def test_tii_preserved_without_inventing_a_standard_mode(self):
        self.write([["2026-11-06T12:00:00Z", "227360000", "Service", "Provider", "DAB+", "12:03; 21:07", "rtlsdr"]])
        self.run_export()
        row, = read_adif(self.out)
        self.assertEqual(row["APP_LINRADDVB_TII"], "12:03; 21:07")
        self.assertEqual(row["APP_LINRADDVB_MODE"], "DAB+")
        self.assertNotIn("MODE", row)

    def test_contestrobot_extra_fields_and_symbol_rate_comment(self):
        self.write([["2026-11-06T12:00:00Z", "437000000", "S", "P", "DVB-S2", "", "b210",
                     "125000", "", "1/2", "1234", "ONE-WAY"]])
        self.run_export()
        row, = read_adif(self.out)
        self.assertEqual(row["APP_VERON_ATV_POINTS"], "1234")
        self.assertEqual(row["APP_VERON_ATV_DIRECTION"], "ONE-WAY")
        self.assertIn("SR (baud): 125000; BW (Hz): ; FEC: 1/2", row["COMMENT"])
        self.assertNotIn("APP_LINRADDVB_SYMBOL_RATE_BAUD", row)

    def test_atv_code_requires_four_ascii_digits(self):
        reception = ["2026-11-06T12:00:00Z", "437000000", "S", "P", "DVB-S"] + [""] * 11
        for code in ["0000", "0123", "123", "00001", "12X4", "１２３４"]:
            with self.subTest(code=code):
                self.write([reception + [code]])
                valid = code in ("0000", "0123")
                self.run_export(valid)
                if valid:
                    self.assertEqual(read_adif(self.out)[0]["SRX_STRING"], code)

    def test_serial_per_edition_and_band(self):
        def append(time, hz, serial, ok=True, edition="first"):
            incoming = Path(self.tmp.name, "incoming.csv")
            with incoming.open("w", newline="") as f:
                writer = csv.DictWriter(f, HEADER)
                writer.writeheader()
                writer.writerow(dict(timestamp_utc=time, frequency_hz=hz, source="manual",
                                     mode="DVB-S", contest_edition=edition, his_serial="999", my_serial=serial, his_locator="JO21AA"))
            before = self.log.read_bytes() if self.log.exists() else None
            result = subprocess.run([self.probe, "--append-row", self.log, incoming], capture_output=True)
            self.assertEqual(result.returncode, 0 if ok else 1, result.stderr)
            if not ok:
                self.assertEqual(before, self.log.read_bytes())

        append("2026-01-03T22:00:00Z", 432000000, "001")
        append("2026-01-04T00:00:00Z", 1296000000, "001")
        append("2026-01-04T01:00:00Z", 437000000, "001", False)
        append("2026-01-04T01:00:00Z", 437000000, "00017")
        append("2026-01-04T01:00:00Z", 437000000, "002")
        append("2026-01-05T06:59:59Z", 436000000, "001", False)
        append("2026-01-05T07:00:00Z", 436000000, "003")
        append("2026-01-10T12:00:00Z", 437000000, "001", edition="second")
        append("2026-01-10T12:00:00Z", 437000000, "001", edition="")
        self.run_export()
        self.assertIn("00017", [row["STX"] for row in read_adif(self.out)])

    def test_contest_export_snapshots_and_workbook_score(self):
        with self.log.open("w", newline="") as f:
            writer = csv.DictWriter(f, HEADER)
            writer.writeheader()
            writer.writerow(dict(timestamp_utc="2026-12-13T10:00:00Z", frequency_hz="437000000",
                                 mode="AVM", contest_edition="robot-123", atv_tx_code="0123",
                                 my_callsign="pa0test/p", his_callsign="pa0abc", my_locator="jo21aa00aa",
                                 his_locator="jo21aa00aa", his_report="B5", my_report="B0",
                                 my_email="Me@example.org", my_serial="001", his_serial="002"))
        self.run_export()
        row, = read_adif(self.out)
        for key, expected in dict(CONTEST_ID="VERON_ATV", BAND="70cm", STX_STRING="0123",
                                  STX="001", SRX="002", OPERATOR="PA0TEST/P", CALL="PA0ABC",
                                  EMAIL="Me@example.org", MODE="ATV", MY_GRIDSQUARE="JO21AA00",
                                  MY_GRIDSQUARE_EXT="AA", GRIDSQUARE_EXT="AA", DISTANCE="5",
                                  APP_VERON_ATV_POINTS="5", APP_VERON_ATV_DIRECTION="ONE-WAY",
                                  PROP_MODE="TR").items():
            self.assertEqual(row[key], expected, key)
        self.assertNotIn("SWL", row)
        self.assertNotIn("SRX_STRING", row)
        self.assertIn("<PROGRAMVERSION:4>test", self.out.read_text())

    def test_station_append_and_export(self):
        for call, locator in [("PE1ITR/P", "JO21QK"), ("PA0NEW", "JO22AA12"), ("", "")]:
            subprocess.run([self.probe, "--append", self.log, call, locator], check=True)
        self.run_export()
        first, second, empty = read_adif(self.out)
        self.assertEqual(first["STATION_CALLSIGN"], "PE1ITR/P")
        self.assertEqual(first["MY_GRIDSQUARE"], "JO21QK")
        self.assertEqual(second["STATION_CALLSIGN"], "PA0NEW")
        self.assertEqual(second["MY_GRIDSQUARE"], "JO22AA12")
        self.assertNotIn("CALL", first)
        self.assertNotIn("GRIDSQUARE", first)
        self.assertNotIn("STATION_CALLSIGN", empty)
        self.assertNotIn("MY_GRIDSQUARE", empty)

    def test_legacy_log_upgrade_preserves_records(self):
        original = ["2026-11-06T12:00:00Z", "437000000", 'Old, "TV" é', "P\nTwo",
                    "DVB-S", "", "b210", "125000", "", "1/2", "", ""]
        with self.log.open("w", newline="", encoding="utf-8") as f:
            writer = csv.writer(f)
            writer.writerow(HEADER[:12])
            writer.writerow(original)
        before = self.log.read_bytes()
        self.run_export()
        self.assertNotIn("STATION_CALLSIGN", read_adif(self.out)[0])
        self.assertEqual(self.log.read_bytes(), before)
        subprocess.run([self.probe, "--append", self.log, "PE1ITR", "JO21QK"], check=True)
        with self.log.open(newline="", encoding="utf-8") as f:
            header, old, new = list(csv.reader(f))
        self.assertEqual(header, HEADER)
        self.assertEqual(old, original + [""] * (len(HEADER) - len(original)))
        self.assertEqual(new[12:14], ["PE1ITR", "JO21QK"])
        self.run_export()
        self.assertEqual(len(read_adif(self.out)), 2)

    def test_upgrade_preserves_existing_contestcode(self):
        original = ["2026-11-06T12:00:00Z", "437000000", "S", "P", "DVB-S"] + [""] * 11 + ["0042"]
        with self.log.open("w", newline="") as f:
            writer = csv.writer(f)
            writer.writerow(HEADER[:17])
            writer.writerow(original)
        subprocess.run([self.probe, "--append", self.log, "", ""], check=True)
        with self.log.open(newline="") as f:
            header, old, new = csv.reader(f)
        self.assertEqual(header, HEADER)
        self.assertEqual(old, original + [""] * (len(HEADER)-len(original)))

    def test_previous_header_and_wbfm_export(self):
        with self.log.open("w", newline="") as f:
            writer = csv.writer(f)
            writer.writerow(HEADER[:14])
            writer.writerow(["2026-11-06T12:00:00Z", "88600000", "", "", "WBFM"] +
                            [""] * 7 + ["PE1ITR", "JO21QK"])
        self.run_export()
        self.assertEqual(read_adif(self.out)[0]["MY_GRIDSQUARE"], "JO21QK")
        self.write([["2026-11-06T12:00:00Z", "88600000", "", "", "WBFM"] +
                    [""] * 9 + ["0823", "Café····"]])
        self.run_export()
        row, = read_adif(self.out)
        self.assertEqual(row["APP_LINRADDVB_RDS_PI"], "0823")
        self.assertEqual(base64.b64decode(row["APP_LINRADDVB_RDS_PS_UTF8_B64"]).decode(), "Café····")

    def test_invalid_station_does_not_modify_log(self):
        self.write([["2026-11-06T12:00:00Z", "437000000", "S", "P", "DVB-S", "", "b210"]])
        before = self.log.read_bytes()
        for call, locator in [("PE1 ITR", "JO21QK"), ("PE1ITR", "ZZ21QK"),
                              ("PE1ITR", "JO2"), ("PE1ITR", "JO21ZZ"), ("é", "JO21")]:
            result = subprocess.run([self.probe, "--append", self.log, call, locator], capture_output=True)
            self.assertEqual(result.returncode, 1)
            self.assertEqual(self.log.read_bytes(), before)

    def test_invalid_csv_or_values_do_not_replace_export(self):
        self.out.write_text("previous export")
        for frequency, timestamp in [("NaN", "2026-11-06T12:00:00Z"),
                                     ("0", "2026-11-06T12:00:00Z"),
                                     ("123", "not a time")]:
            self.write([[timestamp, frequency, "S", "P", "DVB-S", "", "b210"]])
            self.run_export(False)
            self.assertEqual(self.out.read_text(), "previous export")
        for broken in [b'"unterminated', b'1,2,3\r\n', b'"a"x,2,3,4,5,6,7\r\n']:
            self.log.write_bytes((",".join(HEADER)+"\r\n").encode()+broken)
            self.run_export(False)
            self.assertEqual(self.out.read_text(), "previous export")

    def test_export_cannot_overwrite_log_or_its_alias(self):
        self.write([["2026-11-06T12:00:00Z", "437000000", "S", "P", "DVB-S", "", "b210"]])
        original = self.log.read_bytes()
        for alias in ["same", "symlink", "hardlink"]:
            self.out = self.log if alias == "same" else Path(self.tmp.name, alias)
            if alias == "symlink":
                self.out.symlink_to(self.log)
            elif alias == "hardlink":
                os.link(self.log, self.out)
            self.run_export(False)
            self.assertEqual(self.log.read_bytes(), original)

    def test_edit_replaces_one_record_and_rejects_stale_data(self):
        rows = [["2026-11-06T12:00:00Z", "437000000", "First", "P", "DVB-S", "", "b210"],
                ["2026-11-06T13:00:00Z", "570000000", "Second", "Q", "DVB-T2", "", "b210"]]
        self.write(rows)
        original = self.log.read_bytes()
        replacement = Path(self.tmp.name, "replacement.csv")
        with replacement.open("w", newline="") as f:
            writer = csv.writer(f)
            writer.writerow(HEADER)
            writer.writerow(rows[1][:2] + ['Updated, "TV" é', "Provider\nTwo"] + rows[1][4:] +
                            ["", "8000000", "2/3", "321", "ONE-WAY", "PE1ITR", "JO21QK", "", "", "0042",
                             "PA0ABC/P", "B4", "007", "B5", "001", "JO21AA", "", "", ""])
        failed = subprocess.run([self.probe, "--stale-edit", self.log, "1", replacement], capture_output=True)
        self.assertEqual(failed.returncode, 1)
        self.assertEqual(self.log.read_bytes(), original)
        subprocess.run([self.probe, "--edit", self.log, "1", replacement], check=True)
        with self.log.open(newline="") as f:
            edited = list(csv.DictReader(f))
        self.assertEqual(len(edited), 2)
        self.assertEqual(edited[0]["service_name"], "First")
        self.assertEqual(edited[1]["service_name"], 'Updated, "TV" é')
        self.assertEqual(edited[1]["provider_name"], "Provider\nTwo")
        self.assertEqual(edited[1]["atv_points"], "321")
        self.assertEqual(edited[1]["atv_rx_code"], "0042")
        self.run_export()
        contest = read_adif(self.out)[1]
        self.assertEqual(contest["GRIDSQUARE"], "JO21AA")
        self.assertEqual([contest[k] for k in ("CALL", "RST_RCVD", "SRX", "RST_SENT", "STX")],
                         ["PA0ABC/P", "B4", "007", "B5", "001"])
        self.assertEqual(contest["SRX_STRING"], "0042")
        self.assertEqual(read_adif(self.out)[1]["APP_VERON_ATV_POINTS"], "321")
        self.assertEqual(read_adif(self.out)[1]["STATION_CALLSIGN"], "PE1ITR")


if __name__ == "__main__":
    unittest.main(verbosity=2)

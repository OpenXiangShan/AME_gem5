#!/usr/bin/env python3
# Copyright (c) 2026 BOSC & ICT, CAS. SPDX-License-Identifier: BSD-3-Clause
"""Run the AME parameter manifest with isolated logs and strict assertions.

A configuration boots once and emits all allocated behavior groups. Negative
configuration tests and lifecycle operations use separate gem5 processes.
The existing default operator suite is deliberately not run here.
"""

import argparse
import configparser
import json
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
PARAMETERS = ("ame-nlen", "ame-uds", "ame-num-m-regs", "ame-num-acc-regs")
FIELDS = tuple(parameter.replace("-", "_") for parameter in PARAMETERS)
ACC_OPS = {
    "asettyp",
    "agettyp",
    "mmulacc.2d",
    "mmulaccneg.2d",
    "mmulatacc.2d",
    "mmulataccneg.2d",
    "mmulbtacc.2d",
    "mmulbtaccneg.2d",
    "mzero.2d.acc",
    "mmov.a.m",
    "mmov.m.a",
}


def config_flags(config):
    return [
        item
        for name, value in zip(PARAMETERS, config)
        for item in ("--" + name, str(value))
    ]


def parse_report(path, expected_groups, acc_count=None):
    if not path.is_file():
        raise AssertionError(f"guest did not write report {path}")
    text = path.read_text()
    if "FAIL" in text:
        raise AssertionError("guest report contains a failed assertion")
    result = re.search(r"^RESULT assertions=(\d+) failures=(\d+)$", text, re.M)
    if not result or int(result[1]) == 0 or int(result[2]) != 0:
        raise AssertionError("guest report lacks a successful nonempty result")
    groups = re.findall(r"^CASE (\S+) PASS assertions=\d+$", text, re.M)
    if set(groups) != set(expected_groups) or len(groups) != len(
        expected_groups
    ):
        raise AssertionError(f"unexpected guest groups: {groups}")
    subcases = []
    if acc_count is not None:
        for selector, op, outcome in re.findall(
            r"^SUBCASE acc-decode selector=(\d+) op=(\S+) "
            r"expected=(success|Illegal|UN) PASS$",
            text,
            re.M,
        ):
            subcases.append(
                {"selector": int(selector), "op": op, "expected": outcome}
            )
        actual = {(case["selector"], case["op"]) for case in subcases}
        expected = {
            (selector, op)
            for selector in (acc_count - 1, acc_count, 31)
            for op in ACC_OPS
        }
        if actual != expected or len(subcases) != len(expected):
            raise AssertionError(
                "ACC decoder branch/selector coverage incomplete"
            )
    return {
        "assertions": int(result[1]),
        "groups": groups,
        "acc_decode_subcases": subcases,
    }


class Suite:
    def __init__(self, args, manifest):
        self.args = args
        self.manifest = manifest
        self.directory = Path(
            tempfile.mkdtemp(
                prefix=args.suite + "-", dir=HERE / "build" / "runs"
            )
        )
        self.results = []
        self.binary = (HERE / "build/target/test_arch_params").resolve()

    def command(
        self,
        directory,
        config,
        mode="behavior",
        *,
        lifecycle=None,
        flags=None,
        guest_report=None,
        defaults=False,
    ):
        report = guest_report or directory / "guest.txt"
        guest = [str(self.binary), str(report), *map(str, config), mode]
        script = (
            HERE / "lifecycle.py"
            if lifecycle
            else HERE.parent / "ame_config.py"
        )
        command = [
            str(self.args.gem5),
            "-d",
            str(directory / "m5out"),
            str(script),
            "--cmd",
            shlex.join(guest),
        ]
        if not defaults:
            command.extend(config_flags(config))
        if lifecycle:
            command.extend(("--mode", lifecycle))
        if flags:
            command.extend(flags)
        return command, report

    def run(
        self,
        case_id,
        make_command,
        *,
        success=True,
        diagnostic=None,
        report_groups=None,
        acc_count=None,
        required=(),
        forbidden=(),
        report_path=None,
    ):
        directory = self.directory / case_id
        directory.mkdir()
        record = {"id": case_id, "status": "FAIL", "directory": str(directory)}
        start = time.monotonic()
        try:
            command, generated_report = make_command(directory)
            guest_report = report_path or generated_report
            # A restored guest retains its original argv; remove the source
            # report before every restore to rule out accepting stale output.
            if guest_report and guest_report.exists():
                guest_report.unlink()
            record["command"] = command
            (directory / "command.json").write_text(
                json.dumps(command, indent=2)
            )
            completed = subprocess.run(
                command,
                cwd=ROOT,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                timeout=self.args.timeout,
                check=False,
                text=True,
                errors="replace",
            )
            text = completed.stdout
            (directory / "gem5.log").write_text(text)
            record["returncode"] = completed.returncode
            if success != (completed.returncode == 0):
                raise AssertionError(
                    f"unexpected exit {completed.returncode}; expected "
                    + ("success" if success else "configuration rejection")
                )
            if diagnostic and diagnostic not in text:
                raise AssertionError(f"missing diagnostic: {diagnostic}")
            for marker in required:
                if marker not in text:
                    raise AssertionError(
                        f"missing completion marker: {marker}"
                    )
            for marker in forbidden:
                if marker in text:
                    raise AssertionError(
                        f"forbidden completion marker: {marker}"
                    )
            if report_groups is not None:
                record.update(
                    parse_report(guest_report, report_groups, acc_count)
                )
                shutil.copyfile(guest_report, directory / "verified-guest.txt")
            record["status"] = "PASS"
        except subprocess.TimeoutExpired as error:
            output = error.stdout or b""
            if isinstance(output, bytes):
                output = output.decode(errors="replace")
            (directory / "gem5.log").write_text(output)
            record["error"] = f"timeout after {self.args.timeout} seconds"
        except (OSError, AssertionError, ValueError) as error:
            record["error"] = str(error)
        record["seconds"] = round(time.monotonic() - start, 3)
        self.results.append(record)
        print(
            f"[{record['status']}] {case_id} " + record.get("error", ""),
            flush=True,
        )
        self.write_results()
        return record["status"] == "PASS"

    def write_results(self):
        result = {
            "suite": self.args.suite,
            "manifest": str(HERE / "cases.json"),
            "passed": sum(case["status"] == "PASS" for case in self.results),
            "failed": sum(case["status"] != "PASS" for case in self.results),
            "results": self.results,
        }
        (self.directory / "results.json").write_text(
            json.dumps(result, indent=2)
        )

    def behavior(self):
        groups = [group["id"] for group in self.manifest["groups"]]
        for name, config in self.manifest["configurations"].items():
            if self.args.configs and name not in self.args.configs:
                continue
            self.run(
                "behavior-" + name,
                lambda directory, config=config, name=name: self.command(
                    directory, config, defaults=name == "D"
                ),
                report_groups=groups,
                acc_count=config[3],
            )
        for negative in self.manifest["python_negative"]:
            flags = [
                item
                for key, value in negative["options"].items()
                for item in ("--" + key, str(value))
            ]
            self.run(
                "python-" + negative["id"],
                lambda directory, flags=flags: self.command(
                    directory,
                    self.manifest["configurations"]["D"],
                    flags=flags,
                ),
                success=False,
                diagnostic=negative["diagnostic"],
                # Distinguish Python's semantic validation from CheckedInt
                # conversion, and require evidence of the rejection layer.
                required=(
                    ("TypeError: Integer param out of bounds", ": _check\n")
                    if negative["id"].endswith("-overflow")
                    else ("ValueError:", ": _validate_ame_parameters\n")
                ),
                forbidden=("RESTORED", "fatal:"),
            )
        cpp_diagnostics = {
            "nlen-zero": "ame_nlen",
            "nlen-nonpower": "ame_nlen",
            "nlen-capacity": "storage capacity",
            "uds-zero": "ame_uds",
            "uds-nonpower": "ame_uds",
            "uds-capacity": "storage capacity",
            "uds-capacity-boundary": "storage capacity",
            "byte-alignment": "integer number of bytes",
            "m-count": "ame_num_m_regs",
            "acc-count": "ame_num_acc_regs",
        }
        for name in self.manifest["cpp_negative"]:
            self.run(
                "cpp-" + name,
                lambda directory, name=name: self.command(
                    directory,
                    self.manifest["configurations"]["D"],
                    lifecycle="cpp-invalid",
                    flags=["--cpp-case", name],
                ),
                success=False,
                diagnostic=cpp_diagnostics[name],
                required=("src/arch/riscv/isa.cc:", "fatal:"),
                forbidden=(
                    "validation accepted",
                    ": _validate_ame_parameters\n",
                ),
            )

    def lifecycle(self):
        configs = self.manifest["configurations"]
        config = configs["S"]
        for mode in ("clear", "reset", "copy"):
            self.run(
                mode,
                lambda directory, mode=mode: self.command(
                    directory, config, lifecycle=mode
                ),
                required=("AME_STATE_PASS " + mode,),
            )
        for change in ("nlen", "uds", "m", "acc"):
            self.run(
                "copy-mismatch-" + change,
                lambda directory, change=change: self.command(
                    directory,
                    config,
                    lifecycle="copy-mismatch",
                    flags=["--change", change],
                ),
                success=False,
                diagnostic="AME state copy configuration mismatch",
                required=("AME_COPY_TARGET_UNCHANGED",),
                forbidden=("AME_COPY_TARGET_CHANGED",),
            )
        self.run(
            "switch",
            lambda directory: self.command(
                directory, config, "switch", lifecycle="switch"
            ),
            required=("AME_SWITCH_PASS",),
        )
        for change in ("nlen", "uds", "m", "acc"):
            self.run(
                "switch-mismatch-" + change,
                lambda directory, change=change: self.command(
                    directory,
                    config,
                    "switch",
                    lifecycle="switch",
                    flags=["--change", change],
                ),
                success=False,
                diagnostic="AME state copy configuration mismatch",
                forbidden=("SWITCHED",),
            )
        for name in ("D", "S"):
            saved = self.directory / ("checkpoint-data-" + name)
            original_report = self.directory / (
                "checkpoint-guest-" + name + ".txt"
            )
            created = self.run(
                "checkpoint-create-" + name,
                lambda directory, name=name: self.command(
                    directory,
                    configs[name],
                    "checkpoint",
                    lifecycle="checkpoint-create",
                    guest_report=original_report,
                    flags=["--checkpoint-dir", str(saved)],
                ),
                required=("AME_CHECKPOINT_CREATED",),
            )
            if not created:
                continue
            self.run(
                "checkpoint-restore-" + name,
                lambda directory, name=name: self.command(
                    directory,
                    configs[name],
                    "checkpoint",
                    lifecycle="restore",
                    guest_report=original_report,
                    flags=["--checkpoint-dir", str(saved)],
                ),
                report_path=original_report,
                report_groups=["lifecycle"],
                required=("RESTORED",),
            )
            if name == "S":
                self.restore_negatives(saved, config, original_report)

        # Save a live CPU without a standby, then add one only on restore.
        # The guest requests a real takeover and verifies state after it.
        saved = self.directory / "checkpoint-data-switch"
        created = self.run(
            "checkpoint-create-for-switch",
            lambda directory: self.command(
                directory,
                config,
                "checkpoint-switch",
                lifecycle="checkpoint-create",
                flags=["--checkpoint-dir", str(saved)],
            ),
            required=("AME_CHECKPOINT_CREATED",),
        )
        if created:
            self.run(
                "checkpoint-restore-new-standby",
                lambda directory: self.command(
                    directory,
                    config,
                    "checkpoint-switch",
                    lifecycle="restore-switch",
                    flags=["--checkpoint-dir", str(saved)],
                ),
                required=("AME_SWITCH_PASS",),
            )

    def restore_negatives(self, saved, config, original_report):
        changed_values = {
            "nlen": (0, 4),
            "uds": (1, 32),
            "m": (2, 16),
            "acc": (3, 8),
        }
        for change, (index, value) in changed_values.items():
            changed = list(config)
            changed[index] = value
            self.run(
                "restore-mismatch-" + change,
                lambda directory, changed=changed: self.command(
                    directory,
                    changed,
                    "checkpoint",
                    lifecycle="restore",
                    guest_report=original_report,
                    flags=["--checkpoint-dir", str(saved)],
                ),
                success=False,
                diagnostic="AME checkpoint configuration mismatch",
                forbidden=("RESTORED",),
                report_path=original_report,
            )
        mutations = [
            "missing-section",
            "missing-version",
            "old-version",
            *["missing-" + field for field in FIELDS],
            "csr-conflict",
            "missing-matrix",
            "short-matrix",
        ]
        for mutation in mutations:
            modified = self.directory / ("checkpoint-" + mutation)
            shutil.copytree(saved, modified)
            mutate_checkpoint(modified / "m5.cpt", mutation)
            diagnostic = {
                "missing-section": "AME checkpoint is missing ISA section",
                "missing-version": "missing ame_reg_layout_version",
                "old-version": "incompatible with version",
                "csr-conflict": "capability CSR values disagree",
                "missing-matrix": "Can't unserialize 'system.cpu.xc.0:regs.matrix'",
                "short-matrix": "Array size mismatch on system.cpu.xc.0:regs.matrix",
            }.get(mutation, "AME checkpoint is missing parameter")
            self.run(
                "restore-" + mutation,
                lambda directory, modified=modified: self.command(
                    directory,
                    config,
                    "checkpoint",
                    lifecycle="restore",
                    guest_report=original_report,
                    flags=["--checkpoint-dir", str(modified)],
                ),
                success=False,
                diagnostic=diagnostic,
                forbidden=("RESTORED",),
                report_path=original_report,
            )


def mutate_checkpoint(path, mutation):
    contents = configparser.ConfigParser(interpolation=None, strict=False)
    contents.optionxform = str
    contents.read(path)
    sections = [
        section
        for section in contents.sections()
        if "ame_reg_layout_version" in contents[section]
    ]
    if len(sections) != 1:
        raise ValueError("test checkpoint must contain one AME ISA section")
    section = sections[0]
    if mutation == "missing-section":
        contents.remove_section(section)
    elif mutation == "missing-version":
        del contents[section]["ame_reg_layout_version"]
    elif mutation == "old-version":
        contents[section]["ame_reg_layout_version"] = "0"
    elif mutation in ("missing-matrix", "short-matrix"):
        thread_sections = [
            name
            for name in contents.sections()
            if "regs.matrix" in contents[name]
        ]
        if len(thread_sections) != 1:
            raise ValueError(
                "test checkpoint must contain one matrix register file"
            )
        thread = contents[thread_sections[0]]
        if mutation == "missing-matrix":
            del thread["regs.matrix"]
        else:
            # Simulate an older slot width, formerly accepted by zero expansion.
            values = thread["regs.matrix"].split()
            if len(values) != 96 * 256:
                raise ValueError("unexpected current AME register file size")
            thread["regs.matrix"] = " ".join(values[: 96 * 128])
    elif mutation.startswith("missing-"):
        del contents[section][mutation[len("missing-") :]]
    elif mutation == "csr-conflict":
        # Derive the enum ordinal from the checked-in enum, avoiding a magic
        # CSR-file offset in the test. Up to AMENLEN its only explicit value
        # is MISCREG_PRV=0; fail if that assumption changes.
        header = (ROOT / "src/arch/riscv/regs/misc.hh").read_text()
        enum = header.split("enum MiscRegIndex", 1)[1].split("}", 1)[0]
        enum = re.sub(r"//[^\n]*|/\*.*?\*/", "", enum, flags=re.S)
        names = re.findall(r"\bMISCREG_\w+\b", enum)
        index = names.index("MISCREG_AMENLEN")
        values = contents[section]["miscRegFile"].split()
        expected = contents[section]["ame_nlen"]
        if values[index] != expected:
            raise ValueError("AMENLEN enum ordinal/checkpoint value mismatch")
        values[index] = str(int(expected) * 2)
        contents[section]["miscRegFile"] = " ".join(values)
    else:
        raise ValueError(f"unknown mutation {mutation}")
    with path.open("w") as stream:
        contents.write(stream, space_around_delimiters=False)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--suite", choices=("behavior", "lifecycle"), required=True
    )
    parser.add_argument(
        "--gem5", type=Path, default=ROOT / "build/RISCV/gem5.opt"
    )
    parser.add_argument("--timeout", type=int, default=300)
    parser.add_argument(
        "--configs", help="comma-separated behavior configuration IDs"
    )
    args = parser.parse_args()
    args.gem5 = args.gem5.resolve()
    if args.timeout <= 0:
        parser.error("--timeout must be positive")
    manifest = json.loads((HERE / "cases.json").read_text())
    if args.configs:
        args.configs = args.configs.split(",")
        if not set(args.configs) <= manifest["configurations"].keys():
            parser.error("unknown configuration ID")
    (HERE / "build/runs").mkdir(parents=True, exist_ok=True)
    suite = Suite(args, manifest)
    if not args.gem5.is_file() or not suite.binary.is_file():
        parser.error("build gem5.opt and make build before running tests")
    if args.suite == "behavior":
        suite.behavior()
    else:
        suite.lifecycle()
    failed = sum(case["status"] != "PASS" for case in suite.results)
    print(
        f"{len(suite.results) - failed} passed, {failed} failed; "
        f"results: {suite.directory / 'results.json'}"
    )
    return bool(failed)


if __name__ == "__main__":
    sys.exit(main())

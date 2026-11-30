"""Run the repository clang-tidy policy on the C++ files changed by a PR, or on the whole tree."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import re
import shlex
import subprocess

UNITS = {".c", ".cc", ".cpp", ".cxx", ".c++", ".C", ".ixx", ".cppm"}
HEADERS = {".h", ".hh", ".hpp", ".hxx", ".h++", ".inl", ".ipp", ".tpp", ".H"}
SPLIT_MAKE = re.compile(r"(?:\\[^\n]|[^\s\\])+")

# P0 runs while the bundled third-party files still use their original paths.
# Keep these paths aligned with maps/moves.tsv in the cleanup tool.
LEGACY_VENDOR = tuple(map(Path, (
    "src/simplnx/3rdParty/canvas_ity",
    "src/Plugins/NXImageProcessing/src/NXImageProcessing/oless",
    "src/Plugins/NXImageProcessing/src/NXImageProcessing/utils/nifti1.h",
    "src/Plugins/OrientationAnalysis/src/OrientationAnalysis/utilities/inicpp.h",
    "src/Plugins/SimplnxCore/src/SimplnxCore/utils/nanoflann.hpp",
    "src/simplnx/Utilities/RTree.hpp",
    "src/simplnx/Utilities/MD5.hpp",
    "src/simplnx/Utilities/MD5.cpp",
)))


def read_changed(root, base):
    """Return the policy files changed since base, or every tracked policy file when base is None."""
    if base is None:
        names = subprocess.check_output(["git", "ls-files", "-z", "--"])
    else:
        names = subprocess.check_output(["git", "diff", "--name-only", "--diff-filter=ACMR", "-z",
                                         f"{base}...HEAD", "--"])
    changed = set()
    for name in names.split(b"\0"):
        path = Path(os.fsdecode(name))
        resolved = (root / path).resolve()
        if path.suffix in UNITS | HEADERS and in_policy(root, resolved) and resolved.is_file():
            changed.add(resolved)
    return changed


def depend(entry):
    arguments = iter(entry.get("arguments") or shlex.split(entry["command"]))
    command = [next(arguments)]
    for arg in arguments:
        if arg in ("-o", "-MF", "-MT", "-MQ", "-MJ", "--serialize-diagnostics"):
            next(arguments)
        elif arg not in ("-c", "-MD", "-MMD", "-MP") and not arg.startswith(("-MF", "-MT", "-MQ", "-MJ")):
            command.append(arg)
    directory = Path(entry["directory"])
    output = subprocess.check_output([*command, "-M", "-MT", "clang-tidy", "-MF", "-"],
                                     cwd=directory, text=True)
    if not output.startswith("clang-tidy:"):
        raise ValueError(f"Unexpected dependency output for {entry['file']}")
    names = SPLIT_MAKE.findall(output.removeprefix("clang-tidy:").replace("\\\n", " "))
    return {(directory / re.sub(r"\\(.)", r"\1", name).replace("$$", "$")).resolve() for name in names}


def in_policy(root, path):
    """Return True for a first-party C++ file that the clang-tidy policy covers."""
    if not path.is_relative_to(root):
        return False
    relative = path.relative_to(root)
    return (bool(relative.parts) and relative.parts[0] in {"src", "test", "wrapping", "utilities", "cmake"}
            and not any(part.lower() == "3rdparty" for part in relative.parts)
            and not any(relative.is_relative_to(vendor) for vendor in LEGACY_VENDOR))


def cover_headers(headers, includers, chosen):
    """Assign each changed header to exactly one translation unit that includes it.

    A unit that is already checked wins, then the header's own source file, then the unit that
    covers the most remaining headers (greedy set cover). One includer is enough because
    --line-filter reports only the changed files: every other includer repeats the same header
    diagnostics. The scheduled full-tree run (--all) catches findings that depend on the includer.
    """
    owner = {}
    remaining = {header for header in headers if includers.get(header)}
    for unit in sorted(chosen):
        for header in sorted(remaining):
            if unit in includers[header]:
                owner[header] = unit
        remaining -= owner.keys()
    for header in sorted(remaining):
        own = sorted((unit for unit in includers[header] if unit.stem == header.stem),
                     key=lambda unit: (unit.parent != header.parent, str(unit)))
        if own:
            owner[header] = own[0]
            chosen.add(own[0])
    remaining -= owner.keys()
    while remaining:
        counts = {}
        for header in remaining:
            for unit in includers[header]:
                counts[unit] = counts.get(unit, 0) + 1
        unit = min(counts, key=lambda unit: (-counts[unit], str(unit)))
        for header in sorted(remaining):
            if unit in includers[header]:
                owner[header] = unit
        remaining -= owner.keys()
        chosen.add(unit)
    return owner


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--database", type=Path, required=True)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--base", help="check the files changed since this commit")
    mode.add_argument("--all", action="store_true", help="check every tracked first-party C++ file")
    parser.add_argument("--dry-run", action="store_true",
                        help="print the translation units that would be checked and exit")
    args = parser.parse_args()
    root = Path.cwd()
    if not args.dry_run:
        version = subprocess.check_output(["clang-tidy", "--version"], text=True)
        if not re.search(r"\bversion 19\.1\.1\b(?!\.)", version):
            raise SystemExit(f"Expected clang-tidy 19.1.1, got {version.strip()}")
    database = json.loads((args.database / "compile_commands.json").read_text())
    all_units = {(Path(command["directory"]) / command["file"]).resolve() for command in database}
    workers = min(8, os.cpu_count() or 1)
    with ThreadPoolExecutor(max_workers=workers) as pool:
        changed = read_changed(root, None if args.all else args.base)
        if not changed:
            print("No changed C++ files.")
            return 0
        headers = {path for path in changed if path.suffix in HEADERS}
        sources = (changed - headers) & all_units
        includers = {}
        if headers:
            for command, includes in zip(database, pool.map(depend, database)):
                unit = (Path(command["directory"]) / command["file"]).resolve()
                for header in includes & headers:
                    includers.setdefault(header, set()).add(unit)
        if args.all:
            # Every includer reports its headers: the full run catches findings that depend on the includer.
            units = {unit: {unit} for unit in sources}
            for header, users in includers.items():
                for unit in users:
                    units.setdefault(unit, set()).add(header)
            covered = sources | includers.keys()
        else:
            chosen = set(sources)
            owner = cover_headers(headers, includers, chosen)
            units = {unit: ({unit} & sources) for unit in chosen}
            for header, unit in owner.items():
                units[unit].add(header)
            covered = sources | owner.keys()
        if missing := changed - covered:
            # Expose files outside the Linux preset without inventing compilation flags.
            for path in sorted(missing):
                print(f"::notice file={path.relative_to(root)}::No compile command or includer in the Linux preset")
        print(f"Checking {len(covered)} {'' if args.all else 'changed '}files via {len(units)} translation units.")
        if args.dry_run:
            for unit in sorted(units):
                listed = ", ".join(str(path.relative_to(root)) for path in sorted(units[unit]))
                print(f"{unit.relative_to(root) if unit.is_relative_to(root) else unit}: {listed}")
            return 0
        if not units:
            return 0
        tidy = ["clang-tidy", f"-p={args.database}", "--use-color=false"]

        def check(unit):
            line_filter = json.dumps([{"name": str(path)} for path in sorted(units[unit])])
            return subprocess.run([*tidy, f"--line-filter={line_filter}", str(unit)],
                                  capture_output=True, text=True)

        results = pool.map(check, sorted(units))
        failed = False
        for result in results:
            print(result.stdout + result.stderr, end="")
            failed |= bool(result.returncode)
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())

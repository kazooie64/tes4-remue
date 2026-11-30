"""Storage and concurrency policy for the Nitro's installed Unreal build."""
import argparse
import contextlib
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys

GIB = 1024 ** 3
SLOT = Path(r"C:\Dev\tes4-remue\reconstruction\OblivionParity")
OUTPUT = Path(r"C:\Dev\tes4-build-output")
ENGINE = Path.home() / "Epic Games" / "UE_5.9" / "Engine"
RESERVE = 500 * GIB
BUILD_ALLOWANCE = 12 * GIB
OUTPUT_BUDGET = 32 * GIB
GENERATED = ("Binaries", "Build", "DerivedDataCache", "Intermediate", "Saved")


def check_path(path):
    for part in (path, *path.parents):
        try:
            attrs = part.lstat().st_file_attributes
        except FileNotFoundError:
            continue
        if attrs & stat.FILE_ATTRIBUTE_REPARSE_POINT:
            raise ValueError(f"Build path contains a reparse point: {part}")


def tree_bytes(path):
    check_path(path)
    if not path.exists():
        return 0
    total = 0
    stack = [path]
    while stack:
        with os.scandir(stack.pop()) as entries:
            for entry in entries:
                info = entry.stat(follow_symlinks=False)
                if info.st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT:
                    raise ValueError(f"Reparse point in managed output: {entry.path}")
                if entry.is_dir(follow_symlinks=False):
                    stack.append(entry.path)
                else:
                    total += info.st_size
    return total


def report():
    used = tree_bytes(OUTPUT) + sum(tree_bytes(SLOT / name) for name in GENERATED)
    free = shutil.disk_usage(SLOT.anchor).free
    reasons = []
    if free - BUILD_ALLOWANCE < RESERVE:
        reasons.append("Insufficient free space for the 500 GiB reserve and 12 GiB build allowance.")
    if used + BUILD_ALLOWANCE > OUTPUT_BUDGET:
        reasons.append("Managed output plus the build allowance exceeds the 32 GiB budget.")
    return dict(free_bytes=free, managed_bytes=used, reserve_bytes=RESERVE,
                allowance_bytes=BUILD_ALLOWANCE, budget_bytes=OUTPUT_BUDGET, blocked=reasons)


@contextlib.contextmanager
def build_lock():
    # One kernel mutex across sessions. Windows releases ownership if the process exits.
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    create = kernel.CreateMutexW
    create.argtypes = [wintypes.LPVOID, wintypes.BOOL, wintypes.LPCWSTR]
    create.restype = wintypes.HANDLE
    close = kernel.CloseHandle
    close.argtypes = [wintypes.HANDLE]
    close.restype = wintypes.BOOL
    ctypes.set_last_error(0)
    handle = create(None, True, r"Global\TES4Remue_OblivionParity_Package")
    if not handle:
        raise ctypes.WinError(ctypes.get_last_error())
    created = ctypes.get_last_error() != 183  # ERROR_ALREADY_EXISTS
    release = kernel.ReleaseMutex
    release.argtypes = [wintypes.HANDLE]
    release.restype = wintypes.BOOL
    try:
        if not created:
            raise ValueError("Another managed Oblivion Parity build owns the slot.")
        yield
    finally:
        if created:
            release(handle)
        close(handle)


def other_build_active():
    # Also catch an orphaned UAT/UBT invocation or a legacy worker using a raw build command.
    query = (
        "$ErrorActionPreference='Stop'; $p=Get-CimInstance Win32_Process | Where-Object "
        "{ ($_.Name -in @('dotnet.exe','AutomationTool.exe','UnrealBuildTool.exe','cmd.exe') "
        "-and $_.CommandLine -match 'OblivionParity' -and $_.CommandLine -match "
        "'BuildCookRun|RunUAT\\.bat|UnrealBuildTool\\.dll|AutomationTool\\.dll') -or "
        "($_.Name -like 'OblivionParity*.exe' -and $_.ExecutablePath -like 'C:\\Dev\\tes4-build-output\\*') }; "
        "if ($p) { 'active' }"
    )
    result = subprocess.run(["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", query],
                            check=True, capture_output=True, text=True, timeout=30)
    return bool(result.stdout.strip())


def run(configuration, report_only=False, archive_dir=None, log_name="package.log"):
    project = Path(__file__).absolute().parents[1]
    if project != SLOT:
        raise ValueError(f"Build from the fixed slot at {SLOT}. This worker copy is {project}.")
    check_path(project)
    archive = OUTPUT / configuration
    if archive_dir and Path(archive_dir).absolute() != archive:
        raise ValueError(f"The archive for this configuration must be {archive}.")
    if log_name != "package.log":
        raise ValueError("The fixed per-configuration log is package.log.")
    version = json.loads((ENGINE / "Build/Build.version").read_bytes())
    uat = ENGINE / "Build/BatchFiles/RunUAT.bat"
    if ((version["MajorVersion"], version["MinorVersion"]) != (5, 9)
            or not (ENGINE / "Build/InstalledBuild.txt").is_file() or not uat.is_file()):
        raise ValueError(f"Expected an installed UE 5.9 engine at {ENGINE}.")
    with build_lock():
        state = report()
        if other_build_active():
            state["blocked"].append("A project build or a player in the rolling output folder is already running.")
        print(json.dumps(dict(state, slot=str(SLOT), archive=str(archive)), indent=2), flush=True)
        if report_only:
            return 0
        if state["blocked"]:
            return 2
        archive.mkdir(parents=True, exist_ok=True)
        args = [str(uat), "BuildCookRun", f"-project={project / 'OblivionParity.uproject'}",
                "-nop4", "-platform=Win64", f"-clientconfig={configuration}", "-build", "-cook",
                "-map=/Engine/Maps/Entry", "-stage", "-pak", "-archive", f"-archivedirectory={archive}",
                "-ubtargs=-NoUBA -MaxParallelActions=2", "-unattended", "-utf8output"]
        with (archive / log_name).open("wb") as log:
            result = subprocess.run(args, cwd=project, stdout=log, stderr=subprocess.STDOUT)
        post = report()
        print(json.dumps(post, indent=2))
        if post["managed_bytes"] > OUTPUT_BUDGET or post["free_bytes"] < RESERVE:
            print("Storage limit exceeded. Review managed output before another build.", file=sys.stderr)
            return result.returncode or 2
        return result.returncode


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--configuration", choices=("Development", "Shipping"), default="Development")
    parser.add_argument("--report-only", action="store_true")
    parser.add_argument("--archive-dir")
    parser.add_argument("--log-name", default="package.log")
    args = parser.parse_args()
    try:
        sys.exit(run(args.configuration, args.report_only, args.archive_dir, args.log_name))
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        sys.exit(str(error))

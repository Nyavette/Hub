"""Nyavette Hub test schedule for Python 3.10+."""
import collections
import shutil
import xml.etree.ElementTree as ET
import argparse
import ast
import hashlib
import json
import math
import multiprocessing
import os
import re
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import unittest
from contextlib import contextmanager

ROOT = Path(__file__).resolve().parents[2]
TESTS = ROOT / "app" / "tests"
DAYS = (0, 1, 3, 7)
EMPTY_GROUPS = {3, 7}
TARGETS = {0: {"offline": "ChannelTests", "development": "DevelopmentTests"},
           1: {"integration": "HubIntegration", "direct": "DirectTests", "stop": "StopTests"}}
EXTRA = {0: {"test_schedule.py", "native.cmake"},
         1: {"native.cmake"}, 3: set(), 7: set()}


def group_files(folder):
    day = int(folder.name[0])
    expected = EXTRA[day] | {f"{src}.cpp" for src in TARGETS.get(day, {})}
    actual = {p.relative_to(folder).as_posix() for p in folder.rglob("*")
              if p.is_file() and p.name != ".gitkeep"}
    if expected != actual:
        raise ValueError(f"{folder.name} 檔案不符 {sorted(expected ^ actual)}")
    cases = []
    for src in TARGETS.get(day, {}):
        code = clean_cpp((folder / f"{src}.cpp").read_text(encoding="utf-8"))
        names = re.findall(r"(?m)^\s*CASE\((\w+)\)", code)
        if not names:
            raise ValueError(f"{src} 沒有案例")
        cases.extend(names)
    if day == 0:
        tree = ast.parse((folder / "test_schedule.py").read_text(encoding="utf-8"))
        names = [f"test_schedule.{cls.name}.{fn.name}" for cls in tree.body
                 if isinstance(cls, ast.ClassDef) for fn in cls.body
                 if isinstance(fn, ast.FunctionDef) and fn.name.startswith("test")]
        if not names:
            raise ValueError("缺少排程測試")
        cases.extend(names)
    return cases


def command(args, **kwargs):
    result = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            encoding="utf-8", errors="replace", **kwargs)
    if result.returncode:
        raise ValueError(result.stdout[-4000:] or f"{args} exited {result.returncode}")
    return result.stdout


def native_inventory(cache, groups):
    build = cache / "native"
    command(["cmake", "-S", ROOT / "app", "-B", build, "-A", "x64", "-DBUILD_TESTING=ON"])
    data = json.loads(command(["ctest", "--test-dir", build, "-C", "Release", "--show-only=json-v1"]))
    actual = []
    for case in data["tests"]:
        props = {p["name"]: p["value"] for p in case["properties"]}
        actual.append((case["name"], tuple(props.get("LABELS", []))))
    expected = [(name, (f"tier{day}",)) for day, (_, names) in groups.items()
                for name in names if "." not in name]
    if sorted(actual) != sorted(expected):
        diff = collections.Counter(actual)
        diff.subtract(expected)
        raise ValueError(f"CTest 清單不符 { {k:v for k,v in diff.items() if v} }")


def build_targets(build, targets):
    command(["cmake", "--build", build, "--config", "Release", "--target", *targets])


def run_native(day, build, tmp):
    build_targets(build, TARGETS[day].values())
    xml = tmp / "results.xml"
    result = subprocess.run(["ctest", "--test-dir", build, "-C", "Release", "-L", f"^tier{day}$",
                             "--output-junit", xml, "--output-on-failure", "--no-tests=error"],
                            capture_output=True, encoding="utf-8", errors="replace")
    shutil.copyfile(xml, build.parent / f"tier{day}.xml")
    return completed_cases(xml, result.returncode)


def completed_cases(xml, exit_code):
    passed = []
    for case in ET.parse(xml).iter("testcase"):
        name = case.get("name")
        output = case.findtext("system-out", "")
        if (case.get("status") == "run" and not any(case.find(x) is not None for x in
                ("failure", "skipped", "error")) and f"PASS {name}" in output.splitlines()):
            passed.append(name)
        else:
            print(name, case.get("status"), output[-800:])
            passed.append(f"{name} ({case.get('status')}, 未通過)")
    if exit_code:
        passed.append(f"CTest exit {exit_code}")
    return passed


class Results(unittest.TextTestResult):
    def __init__(self, *args):
        super().__init__(*args)
        self.passed = []

    def addSuccess(self, test):
        self.passed.append(test.id())
        super().addSuccess(test)


def run_python(folder, expected):
    sys.path.insert(0, str(folder))
    suite = unittest.defaultTestLoader.loadTestsFromName("test_schedule")
    runner = unittest.TextTestRunner(resultclass=Results)
    result = runner.run(suite)
    if (not result.wasSuccessful() or result.skipped or result.expectedFailures
            or result.testsRun != len(expected)):
        return []
    return result.passed


def run_suite(folder, files):
    day = int(folder.name[0])
    tmp = Path(os.environ["TEST_RUN_DIR"])
    cache = tmp.parent
    build = cache / "native"
    passed = []

    def attempt(label, fn, *args):
        try:
            passed.extend(fn(*args))
        except (OSError, ValueError, subprocess.SubprocessError, ET.ParseError) as error:
            print(label, error, flush=True)

    if day in TARGETS:
        attempt("CTest", run_native, day, build, tmp)
    if day == 0:
        attempt("unittest", run_python, folder, [n for n in files if "." in n])
    missing = collections.Counter(files) - collections.Counter(passed)
    extra = collections.Counter(passed) - collections.Counter(files)
    message = f"{folder.name} {len(files)-sum(missing.values())}/{len(files)}"
    if missing or extra:
        message += f" 未通過 {list(missing)} 額外 {list(extra)}"
    print(message, flush=True)
    with (cache / "history.log").open("a", encoding="utf-8") as log:
        print(message, file=log)
    return bool(files) and not missing and not extra


def private_dir():
    # Keep existing per-worktree state when upgrading the original Windows template.
    key = os.path.normcase(str(ROOT))
    try:
        result = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "--absolute-git-dir"],
                                capture_output=True, encoding="utf-8",
                                env={k: v for k, v in os.environ.items() if not k.startswith("GIT_")})
    except FileNotFoundError:
        result = None
    if result and result.returncode == 0:
        base = Path(result.stdout.strip()).resolve() / "test-tiers"
    else:
        local = os.getenv("LOCALAPPDATA") or os.getenv("XDG_CACHE_HOME") or Path.home() / ".cache"
        base = Path(local) / "test-tiers" / "local"
    return base / hashlib.sha256(key.encode()).hexdigest()[:24]


@contextmanager
def lock(path, timeout=180):
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("a+b") as handle:
        deadline = time.monotonic() + timeout
        while True:
            try:
                if os.name == "nt":
                    import msvcrt
                    handle.seek(0)
                    msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
                else:
                    import fcntl
                    fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
                break
            except OSError:
                if time.monotonic() >= deadline:
                    raise TimeoutError(f"Busy: {path}")
                time.sleep(0.2)
        yield


def worker(day, folder, files, tmp):
    os.chdir(ROOT)
    for key in list(os.environ):
        if key.startswith("GIT_"):
            del os.environ[key]
    os.environ.update(TMP=tmp, TEMP=tmp, TMPDIR=tmp, TEST_WORK_DIR=str(Path(tmp).parent),
                      TEST_RUN_DIR=tmp, TEST_GROUP=str(day), PYTHONDONTWRITEBYTECODE="1")
    tempfile.tempdir = tmp
    sys.dont_write_bytecode = True
    if run_suite(folder, files):
        # An early exit(0) must not be reported as a successful run.
        Path(tmp, "complete").touch()
    else:
        raise SystemExit(1)


def execute(day, folder, files, cache):
    with tempfile.TemporaryDirectory(dir=cache) as tmp:
        child = multiprocessing.get_context("spawn").Process(
            target=worker, args=(day, folder, files, tmp))
        child.start()
        child.join()
        return child.exitcode == 0 and Path(tmp, "complete").is_file()


def due(day, last, now):
    valid = type(last) in (int, float) and math.isfinite(last) and last >= 0
    return day == 0 or not valid or now - last >= day * 86400


SKIP_DIRS = {".git", ".hg", ".svn", "build", "CMakeFiles", ".venv", "__pycache__", "node_modules", "third_party"}
CPP = {".cpp", ".cc", ".cxx", ".c", ".h", ".hpp", ".inl", ".ipp", ".hxx", ".ixx"}
TOKEN = re.compile(r'//[^\n]*|/\*.*?\*/|R"([^\s()\\]{0,16})\(.*?\)\1"|"(?:[^"\\]|\\.)*"|\x27(?:[^\x27\\]|\\.)*\x27', re.S)


def mask(match):
    return " " + "\n" * match.group().count("\n")


def clean_cpp(text):
    return TOKEN.sub(mask, text)


def project_sources(root, *, include_assets=False):
    assets = root / "app" / "assets"
    for base, dirs, names in os.walk(root):
        dirs[:] = [d for d in dirs if d not in SKIP_DIRS]
        directory = Path(base)
        watch_all = include_assets and directory.is_relative_to(assets)
        for name in names:
            path = directory / name
            if watch_all or name == "CMakeLists.txt" or path.suffix.lower() in CPP | {".cmake", ".py", ".ps1", ".psm1", ".cmd", ".bat", ".rc"}:
                yield path


def check_locations(root):
    groups = [root / "app" / "tests" / f"{day}_tests" for day in DAYS]
    errors = []
    for path in project_sources(root):
        if any(path.resolve().is_relative_to(g) for g in groups):
            continue
        text = path.read_text(encoding="utf-8-sig")
        ext = path.suffix.lower()
        if ext == ".py":
            lines = [n.lineno for n in ast.walk(ast.parse(text, filename=str(path)))
                     if isinstance(n, (ast.FunctionDef, ast.AsyncFunctionDef)) and n.name.startswith("test")]
        else:
            if ext in CPP:
                text = clean_cpp(text)
                pattern = r"\b(?:TEST(?:_F|_P|_CASE(?:_METHOD)?)?|TYPED_TEST|SCENARIO|CASE|BOOST_AUTO_TEST_CASE|assert|CHECK|REQUIRE|[w]?main|test_\w+)\s*\("
            elif ext in {".ps1", ".psm1"}:
                text = re.sub(r"""(?ms)<#.*?#>|@["']\r?\n.*?^["']@|#[^\n]*|'[^']*'|"(?:`.|[^"])*" """.strip(), mask, text)
                pattern = r"(?im)^\s*(?:Describe|It|Context|function\s+Test-\w+)\b"
            elif ext in {".cmake", ".txt"}:
                text = re.sub(r'(?s)#?\[(=*)\[.*?\]\1\]|#[^\n]*|"(?:\\.|[^"])*"', mask, text)
                pattern = r"(?i)\b(?:add_test|gtest_discover_tests|catch_discover_tests|hub_suite)\s*\("
            else:
                continue
            lines = [text.count("\n", 0, m.start()) + 1 for m in re.finditer(pattern, text)]
        errors.extend(f"{path.relative_to(root)}:{line}" for line in lines)
    if errors:
        raise ValueError("測試只能放在四組內，請移動 " + "、".join(sorted(errors)))


def check_layout(folder):
    folders = {"0_tests", "1_tests", "3_tests", "7_tests"}
    files = {"RunTests.bat", "main.py"}
    actual = {p.name: p for p in folder.iterdir()}
    required = folders | files
    errors = []
    for label, names in (("多出", actual.keys() - required), ("缺少", required - actual.keys())):
        if names:
            errors.append(label + " " + "、".join(sorted(names)))
    for name in sorted(required & actual.keys()):
        path = actual[name]
        correct = path.is_dir() if name in folders else path.is_file()
        if not correct or path.resolve() != path:
            errors.append(name + (" 必須是資料夾" if name in folders else " 必須是檔案"))
    if errors:
        raise ValueError("tests 頂層不符合規定，" + "，".join(errors))
    check_locations(folder.parent.parent)


def inventory():
    check_layout(TESTS)
    groups = {}
    for day in DAYS:
        folder = TESTS / f"{day}_tests"
        groups[day] = (folder, group_files(folder))
    names = [n for _, cases in groups.values() for n in cases]
    if len(names) != len(set(names)):
        raise ValueError("重複案例")
    return groups


def run(cache):
    def report(message):
        print(message, flush=True)
        with (cache / "history.log").open("a", encoding="utf-8") as log:
            print(time.strftime("%Y-%m-%d %H:%M:%S"), message, file=log)

    with lock(cache / "run.lock"):
        state = cache / "state.json"
        try:
            passed = json.loads(state.read_text(encoding="utf-8"))
            if not isinstance(passed, dict):
                passed = {}
        except (FileNotFoundError, ValueError):
            passed = {}
        success = True
        now = time.time()
        groups = inventory()
        native_inventory(cache, groups)
        for day, (folder, files) in groups.items():
            group = folder.name
            if not files:
                if day in EMPTY_GROUPS:
                    report(f"{group} 已確認無項目")
                else:
                    report(f"{group} 找不到預期的測試")
                    success = False
                continue
            if not due(day, passed.get(group), now):
                report(f"{group} 未到期，跳過")
                continue
            report(f"{group} 開始")
            try:
                ok = execute(day, folder, files, cache)
            except (OSError, RuntimeError) as error:
                report(f"{group} 無法啟動：{error}")
                ok = False
            if ok and day:
                passed[group] = time.time()
                temp = state.with_suffix(".tmp")
                temp.write_text(json.dumps(passed), encoding="utf-8")
                temp.replace(state)
            success &= ok
            report(f"{group} " + ("通過" if ok else "失敗，保留上次通過時間"))
        return success


def snapshot():
    files = {p.name: p.is_dir() for p in TESTS.iterdir()} if TESTS.is_dir() else {}
    for p in project_sources(ROOT, include_assets=True):
        try:
            stat = p.stat()
            files[p] = (stat.st_mtime_ns, stat.st_size)
        except FileNotFoundError:
            pass
    return files


def watch(cache):
    with lock(cache / "watch.lock", timeout=0):
        previous = snapshot()
        print("監看中，按 Ctrl+C 停止", flush=True)
        while True:
            time.sleep(1)
            current = snapshot()
            if current != previous:
                time.sleep(0.25)
                previous = snapshot()
                try:
                    run(cache)
                except (OSError, ValueError) as error:
                    print(error, file=sys.stderr, flush=True)


def main():
    cli = argparse.ArgumentParser()
    cli.add_argument("action", nargs="?", choices=("check", "once", "list", "watch"), default="once")
    action = cli.parse_args().action
    cache = private_dir()
    if action == "once":
        return int(not run(cache))
    with lock(cache / "run.lock"):
        groups = inventory()
        native_inventory(cache, groups)
    if action == "list":
        for day, (_, files) in groups.items():
            print(f"{day}_tests ({len(files)})", *files, sep="\n  ")
    elif action == "watch":
        watch(cache)
    else:
        print("目錄、測試位置和 CTest 清單檢查通過")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError) as error:
        sys.exit(str(error))

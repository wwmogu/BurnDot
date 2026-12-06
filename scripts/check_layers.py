#!/usr/bin/env python3
"""Check BurnDot's layer boundaries in literal #include directives."""

import pathlib
import posixpath
import re
import sys
from dataclasses import dataclass

ROOT = pathlib.Path(__file__).resolve().parents[1]


@dataclass(frozen=True)
class Rule:
    sources: tuple
    message: str
    forbidden: tuple = ()
    allowed: tuple = ()
    check_os: bool = False
    exceptions: tuple = ()


RULES = (
    Rule(
        ("src/", "include/"),
        "rule 1: core files must not include from ui/ or cli/",
        forbidden=("ui/", "cli/"),
    ),
    Rule(
        ("src/",),
        "rule 2: only platform and network files may include OS headers",
        check_os=True,
        exceptions=(
            "src/files.cpp",  # burndot_platform: native directory traversal and file opening.
            "src/paths.cpp",  # burndot_platform: native executable path lookup.
            "src/skin_store.cpp",  # burndot_platform: opening local skin files without following links.
            "src/price_update.cpp",  # burndot_net: native HTTP client selection.
        ),
    ),
    Rule(
        ("include/burndot/",),
        "rule 3: public headers must not include OS headers",
        check_os=True,
    ),
    Rule(
        ("ui/",),
        "rule 4: UI may include project headers only from ui/ and include/burndot/",
        allowed=("ui/", "include/burndot/"),
    ),
)

OS_HEADERS = {
    "combaseapi.h", "commctrl.h", "d3d11.h", "direct.h", "dwmapi.h", "dxgi.h",
    "fileapi.h", "handleapi.h", "io.h", "libloaderapi.h", "objbase.h", "objidl.h",
    "oleacc.h", "oleauto.h", "process.h", "processthreadsapi.h", "share.h",
    "shellapi.h", "shlobj.h", "shlwapi.h", "shobjidl.h", "synchapi.h", "unknwn.h",
    "uxtheme.h", "winbase.h", "wincodec.h", "wincodecsdk.h", "wincrypt.h", "windef.h",
    "windows.h", "windowsx.h", "wingdi.h", "winhttp.h", "wininet.h", "winnt.h",
    "winsock.h", "winsock2.h", "winuser.h", "ws2tcpip.h",
    "dirent.h", "dlfcn.h", "fcntl.h", "fnmatch.h", "getopt.h", "glob.h", "grp.h",
    "ifaddrs.h", "libgen.h", "netdb.h", "poll.h", "pthread.h", "pwd.h", "sched.h",
    "semaphore.h", "spawn.h", "strings.h", "syslog.h", "termios.h", "unistd.h", "utime.h",
}
OS_HEADER_PREFIXES = ("d2d1", "dwrite")
OS_PREFIXES = ("arpa/", "curl/", "linux/", "mach/", "mach-o/", "net/", "netinet/", "sys/")
C_STANDARD_HEADERS = {
    "assert.h", "complex.h", "ctype.h", "errno.h", "fenv.h", "float.h",
    "inttypes.h", "iso646.h", "limits.h", "locale.h", "math.h", "setjmp.h",
    "signal.h", "stdalign.h", "stdarg.h", "stdatomic.h", "stdbool.h", "stddef.h",
    "stdbit.h", "stdckdint.h", "stdint.h", "stdio.h", "stdlib.h", "stdnoreturn.h",
    "string.h", "tgmath.h", "threads.h", "time.h", "uchar.h", "wchar.h", "wctype.h",
}
CPP_STANDARD_HEADERS = {
    "algorithm", "any", "array", "atomic", "barrier", "bit", "bitset", "cassert",
    "ccomplex", "cctype", "cerrno", "cfenv", "cfloat", "charconv", "chrono",
    "cinttypes", "ciso646", "climits", "clocale", "cmath", "codecvt", "compare",
    "complex", "concepts", "condition_variable", "coroutine", "csetjmp", "csignal",
    "cstdarg", "cstddef", "cstdint", "cstdio", "cstdlib", "cstring", "ctgmath",
    "ctime", "cuchar", "cwchar", "cwctype", "deque", "exception", "execution",
    "expected", "filesystem", "flat_map", "flat_set", "format", "forward_list",
    "fstream", "functional", "future", "generator", "initializer_list", "iomanip",
    "ios", "iosfwd", "iostream", "istream", "iterator", "latch", "limits", "list",
    "locale", "map", "mdspan", "memory",
    "memory_resource", "mutex", "new", "numbers", "numeric", "optional", "ostream",
    "print", "queue", "random", "ranges", "ratio", "regex", "scoped_allocator", "semaphore",
    "set", "shared_mutex", "source_location", "span", "spanstream", "sstream", "stack",
    "stacktrace", "stdexcept", "stdfloat", "stop_token", "streambuf", "string",
    "string_view", "strstream", "syncstream", "system_error", "thread", "tuple", "typeindex",
    "typeinfo", "type_traits", "unordered_map", "unordered_set", "utility", "valarray",
    "variant", "vector", "version",
}
STANDARD_HEADERS = C_STANDARD_HEADERS | CPP_STANDARD_HEADERS
# Repository include roots from CMake, excluding generated build directories.
INCLUDE_DIRS = ("src", "third_party/yyjson", "include", "third_party/zstd/lib", "third_party/sqlite")
SOURCE_SUFFIXES = (
    ".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inc", ".inl",
    ".ipp", ".tpp", ".cppm", ".ixx", ".rc", ".rc.in",
)
INCLUDE = re.compile(r'^\s*#\s*include\s*(?:"([^"\n]+)"|<([^>\n]+)>)')
COMMENTS_OR_LITERALS = re.compile(
    r'''
    ^[^\S\n]*\#[^\S\n]*include[^\S\n]*<[^>\n]+>
    | (?P<skip>
        /\*.*?\*/ | //[^\n]*
        | \b(?:u8|u|U|L)?R"(?P<delimiter>[^ ()\\\s]{0,16})\(.*?\)(?P=delimiter)"
    )
    | "(?:\\.|[^"\\\n])*" | '(?:\\.|[^'\\\n])*'
    ''',
    re.DOTALL | re.MULTILINE | re.VERBOSE,
)


def includes(path):
    text = path.read_text(encoding="utf-8-sig")
    text = COMMENTS_OR_LITERALS.sub(
        lambda match: re.sub(r"[^\n]", " ", match[0]) if match["skip"] else match[0], text
    )
    for line_number, line in enumerate(text.splitlines(), 1):
        match = INCLUDE.match(line)
        if match:
            yield line_number, match[1] or match[2], match[1] is not None


def project_header(source, header, quoted):
    if pathlib.PureWindowsPath(header).drive:
        return ""
    directories = (source.parent.as_posix(),) if quoted else ()
    for directory in directories + INCLUDE_DIRS + ("",):
        candidate = posixpath.normpath(posixpath.join(directory, header))
        if candidate.startswith(("../", "/")):
            continue
        if (ROOT / candidate).is_file():
            return candidate
    return ""


# burndot_core is pure logic: none of the files allowed OS headers above may be built into it.
OS_FILES = next(rule.exceptions for rule in RULES if rule.check_os and rule.sources == ("src/",))
CORE_SOURCES = re.compile(r"set\(CORE_SOURCES\b(.*?)\)", re.DOTALL)


def check_core_sources() -> bool:
    match = CORE_SOURCES.search((ROOT / "CMakeLists.txt").read_text(encoding="utf-8"))
    if not match:
        print("CMakeLists.txt: rule 5: set(CORE_SOURCES ...) not found")
        return False
    listed = {line.split("#")[0].strip() for line in match[1].splitlines()}
    ok = True
    for name in sorted(listed & set(OS_FILES)):
        print(f"CMakeLists.txt: rule 5: burndot_core must not build a platform or network file: {name}")
        ok = False
    return ok


def main() -> int:
    scan_dirs = {prefix.split("/")[0] for rule in RULES for prefix in rule.sources}
    paths = sorted(path for directory in scan_dirs for path in (ROOT / directory).rglob("*"))
    failed = False
    for path in paths:
        if not path.name.lower().endswith(SOURCE_SUFFIXES) or not path.is_file():
            continue
        source = path.relative_to(ROOT)
        relative = source.as_posix()
        rules = [rule for rule in RULES if relative.startswith(rule.sources)]
        for line_number, header, quoted in includes(path):
            spelling = header.replace("\\", "/")
            target = project_header(source, spelling, quoted)
            system_name = posixpath.normpath(spelling).lower()
            os_header = (
                system_name in OS_HEADERS
                or system_name.startswith(OS_PREFIXES)
                or (system_name.endswith(".h") and system_name.startswith(OS_HEADER_PREFIXES))
                or (not quoted and not target and system_name not in STANDARD_HEADERS)
            )
            for rule in rules:
                if (
                    (rule.check_os and os_header and relative not in rule.exceptions)
                    or (target and target.startswith(rule.forbidden))
                    or (rule.allowed and target and not target.startswith(rule.allowed))
                ):
                    print(f"{relative}:{line_number}: {rule.message}: {header}")
                    failed = True
    if not check_core_sources():
        failed = True
    if failed:
        return 1
    print("layer check ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())

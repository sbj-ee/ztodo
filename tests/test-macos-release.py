#!/usr/bin/env python3
"""Light tests for the macOS bundle checker and release signing requirements.
Runs on Linux and macOS with fake macOS tools and dummy secret values."""
import os
import plistlib
import shutil
import subprocess
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parent.parent
secrets = [
    "MACOS_CERT_P12_BASE64",
    "MACOS_CERT_PASSWORD",
    "APPLE_TEAM_ID",
    "ASC_KEY_ID",
    "ASC_ISSUER_ID",
    "ASC_KEY_P8_BASE64",
]


def run(args, env):
    p = subprocess.run(["bash", *map(str, args)], text=True,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
    return p.returncode, p.stdout


def write_tool(path, text):
    path.write_text(text)
    path.chmod(0o755)


def remove(p):
    if p.is_symlink() or p.is_file():
        p.unlink()
    elif p.exists():
        shutil.rmtree(p)


with tempfile.TemporaryDirectory(prefix="ztodo-macos-test-") as t:
    tmp = Path(t)
    bindir = tmp / "bin"
    bindir.mkdir()
    app = tmp / "ztodo.app"
    contents = app / "Contents"
    for f in ["MacOS/ztodo", "PlugIns/platforms/libqcocoa.dylib",
              "Frameworks/libsodium.26.dylib"]:
        p = contents / f
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text("MACHO")
        p.chmod(0o755)
    for f in ["Resources/ztodo.icns", "Resources/qt.conf"]:
        p = contents / f
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text("data")
    (contents / "Info.plist").write_bytes(
        plistlib.dumps({"CFBundleIdentifier": "ee.sbj.ztodo"}))

    write_tool(bindir / "file", """#!/usr/bin/env python3
import sys
with open(sys.argv[-1], "rb") as f:
    print("Mach-O 64-bit executable arm64" if b"MACHO" in f.read() else "data")
""")
    write_tool(bindir / "otool", """#!/usr/bin/env python3
import os, sys
print(sys.argv[-1] + ":")
if os.environ.get("FAKE_BAD_LINK") and sys.argv[1] == "-L":
    print("  /opt/homebrew/lib/libbad.dylib")
""")
    write_tool(bindir / "codesign", """#!/usr/bin/env python3
import os, sys
if os.environ.get("FAKE_MISMATCH") and sys.argv[-1].endswith(".dylib"):
    print("TeamIdentifier=OTHERTEAM1", file=sys.stderr)
else:
    print("TeamIdentifier=ABCDE12345", file=sys.stderr)
""")
    plist_buddy = bindir / "PlistBuddy"
    write_tool(plist_buddy, """#!/usr/bin/env python3
import os, plistlib, sys
with open(sys.argv[-1], "rb") as f:
    print(os.environ.get("FAKE_BUNDLE_ID") or plistlib.load(f)["CFBundleIdentifier"])
""")
    source = (root / "tools/macos/check-bundle.sh").read_text()
    assert "/usr/libexec/PlistBuddy" in source
    # Redirect the absolute macOS PlistBuddy path so the test also runs on Linux.
    checker = tmp / "check-bundle.sh"
    checker.write_text(source.replace("/usr/libexec/PlistBuddy", '"${FAKE_PLIST_BUDDY}"'))
    env = dict(os.environ, PATH=str(bindir) + os.pathsep + os.environ["PATH"],
               FAKE_PLIST_BUDDY=str(plist_buddy), RUNNER_TEMP=str(tmp))
    for name in secrets:
        env.pop(name, None)

    def check_ok():
        code, out = run([checker, app], env)
        assert code == 0, out

    def check_problem(text):
        code, out = run([checker, app], env)
        assert code != 0, out
        assert text in out, out

    # Initial ad-hoc packaging has no notarization ticket yet.
    check_ok()

    signature = contents / "_CodeSignature"
    signature.mkdir()
    (signature / "CodeResources").write_text("signature data")
    check_ok()

    ticket = contents / "CodeResources"
    ticket.write_bytes(b"s8ch stapled ticket")
    check_ok()

    message = "Contents/CodeResources must be a regular file"
    remove(ticket)
    ticket.mkdir()
    check_problem(message)
    remove(ticket)

    target = tmp / "ticket"
    target.write_bytes(b"ticket")
    for link in [target, tmp / "missing-ticket"]:
        ticket.symlink_to(link)
        check_problem(message)
        remove(ticket)

    ticket.write_bytes(b"s8ch stapled ticket")
    shutil.rmtree(signature)
    signature.write_text("not a directory")
    check_problem("Contents/_CodeSignature must be a directory")
    signature.unlink()
    other = tmp / "signature"
    other.mkdir()
    for link in [other, tmp / "missing-signature"]:
        signature.symlink_to(link)
        check_problem("Contents/_CodeSignature must be a directory")
        signature.unlink()
    signature.mkdir()
    (signature / "CodeResources").write_text("signature data")
    check_ok()

    # A stapled ticket must not bypass the existing checks.
    for flag, value, expected in [
        ("FAKE_MISMATCH", "1", "TEAM/SIG MISMATCH"),
        ("FAKE_BUNDLE_ID", "example.wrong", "UNEXPECTED CFBundleIdentifier"),
        ("FAKE_BAD_LINK", "1", "/opt/homebrew/lib/libbad.dylib"),
    ]:
        env[flag] = value
        check_problem(expected)
        del env[flag]

    # Every release signing step fails closed when a required secret is absent.
    signing = root / "tools/macos_sign_notarize.sh"
    dmg = tmp / "ztodo.dmg"
    dmg.write_text("dmg")
    state = tmp / "ztodo-notarize"

    for name in ["security", "hdiutil", "xcrun", "codesign", "spctl"]:
        write_tool(bindir / name,
                   '#!/usr/bin/env bash\necho called >> "$RUNNER_TEMP/unexpected-call"\nexit 1\n')

    full = dict(env)
    for name in secrets:
        full[name] = "dummy-value-" + name
    output = tmp / "github-output"
    full["GITHUB_OUTPUT"] = str(output)

    code, out = run([signing, "detect"], full)
    assert code == 0, out
    assert "notarize=true" in output.read_text()

    steps = [
        (["detect"], secrets),
        (["setup-keychain"], secrets),
        (["notarize-dmg", dmg], ["APPLE_TEAM_ID", "ASC_KEY_ID", "ASC_ISSUER_ID", "ASC_KEY_P8_BASE64"]),
    ]
    for args, required in steps:
        for missing in [[name] for name in required] + [required]:
            e = dict(full)
            for name in missing:
                e[name] = ""
            output.write_text("")
            code, out = run([signing, *args], e)
            assert code != 0, (args, missing, out)
            assert "::error::" in out, out
            for name in missing:
                assert name in out, (name, out)
            assert "dummy-value-" not in out, out
            assert "notarize=true" not in output.read_text()
    assert not (tmp / "unexpected-call").exists()
    assert dmg.read_text() == "dmg"

    # Cleanup removes decoded keys and is safe to repeat.
    state.mkdir()
    for f in ["developer-id.p12", "AuthKey.p8", "keychain-pass", "identity"]:
        (state / f).write_text("dummy")
    for _ in range(2):
        code, out = run([signing, "cleanup"], env)
        assert code == 0, out
        assert list(state.iterdir()) == []

print("test-macos-release: OK")

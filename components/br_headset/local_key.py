"""Generate one installation-specific development key, never a shared default."""
from pathlib import Path
import os
import secrets
import sys

directory = Path(sys.argv[1])
if not directory.exists():
    # In someone else's project, Git would otherwise offer the key for the next commit.
    directory.mkdir(mode=0o700)
    (directory / ".gitignore").write_text("*\n", encoding="ascii")
key = directory / "private_wrap.h"
if directory.is_symlink() or key.is_symlink():
    raise SystemExit("Refusing a symlinked key or directory")
if not key.exists():
    handle = os.open(key, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(handle, "w", encoding="ascii") as out:
        numbers = ",".join(map(str, secrets.token_bytes(16)))
        out.write("static const uint8_t bond_wrap[16]={" + numbers + "};\n")
if not key.is_file() or not key.stat().st_size or (os.name == "posix" and key.stat().st_mode & 0o077):
    raise SystemExit("Expected a private local key file")

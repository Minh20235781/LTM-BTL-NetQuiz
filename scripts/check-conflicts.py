"""Fail early when tracked/project source files contain unresolved Git conflicts."""
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
files = subprocess.check_output(
    ["git", "ls-files", "--cached", "--others", "--exclude-standard", "-z"], cwd=root
)
errors = []
for name in sorted(set(files.split(b"\0")) - {b""}):
    path = root / name.decode("utf-8")
    if not path.is_file():
        continue
    data = path.read_bytes()
    if b"\0" in data:
        continue
    for number, line in enumerate(data.splitlines(), 1):
        if line.startswith((b"<<<<<<< ", b">>>>>>> ", b"||||||| ")) or line == b"=======":
            errors.append(f"{path.relative_to(root)}:{number}: unresolved Git conflict marker")

if errors:
    print("\n".join(errors), file=sys.stderr)
    sys.exit(1)
print("No unresolved Git conflict markers.")

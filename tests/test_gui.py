import os
import subprocess
from helpers import ROOT, server

with server() as port:
    env = os.environ.copy()
    env["G_DEBUG"] = "fatal-warnings"
    # Xvfb has no desktop accessibility bus. Disable only the GTK3 AT-SPI
    # bridge for this smoke-test process; keep other GTK warnings fatal.
    env["NO_AT_BRIDGE"] = "1"
    env["GDK_BACKEND"] = "x11"
    subprocess.run([
        "xvfb-run", "-a", str(ROOT / "bin/exam_client"), "--smoke", "127.0.0.1", str(port)
    ], cwd=ROOT, env=env, check=True, timeout=20)
print("GTK smoke passed: window/dashboard creation and worker-thread TCP exchange.")

import os
import subprocess
from helpers import ROOT, server

with server() as port:
    env = os.environ.copy()
    env["G_DEBUG"] = "fatal-warnings"
    subprocess.run([
        "xvfb-run", "-a", str(ROOT / "bin/exam_client"), "--smoke", "127.0.0.1", str(port)
    ], cwd=ROOT, env=env, check=True, timeout=20)
print("GTK smoke passed: window/dashboard creation and worker-thread TCP exchange.")

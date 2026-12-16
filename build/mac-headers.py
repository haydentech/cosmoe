"""Expose Haiku headers to Clang without shadowing lower-case SDK headers."""
import json
from pathlib import Path
import sys

# The virtual directories must stay empty. A failed case-sensitive
# lookup then continues down Clang's search path, even on default APFS.
root = Path(sys.argv[1])
roots = []
for directory in sys.argv[2:]:
    (root / directory).mkdir(parents=True, exist_ok=True)  # Meson checks -I paths
    source = Path(__file__).resolve().parents[1] / directory
    for header in sorted(source.rglob("*.h")):
        roots.append({
            "type": "file",
            "name": str(root / directory / header.relative_to(source)),
            "external-contents": str(header),
        })
json.dump({"version": 0, "case-sensitive": True, "roots": roots}, sys.stdout)

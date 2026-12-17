Usage Examples:
```bash
./run_unit_tests.sh                  # Run all tests
./run_unit_tests.sh --list           # List all available tests
./run_unit_tests.sh Storage          # Run all storage suite tests
./run_unit_tests.sh BPath            # Run the BPath tests
```

Run standalone unit tests that exercise the Cosmoe low-level routines:
```bash
./run_kernel_tests.sh
```

### macOS

After `make`, run `make test` for the non-interactive checks. Run the kit tests
from a logged-in desktop session. To use the shipped MIME data without installing
Cosmoe, run these commands from the repository root.

```bash
db="$PWD/builddir/test-mime-db"
sh data/install_mime_db.sh "$PWD/src/data/mime_db" \
    "$PWD/builddir/src/bin/rc/rc-bootstrap" "$PWD/builddir/mime_db_builder" \
    "$PWD/builddir" "$db"
mkdir -p builddir/home
HOME="$PWD/builddir/home" COSMOE_SYSTEM_MIME_DB="$db" ./run_unit_tests.sh -v2
```

The Linux query engine depends on inotify and Linux extended attributes.
On macOS the query tests check predicate construction, parameter handling and
the `B_NOT_SUPPORTED` result for snapshot and live fetches.

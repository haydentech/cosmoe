#!/bin/sh
# Smoke-test App Kit scripting via hey against real Cosmoe applications.

set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
BUILD_SUBDIR="${COSMOE_BUILD_DIR:-builddir}"
BUILD_DIR="$SCRIPT_DIR/$BUILD_SUBDIR"
HEY="$BUILD_DIR/hey"
TEST_TIMEOUT="${COSMOE_SCRIPTING_TEST_TIMEOUT:-8s}"
START_TIMEOUT_SECONDS="${COSMOE_SCRIPTING_START_TIMEOUT:-10}"
KEEP_LOGS="${COSMOE_SCRIPTING_KEEP_LOGS:-0}"

if [ ! -d "$BUILD_DIR" ]; then
	echo "Error: Build directory $BUILD_DIR not found"
	echo "Set COSMOE_BUILD_DIR to the Meson build directory you want to test"
	exit 1
fi

if [ ! -x "$HEY" ]; then
	echo "Error: hey binary $HEY not found or not executable"
	echo "Please build the project first: ninja -C $BUILD_SUBDIR hey"
	exit 1
fi

if ! command -v timeout >/dev/null 2>&1; then
	echo "Error: timeout command is required"
	exit 1
fi

if [ -z "${DISPLAY:-}" ] && [ -z "${WAYLAND_DISPLAY:-}" ]; then
	echo "No DISPLAY or WAYLAND_DISPLAY is set; scripting app smoke tests skipped"
	exit 77
fi

# Prefer just-built libraries over installed copies.
export LD_LIBRARY_PATH="$BUILD_DIR:$BUILD_DIR/src/kits${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

LOG_DIR="$(mktemp -d "${TMPDIR:-/tmp}/cosmoe-scripting-tests.XXXXXX")"
launched_pids=""
passed=0
failed=0
skipped=0
launched_team=""

cleanup()
{
	for pid in $launched_pids; do
		if kill -0 "$pid" >/dev/null 2>&1; then
			timeout 3s "$HEY" "$pid" QUIT >/dev/null 2>&1 || kill "$pid" >/dev/null 2>&1 || true
		fi
	done

	for pid in $launched_pids; do
		wait "$pid" >/dev/null 2>&1 || true
	done

	if [ "$KEEP_LOGS" != "1" ]; then
		rm -rf "$LOG_DIR"
	else
		echo "Application logs kept in $LOG_DIR"
	fi
}
trap cleanup EXIT

record_pass()
{
	echo "PASS: $1"
	passed=$((passed + 1))
}

record_fail()
{
	echo "FAIL: $1"
	failed=$((failed + 1))
}

record_skip()
{
	echo "SKIP: $1"
	skipped=$((skipped + 1))
}

run_hey()
{
	__hey_team="$1"
	shift
	__hey_output="$(timeout "$TEST_TIMEOUT" "$HEY" "$__hey_team" "$@" 2>&1)"
	__hey_status=$?
	return "$__hey_status"
}

expect_hey()
{
	__expect_label="$1"
	__expect_team="$2"
	__expect_expected="$3"
	shift 3

	if ! run_hey "$__expect_team" "$@"; then
		record_fail "$__expect_label"
		printf '%s\n' "$__hey_output" | sed 's/^/  /'
		return 1
	fi

	if [ -n "$__expect_expected" ] &&
			! printf '%s\n' "$__hey_output" | grep -Eq "$__expect_expected"; then
		record_fail "$__expect_label"
		echo "  Expected pattern: $__expect_expected"
		printf '%s\n' "$__hey_output" | sed 's/^/  /'
		return 1
	fi

	record_pass "$__expect_label"
	return 0
}

launch_app()
{
	__launch_app_name="$1"
	__launch_app_path="$BUILD_DIR/src/apps/$__launch_app_name"
	__launch_log_path="$LOG_DIR/$__launch_app_name.log"
	launched_team=""

	if [ ! -x "$__launch_app_path" ]; then
		record_skip "$__launch_app_name executable not found"
		return 1
	fi

	"$__launch_app_path" >"$__launch_log_path" 2>&1 &
	__launch_pid=$!
	if [ -n "$launched_pids" ]; then
		launched_pids="$launched_pids $__launch_pid"
	else
		launched_pids="$__launch_pid"
	fi

	__launch_deadline=$(($(date +%s) + START_TIMEOUT_SECONDS))
	while [ "$(date +%s)" -lt "$__launch_deadline" ]; do
		if ! kill -0 "$__launch_pid" >/dev/null 2>&1; then
			record_fail "$__launch_app_name exited during startup"
			sed 's/^/  /' "$__launch_log_path"
			return 1
		fi

		if run_hey "$__launch_pid" COUNT Window &&
				printf '%s\n' "$__hey_output" | grep -Eq '"result" \(B_INT32_TYPE\)'; then
			launched_team="$__launch_pid"
			return 0
		fi

		sleep 0.2
	done

	record_fail "$__launch_app_name did not answer hey within ${START_TIMEOUT_SECONDS}s"
	sed 's/^/  /' "$__launch_log_path"
	return 1
}

test_common_app_suite()
{
	__common_app_name="$1"
	__common_team="$2"

	expect_hey "$__common_app_name GETSUITES" "$__common_team" 'B_REPLY' GETSUITES
	expect_hey "$__common_app_name COUNT Window" "$__common_team" '"result" \(B_INT32_TYPE\)' COUNT Window
}

test_window_suite()
{
	__window_app_name="$1"
	__window_team="$2"

	expect_hey "$__window_app_name GET Title OF Window 0" "$__window_team" '"result" \(B_STRING_TYPE\)' GET Title OF Window 0
	expect_hey "$__window_app_name GET Frame OF Window 0" "$__window_team" '"result" \(B_RECT_TYPE\) : BRect\(' GET Frame OF Window 0
}

test_set_title_suite()
{
	__title_app_name="$1"
	__title_team="$2"
	__title="Cosmoe scripting test - $__title_app_name"

	expect_hey "$__title_app_name SET Title OF Window 0" "$__title_team" 'B_REPLY' SET Title OF Window 0 TO "$__title"
	expect_hey "$__title_app_name verify Title" "$__title_team" "$__title" GET Title OF Window 0
}

test_output_mode()
{
	__output_app_name="$1"
	__output_team="$2"

	if ! __output="$(timeout "$TEST_TIMEOUT" "$HEY" -o "$__output_team" GET Frame OF Window 0 2>&1)"; then
		record_fail "$__output_app_name hey -o Frame"
		printf '%s\n' "$__output" | sed 's/^/  /'
		return 1
	fi

	if ! printf '%s\n' "$__output" | grep -Eq '^BRect\('; then
		record_fail "$__output_app_name hey -o Frame"
		printf '%s\n' "$__output" | sed 's/^/  /'
		return 1
	fi

	record_pass "$__output_app_name hey -o Frame"
}

run_app_tests()
{
	__run_app_name="$1"
	__run_mode="$2"

	echo ""
	echo "Running scripting tests for $__run_app_name"
	echo "----------------------------------------"
	if ! launch_app "$__run_app_name"; then
		return
	fi
	__run_team="$launched_team"

	test_common_app_suite "$__run_app_name" "$__run_team"

	case "$__run_mode" in
		full)
			test_window_suite "$__run_app_name" "$__run_team"
			test_set_title_suite "$__run_app_name" "$__run_team"
			test_output_mode "$__run_app_name" "$__run_team"
			;;
		window)
			test_window_suite "$__run_app_name" "$__run_team"
			;;
		app)
			;;
		*)
			record_fail "$__run_app_name has unknown test mode '$__run_mode'"
			;;
	esac
}

if [ -n "${COSMOE_SCRIPTING_APPS:-}" ]; then
	apps="$COSMOE_SCRIPTING_APPS"
else
	apps="Terminal StyledEdit DeskCalc"
fi

echo "Using build directory: $BUILD_DIR"
echo "Using hey: $HEY"
echo "Using logs: $LOG_DIR"

for app in $apps; do
	case "$app" in
		Terminal) app_mode=full ;;
		*) app_mode=window ;;
	esac
	run_app_tests "$app" "$app_mode"
done

echo ""
echo "Scripting test summary"
echo "----------------------"
echo "Passed:  $passed"
echo "Failed:  $failed"
echo "Skipped: $skipped"

if [ "$failed" -gt 0 ]; then
	exit 1
fi

exit 0
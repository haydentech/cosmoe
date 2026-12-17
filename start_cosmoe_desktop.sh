#!/bin/sh

# -----------------------------------------------------------------------------
# Start a Cosmoe desktop in a labwc instance
#
# This is useful for developing/testing Cosmoe in a full Desktop setup without
# logging out of your normal desktop session.
#
# Requirements:
#   labwc
# -----------------------------------------------------------------------------

set -eu

# Clean up any stale Tracker and Deskbar instances that might be running
killall Tracker Deskbar 2>/dev/null || true

if ! command -v labwc >/dev/null 2>&1; then
    install_hint="Install labwc using your distribution's package manager"

    if [ -r /etc/os-release ]; then
        . /etc/os-release
        distro_ids="${ID:-} ${ID_LIKE:-}"
        case " $distro_ids " in
            *" ubuntu "*|*" debian "*)
                install_hint="$install_hint:\nsudo apt install labwc"
                ;;
            *" fedora "*|*" rhel "*)
                install_hint="$install_hint:\nsudo dnf install labwc"
                ;;
            *" arch "*)
                install_hint="$install_hint:\nsudo pacman -S labwc"
                ;;
            *" freebsd "*)
                install_hint="$install_hint:\nsudo pkg install labwc"
                ;;
        esac
    fi

    echo "labwc is required, but was not found." >&2
    echo >&2
    printf '%b\n' "$install_hint" >&2
    exit 1
fi

SOCKET_FILE="$(mktemp "${XDG_RUNTIME_DIR:-/tmp}/labwc-socket.XXXXXX")"
STARTUP_SCRIPT="$(mktemp "${XDG_RUNTIME_DIR:-/tmp}/labwc-startup.XXXXXX")"
APP_PID_FILE="$(mktemp "${XDG_RUNTIME_DIR:-/tmp}/labwc-app-pids.XXXXXX")"

kill_pid_if_alive() {
    _kill_pid="$1"
    _kill_signal="${2:-TERM}"

    if [ -n "$_kill_pid" ] && kill -0 "$_kill_pid" 2>/dev/null; then
        kill "-$_kill_signal" "$_kill_pid" 2>/dev/null || true
    fi
}

kill_wayland_processes() {
    _target_display="$1"
    _pid=

    [ -n "$_target_display" ] || return 0

    for env_file in /proc/[0-9]*/environ; do
        [ -r "$env_file" ] || continue

        if ! cat "$env_file" 2>/dev/null | tr '\0' '\n' | grep -qx "WAYLAND_DISPLAY=$_target_display"; then
            continue
        fi

        _pid="${env_file#/proc/}"
        _pid="${_pid%/environ}"

        # Skip our own shell process and avoid noisy failures.
        [ "$_pid" = "$$" ] && continue
        kill_pid_if_alive "$_pid" "TERM"
    done

    sleep 0.2

    for env_file in /proc/[0-9]*/environ; do
        [ -r "$env_file" ] || continue

        if ! cat "$env_file" 2>/dev/null | tr '\0' '\n' | grep -qx "WAYLAND_DISPLAY=$_target_display"; then
            continue
        fi

        _pid="${env_file#/proc/}"
        _pid="${_pid%/environ}"
        [ "$_pid" = "$$" ] && continue
        kill_pid_if_alive "$_pid" "KILL"
    done
}

cleanup() {
    wayland_display=""

    if [ -s "$SOCKET_FILE" ]; then
        wayland_display="$(head -n 1 "$SOCKET_FILE" || true)"
    fi

    if [ -s "$APP_PID_FILE" ]; then
        while IFS= read -r pid; do
            case "$pid" in
                ''|*[!0-9]*) continue ;;
            esac
            kill_pid_if_alive "$pid" "TERM"
        done <"$APP_PID_FILE"
    fi

    if [ -n "${labwc_pid:-}" ]; then
        kill "$labwc_pid" 2>/dev/null || true

        _cleanup_count=0
        while [ "$_cleanup_count" -lt 20 ] &&
              kill -0 "$labwc_pid" 2>/dev/null; do
            sleep 0.1
            _cleanup_count=$((_cleanup_count + 1))
        done

        kill -KILL "$labwc_pid" 2>/dev/null || true
    fi

    if [ -s "$APP_PID_FILE" ]; then
        while IFS= read -r pid; do
            case "$pid" in
                ''|*[!0-9]*) continue ;;
            esac
            kill_pid_if_alive "$pid" "KILL"
        done <"$APP_PID_FILE"
    fi

    kill_wayland_processes "$wayland_display"
    rm -f "$SOCKET_FILE" "$STARTUP_SCRIPT" "$APP_PID_FILE"
}

trap cleanup EXIT

cat >"$STARTUP_SCRIPT" <<'EOF'
#!/bin/sh

set -eu

printf '%s\n' "${WAYLAND_DISPLAY:-}" >"$LABWC_SOCKET_FILE"

touch "$LABWC_APP_PID_FILE"

if ! grep -qF "Tracker" ~/.config/labwc/autostart 2>/dev/null; then
    Tracker &
    echo "$!" >>"$LABWC_APP_PID_FILE"
fi

if ! grep -qF "Deskbar" ~/.config/labwc/autostart 2>/dev/null; then
    Deskbar &
    echo "$!" >>"$LABWC_APP_PID_FILE"
fi

if ! grep -qF "Terminal" ~/.config/labwc/autostart 2>/dev/null; then
    Terminal &
    echo "$!" >>"$LABWC_APP_PID_FILE"
fi

EOF

chmod +x "$STARTUP_SCRIPT"

echo "Starting labwc..."

LABWC_SOCKET_FILE="$SOCKET_FILE" LABWC_APP_PID_FILE="$APP_PID_FILE" labwc -s "$STARTUP_SCRIPT" &
labwc_pid=$!

_wait_count=0
while [ "$_wait_count" -lt 50 ]; do
    if [ -s "$SOCKET_FILE" ]; then
        break
    fi
    if ! kill -0 "$labwc_pid" 2>/dev/null; then
        echo "labwc exited before reporting WAYLAND_DISPLAY" >&2
        wait "$labwc_pid"
    fi
    sleep 0.1
    _wait_count=$((_wait_count + 1))
done

if [ ! -s "$SOCKET_FILE" ]; then
    echo "Timed out waiting for labwc to report WAYLAND_DISPLAY" >&2
    exit 1
fi


echo
echo
echo "labwc environment is now running as pid $labwc_pid."
echo "Press Ctrl+C to terminate."

wait "$labwc_pid"

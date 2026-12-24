#!/bin/sh
# cosmoe-appimage.sh
#
# Packs a Cosmoe application into a Linux AppImage.  The makefile-engine runs
# this for `make appimage`; other build systems can call it the same way.
#
# usage: cosmoe-appimage.sh [OPTIONS] APP_BINARY
#
# Options:
#   --name NAME         Application name (default: binary file name)
#   --mime-sig SIG      Application signature, e.g. application/x-vnd.Cosmoe-Foo
#   --version VERSION   Version string for the file name and desktop entry
#   --icon FILE         PNG icon for the application
#   --rsrc FILE         Compiled .rsrc file to take the icon from
#   --categories CATS   Desktop categories (default: Utility;)
#   --prefix DIR        Cosmoe install root (default: $COSMOE_INSTALL_ROOT or
#                       /usr/local)
#   --lib-dir DIR       Directory with Cosmoe libraries (default: detect under
#                       --prefix)
#   --work-dir DIR      Working directory for the AppDir (default:
#                       ./appimage-build/NAME)
#   --output FILE       Output AppImage (default:
#                       ./NAME-VERSION-ARCH.AppImage)
#   --tools-dir DIR     Cache for linuxdeploy and appimagetool (default:
#                       $XDG_CACHE_HOME/cosmoe-appimage or ~/.cache/...)
#   --appdir-only       Create the AppDir, then stop before bundling libraries
#   --help              Show this text
#
# Environment:
#   COSMOE_INSTALL_ROOT, COSMOE_LIB_ROOT, COSMOE_APPIMAGE_TOOLS_DIR,
#   COSMOE_APPIMAGE_LINUXDEPLOY_TAG, COSMOE_APPIMAGE_APPIMAGETOOL_TAG

set -eu

usage()
{
	awk 'NR > 1 && !/^#/ { exit } NR > 1 { sub(/^# ?/, ""); print }' "$0"
}

die()
{
	echo "cosmoe-appimage: $*" >&2
	exit 1
}

name=
mime_sig=
version=1.0
icon_path=
rsrc_path=
categories='Utility;'
prefix=${COSMOE_INSTALL_ROOT:-/usr/local}
lib_dir=${COSMOE_LIB_ROOT:-}
work_dir=
output=
tools_dir=${COSMOE_APPIMAGE_TOOLS_DIR:-}
appdir_only=no

while [ $# -gt 0 ]; do
	case "$1" in
		--name) name=$2; shift 2 ;;
		--name=*) name=${1#*=}; shift ;;
		--mime-sig) mime_sig=$2; shift 2 ;;
		--mime-sig=*) mime_sig=${1#*=}; shift ;;
		--version) version=$2; shift 2 ;;
		--version=*) version=${1#*=}; shift ;;
		--icon) icon_path=$2; shift 2 ;;
		--icon=*) icon_path=${1#*=}; shift ;;
		--rsrc) rsrc_path=$2; shift 2 ;;
		--rsrc=*) rsrc_path=${1#*=}; shift ;;
		--categories) categories=$2; shift 2 ;;
		--categories=*) categories=${1#*=}; shift ;;
		--prefix) prefix=$2; shift 2 ;;
		--prefix=*) prefix=${1#*=}; shift ;;
		--lib-dir) lib_dir=$2; shift 2 ;;
		--lib-dir=*) lib_dir=${1#*=}; shift ;;
		--work-dir) work_dir=$2; shift 2 ;;
		--work-dir=*) work_dir=${1#*=}; shift ;;
		--output) output=$2; shift 2 ;;
		--output=*) output=${1#*=}; shift ;;
		--tools-dir) tools_dir=$2; shift 2 ;;
		--tools-dir=*) tools_dir=${1#*=}; shift ;;
		--appdir-only) appdir_only=yes; shift ;;
		--help|-h) usage; exit 0 ;;
		--) shift; break ;;
		-*) die "unknown option: $1" ;;
		*) break ;;
	esac
done

if [ $# -ne 1 ]; then
	usage >&2
	exit 2
fi

case "$(uname -s)" in
	Linux) ;;
	*) die "AppImage output is only supported on Linux" ;;
esac

app_binary=$1
if [ ! -f "$app_binary" ]; then
	die "application binary not found: $app_binary"
fi
case "$app_binary" in
	/*) ;;
	*) app_binary="$PWD/$app_binary" ;;
esac

if [ -z "$name" ]; then
	name=$(basename "$app_binary")
fi

case "$(uname -m)" in
	x86_64) arch=x86_64 ;;
	i?86) arch=i686 ;;
	aarch64|arm64) arch=aarch64 ;;
	armv7l|armv7*) arch=armhf ;;
	*) die "unsupported architecture: $(uname -m)" ;;
esac

prefix=${prefix%/}
[ -n "$prefix" ] || prefix=/

# Find the Cosmoe libraries: the install layout is either lib, lib64, or a
# multiarch lib directory such as lib/x86_64-linux-gnu.
if [ -z "$lib_dir" ]; then
	for candidate in "$prefix/lib" "$prefix/lib64" "$prefix/lib"/*; do
		if [ -e "$candidate/libbe.so" ]; then
			lib_dir=$candidate
			break
		fi
	done
fi
[ -n "$lib_dir" ] || die "cannot find libbe.so under $prefix; use --lib-dir"
[ -e "$lib_dir/libbe.so" ] || die "libbe.so not found in $lib_dir"
lib_dir=${lib_dir%/}

data_dir="$prefix/share/cosmoe"
[ -d "$data_dir" ] || die "Cosmoe data directory not found: $data_dir"

if [ -z "$mime_sig" ]; then
	mime_sig="application/x-vnd.Cosmoe-$name"
fi
# Strip optional quotes, as makefile variables often include them.
mime_sig=$(printf '%s' "$mime_sig" | sed "s/^[\"']//; s/[\"']$//")
desktop_id=${mime_sig#application/}
desktop_id=$(printf '%s' "$desktop_id" | sed 's/[^[:alnum:]._-]/-/g')
[ -n "$desktop_id" ] || desktop_id="x-vnd.Cosmoe-$name"

icon_name=$(printf '%s' "$name" | tr 'A-Z' 'a-z' | sed 's/[^[:alnum:]._-]/-/g')
version_tag=$(printf '%s' "$version" | tr -c '[:alnum:]._+-' '-')

if [ -z "$work_dir" ]; then
	work_dir="$PWD/appimage-build/$name"
fi
if [ -z "$output" ]; then
	output="$PWD/$name-$version_tag-$arch.AppImage"
fi
if [ -z "$tools_dir" ]; then
	tools_dir="${XDG_CACHE_HOME:-${HOME:-/tmp}/.cache}/cosmoe-appimage"
fi

appdir="$work_dir/AppDir"
gen_dir="$work_dir/gen"

rm -rf "$appdir" "$gen_dir"
mkdir -p "$appdir/usr/bin" "$appdir/usr/lib" \
	"$appdir/usr/share/cosmoe/locale/catalogs" \
	"$appdir/usr/share/fonts" "$appdir/etc/fonts" \
	"$appdir/usr/share/doc/$icon_name" "$gen_dir"

install -m 0755 "$app_binary" "$appdir/usr/bin/$name"

# ---- Cosmoe libraries ------------------------------------------------------

is_cosmoe_lib()
{
	case "$1" in
		libbe.so|libbe.so.*|libcosmoe-*.so|libcosmoe-*.so.*|\
		libtracker.so|libtracker.so.*|libgame.so|libgame.so.*|\
		libopengl.so|libopengl.so.*|libbnetapi.so|libbnetapi.so.*|\
		libdecorator.so|libdecorator.so.*|libnetservices*.so*|\
		libmedia.so|libmedia.so.*|libnetwork.so|libnetwork.so.*)
			return 0
			;;
	esac
	return 1
}

copy_lib()
{
	lib_name=$1
	[ -e "$appdir/usr/lib/$lib_name" ] && return 0
	[ -e "$lib_dir/$lib_name" ] || return 1
	real=$(readlink -f "$lib_dir/$lib_name")
	install -m 0755 "$real" "$appdir/usr/lib/$lib_name"
}

# The display backends are loaded with dlopen(), so they are not NEEDED by the
# application or by libbe.
for extra_lib in libcosmoe-x11.so libcosmoe-wayland.so; do
	copy_lib "$extra_lib" || true
done

# Copy every Cosmoe library the application and the copied libraries need.
while :; do
	changed=no
	for file in "$appdir/usr/bin/$name" "$appdir"/usr/lib/*.so "$appdir"/usr/lib/*.so.*; do
		[ -f "$file" ] || continue
		for needed in $(readelf -d "$file" 2>/dev/null \
			| sed -n 's/.*NEEDED.*\[\(lib[^]]*\)\].*/\1/p'); do
			is_cosmoe_lib "$needed" || continue
			if [ ! -e "$appdir/usr/lib/$needed" ] && copy_lib "$needed"; then
				changed=yes
			fi
		done
	done
	[ "$changed" = no ] && break
done

# Add-ons: the control looks and image translators.
if [ -d "$lib_dir/addons" ]; then
	cp -a "$lib_dir/addons" "$appdir/usr/lib/addons"
fi

# ---- Cosmoe data, catalogs and fonts ---------------------------------------

for entry in mime_db mime_db.tar artwork themes "$data_dir"/*.png; do
	[ -e "$entry" ] || continue
	cp -a "$entry" "$appdir/usr/share/cosmoe/"
done

catalog_root="$data_dir/locale/catalogs"
if [ -d "$catalog_root" ]; then
	catalogs="x-vnd.Haiku-libbe x-vnd.Haiku-libtextencoding x-vnd.Haiku-libtracker $desktop_id"
	case "$desktop_id" in
		x-vnd.*) catalogs="$catalogs x.vnd.${desktop_id#x-vnd.}" ;;
	esac
	for catalog in $catalogs; do
		if [ -d "$catalog_root/$catalog" ]; then
			cp -a "$catalog_root/$catalog" \
				"$appdir/usr/share/cosmoe/locale/catalogs/"
		fi
	done
fi

for font_candidate in "$prefix/share/fonts/ttf/cosmoe" \
		"$prefix/share/fonts/ttf/hokku" "$prefix/share/fonts/cosmoe"; do
	if [ -d "$font_candidate" ]; then
		cp -a "$font_candidate" "$appdir/usr/share/fonts/cosmoe"
		break
	fi
done

cat > "$appdir/etc/fonts/fonts.conf" <<'EOF'
<?xml version="1.0"?>
<!DOCTYPE fontconfig SYSTEM "urn:fontconfig:fonts.dtd">
<!-- Cosmoe AppImage: the system fonts plus the bundled Cosmoe fonts. -->
<fontconfig>
	<include ignore_missing="yes">/etc/fonts/fonts.conf</include>
	<dir prefix="relative">../../usr/share/fonts</dir>
	<cachedir prefix="xdg">fontconfig</cachedir>
</fontconfig>
EOF

# ---- Icon and desktop entry ------------------------------------------------

png_is_square()
{
	case "$1" in
		*.png|*.PNG) ;;
		*) return 1 ;;
	esac
	set -- $(od -An -tu1 -j16 -N8 "$1" 2>/dev/null)
	[ $# -eq 8 ] || return 1
	width=$(( $1 * 16777216 + $2 * 65536 + $3 * 256 + $4 ))
	height=$(( $5 * 16777216 + $6 * 65536 + $7 * 256 + $8 ))
	[ "$width" = "$height" ]
}

icon_file=
if [ -n "$icon_path" ] && [ -f "$icon_path" ]; then
	case "$icon_path" in
		*.png|*.PNG)
			if png_is_square "$icon_path"; then
				icon_file="$gen_dir/$icon_name.png"
				cp "$icon_path" "$icon_file"
			fi
			;;
		*.rsrc)
			rsrc_path=$icon_path
			;;
	esac
fi

if [ -z "$icon_file" ] && [ -n "$rsrc_path" ] && [ -f "$rsrc_path" ]; then
	vicn2png=
	for candidate in "$prefix/bin/vicn2png" "$(command -v vicn2png 2>/dev/null || true)"; do
		if [ -n "$candidate" ] && [ -x "$candidate" ]; then
			vicn2png=$candidate
			break
		fi
	done
	if [ -n "$vicn2png" ]; then
		icon_out="$work_dir/icon"
		rm -rf "$icon_out"
		mkdir -p "$icon_out"
		if "$vicn2png" "$rsrc_path" "$icon_out" "$icon_name" >/dev/null 2>&1; then
			for size in 256 512 128 64 48 32 24 22 16; do
				png="$icon_out/hicolor/${size}x${size}/apps/$icon_name.png"
				if [ -f "$png" ] && png_is_square "$png"; then
					icon_file="$gen_dir/$icon_name.png"
					cp "$png" "$icon_file"
					break
				fi
			done
		fi
	fi
fi

if [ -z "$icon_file" ]; then
	# An icon already installed for this app, if any.
	for size in 256 128 512 64 48 32; do
		installed_icon="$prefix/share/icons/hicolor/${size}x${size}/apps/$icon_name.png"
		if [ -f "$installed_icon" ] && png_is_square "$installed_icon"; then
			icon_file="$gen_dir/$icon_name.png"
			cp "$installed_icon" "$icon_file"
			break
		fi
	done
fi

if [ -z "$icon_file" ] && [ -f "$data_dir/icon_window.png" ]; then
	icon_file="$gen_dir/$icon_name.png"
	cp "$data_dir/icon_window.png" "$icon_file"
fi

if [ -z "$icon_file" ]; then
	# appimagetool wants an icon; provide a simple placeholder.
	icon_file="$gen_dir/$icon_name.svg"
	cat > "$icon_file" <<EOF
<svg xmlns="http://www.w3.org/2000/svg" width="64" height="64">
	<rect width="64" height="64" rx="12" fill="#3a7bd5"/>
	<text x="32" y="42" font-family="sans-serif" font-size="28" fill="#ffffff" text-anchor="middle">$name</text>
</svg>
EOF
fi

desktop_file="$gen_dir/$desktop_id.desktop"
cat > "$desktop_file" <<EOF
[Desktop Entry]
Type=Application
Version=1.0
Name=$name
Exec=$name
Icon=$icon_name
Terminal=false
Categories=$categories
StartupNotify=true
StartupWMClass=$desktop_id
X-AppImage-Name=$name
X-AppImage-Version=$version
EOF

# ---- AppRun ----------------------------------------------------------------

write_apprun()
{
	cat > "$1" <<EOF
#!/bin/sh
HERE=\$(dirname "\$(readlink -f "\$0")")
export FONTCONFIG_FILE="\$HERE/etc/fonts/fonts.conf"
# Extended attributes do not survive the AppImage filesystem, so unpack the
# MIME database into a writable directory and point Cosmoe at it.
if [ -f "\$HERE/usr/share/cosmoe/mime_db.tar" ]; then
	CACHE="\${XDG_CACHE_HOME:-\$HOME/.cache}/cosmoe-appimage/$name"
	MIMEDIR="\$CACHE/mime_db"
	if rm -rf "\$MIMEDIR" && mkdir -p "\$MIMEDIR" \\
		&& tar --xattrs -xf "\$HERE/usr/share/cosmoe/mime_db.tar" -C "\$MIMEDIR" 2>/dev/null; then
		export COSMOE_SYSTEM_MIME_DB="\$MIMEDIR"
	else
		export COSMOE_SYSTEM_MIME_DB="\$HERE/usr/share/cosmoe/mime_db"
	fi
fi
exec "\$HERE/usr/bin/$name" "\$@"
EOF
	chmod +x "$1"
}

if [ "$appdir_only" = yes ]; then
	write_apprun "$appdir/AppRun"
	cp "$desktop_file" "$appdir/$desktop_id.desktop"
	cp "$icon_file" "$appdir/$(basename "$icon_file")"
	echo "Created AppDir: $appdir"
	exit 0
fi

write_apprun "$gen_dir/AppRun"

# ---- Bundle external libraries and pack ------------------------------------

for tool in curl readelf; do
	command -v "$tool" >/dev/null 2>&1 || die "required tool not found: $tool"
done

linuxdeploy_tag=${COSMOE_APPIMAGE_LINUXDEPLOY_TAG:-1-alpha-20251107-1}
appimagetool_tag=${COSMOE_APPIMAGE_APPIMAGETOOL_TAG:-1.9.1}

mkdir -p "$tools_dir"
fetch_tool()
{
	tool_name=$1
	url=$2
	tool_path="$tools_dir/$tool_name"
	if [ ! -x "$tool_path" ]; then
		curl -fsSL "$url" -o "$tool_path.part"
		chmod +x "$tool_path.part"
		mv "$tool_path.part" "$tool_path"
	fi
}

fetch_tool linuxdeploy \
	"https://github.com/linuxdeploy/linuxdeploy/releases/download/$linuxdeploy_tag/linuxdeploy-$arch.AppImage"
fetch_tool appimagetool \
	"https://github.com/AppImage/appimagetool/releases/download/$appimagetool_tag/appimagetool-$arch.AppImage"

APPIMAGE_EXTRACT_AND_RUN=1
export APPIMAGE_EXTRACT_AND_RUN

ldroot="$tools_dir/linuxdeploy-root"
if [ ! -x "$ldroot/AppRun" ]; then
	( cd "$tools_dir" && rm -rf squashfs-root \
		&& ./linuxdeploy --appimage-extract >/dev/null \
		&& mv squashfs-root linuxdeploy-root )
fi
patchelf=$(find "$ldroot" -name patchelf -type f | head -n 1)
[ -n "$patchelf" ] || die "patchelf not found in linuxdeploy"

# linuxdeploy appends $ORIGIN to a RUNPATH but keeps what is there; reset the
# Cosmoe libraries first so host libraries in the install prefix never win.
for so in "$appdir"/usr/lib/*.so "$appdir"/usr/lib/*.so.*; do
	[ -f "$so" ] || continue
	"$patchelf" --set-rpath '$ORIGIN' "$so"
done
"$patchelf" --set-rpath '$ORIGIN/../lib' "$appdir/usr/bin/$name"

deps_only=
if [ -d "$appdir/usr/lib/addons" ]; then
	for so in $(find "$appdir/usr/lib/addons" -type f -name '*.so*'); do
		"$patchelf" --set-rpath '$ORIGIN/../..' "$so"
		deps_only="$deps_only --deploy-deps-only=$so"
	done
fi
for so in "$appdir/usr/lib/libcosmoe-x11.so" "$appdir/usr/lib/libcosmoe-wayland.so"; do
	if [ -f "$so" ]; then
		deps_only="$deps_only --deploy-deps-only=$so"
	fi
done

if command -v strip >/dev/null 2>&1; then
	strip --strip-unneeded "$appdir/usr/bin/$name" 2>/dev/null || true
	find "$appdir/usr/lib" -type f -name '*.so*' \
		-exec strip --strip-unneeded {} \; 2>/dev/null || true
fi

# shellcheck disable=SC2086
NO_STRIP=1 LD_LIBRARY_PATH="$appdir/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
	"$ldroot/AppRun" --appdir "$appdir" \
	--executable "$appdir/usr/bin/$name" $deps_only \
	--desktop-file "$desktop_file" \
	--icon-file "$icon_file" \
	--custom-apprun "$gen_dir/AppRun"

# Make sure the desktop entry and icon are at the AppDir root for appimagetool.
cp "$desktop_file" "$appdir/$desktop_id.desktop"
cp "$icon_file" "$appdir/$(basename "$icon_file")"

mkdir -p "$(dirname "$output")"
rm -f "$output"
ARCH="$arch" "$tools_dir/appimagetool" --no-appstream "$appdir" "$output"
echo "Built $output"

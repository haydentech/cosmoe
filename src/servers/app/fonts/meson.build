# Font installation
if is_darwin
    # Get list of all TrueType fonts
    font_files = run_command('sh', '-c', 'cd ttfonts && ls *.ttf', check: true).stdout().strip().split('\n')
    
    # Install fonts to user's Library/Fonts directory
    # Use install script to handle ~/Library/Fonts correctly (even when using sudo)
    meson.add_install_script('sh', '-c', '''
        # Determine the actual user (not root when using sudo)
        if [ -n "$SUDO_USER" ]; then
            ACTUAL_USER="$SUDO_USER"
            USER_HOME=$(eval echo ~$SUDO_USER)
        else
            ACTUAL_USER="$USER"
            USER_HOME="$HOME"
        fi
        
        FONT_DIR="${USER_HOME}/Library/Fonts/Cosmoe"
        echo "Installing Cosmoe fonts to ${FONT_DIR}..."
        
        mkdir -p "${FONT_DIR}"
        
        # Copy all .ttf files
        cp "''' + meson.current_source_dir() + '''/ttfonts/"*.ttf "${FONT_DIR}/"
        
        # Set ownership to actual user
        if [ -n "$SUDO_USER" ]; then
            chown -R "$ACTUAL_USER" "${FONT_DIR}"
        fi
        
        echo "Installed ''' + font_files.length().to_string() + ''' fonts to ${FONT_DIR}"
    ''')
endif

# On Linux and BSD, fontconfig scans the system fonts directory.
# Install Cosmoe's bundled fonts there. FreeBSD uses a capital TTF directory.
if is_elf
    font_dir = is_bsd ? 'TTF' : 'ttf'
    install_subdir(
        'ttfonts',
        install_dir: join_paths(get_option('datadir'), 'fonts', font_dir, 'cosmoe'),
        strip_directory: true,
    )

    # Refresh the fontconfig cache so new fonts show up right away.
    # Staged (DESTDIR) installs must not touch the host cache.
    meson.add_install_script('sh', '-c',
        'if [ "$MESON_INSTALL_DESTDIR_PREFIX" = "$MESON_INSTALL_PREFIX" ]; then ' +
        'if command -v fc-cache >/dev/null 2>&1; then ' +
        'if [ "$(id -u)" -eq 0 ]; then fc-cache -f; ' +
        'elif command -v sudo >/dev/null 2>&1; then sudo fc-cache -f; ' +
        'else echo "Run sudo fc-cache -f to refresh the font cache." >&2; fi; ' +
        'else echo "fc-cache is unavailable; the font cache was not refreshed." >&2; fi; ' +
        'fi')
endif

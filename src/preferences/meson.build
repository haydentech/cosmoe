subdir('appearance')
subdir('datatranslations')
subdir('time')

if is_linux or is_bsd
    subdir('backgrounds')
	subdir('tracker')
	subdir('deskbar')
	subdir('filetypes')
    subdir('sounds')
	subdir('keymap')
    subdir('locale')
    subdir('network')
    if is_linux or build_system == 'freebsd'
        subdir('bluetooth')
    endif
endif
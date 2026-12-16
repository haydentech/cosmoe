# Keep local headers out of the system search path on case-insensitive APFS.
executable(
	'bitmap_drawing',
	'main.cpp',
	dependencies: [dep_libroot, dep_libbe],
	implicit_include_directories: not is_darwin,
	include_directories: common_inc,
	link_with: lib_libbe,
	install: false,
)
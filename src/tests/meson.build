# Tests
subdir('system')
subdir('servers/app')

# Build kit tests and UnitTester whenever betest/cppunit are available.
if have_betest
  subdir('kits')

  # Build the main UnitTester executable
  srcs_unittester = files(
    'UnitTester.cpp',
  )
  if is_darwin
    srcs_unittester += files('macos_unit_tester.mm')
  endif

  executable(
    'UnitTester',
    srcs_unittester,
    include_directories: [common_inc, cppunit_inc],
    dependencies: [dep_libroot, dep_betest],
    link_with: [lib_libbe, lib_localestub] + lib_macmain_export,
    install: false
  )
elif unit_tests_enabled
  message('betest/cppunit not available - skipping kit tests and UnitTester')
endif

# BPath Windows Test - standalone test for Windows path handling
if is_windows
  executable(
    'BPathTest',
    'kits/storage/BPathTest.cpp',
    include_directories: common_inc,
    dependencies: dep_libroot,
    link_with: [lib_libbe, lib_localestub],
    install: false,
  )
endif

if is_darwin
  mac_test = executable('macos_test', 'macos_test.cpp',
    include_directories: common_inc, dependencies: [dep_libbe, dep_libnetapi])
  test('macOS library and Cocoa backend', mac_test, depends: cocoa_backend)
  # Run manually from a logged-in session, since CI may lack WindowServer.
  executable('macos_window_test', 'macos_window_test.cpp',
    include_directories: common_inc, dependencies: dep_libbe)
endif

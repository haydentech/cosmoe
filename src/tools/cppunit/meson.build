# CppUnit test framework library (libbetest)

cppunit_inc = include_directories(
  '../../../headers/tools/cppunit'
)

have_betest = false
dep_betest = disabler()

srcs_libcppunit = files(
  'cppunit/AdditionalMessage.cpp',
  'cppunit/Asserter.cpp',
  'cppunit/BriefTestProgressListener.cpp',
  'cppunit/CompilerOutputter.cpp',
  'cppunit/DefaultProtector.cpp',
  'cppunit/Exception.cpp',
  'cppunit/Message.cpp',
  'cppunit/RepeatedTest.cpp',
  'cppunit/Protector.cpp',
  'cppunit/ProtectorChain.cpp',
  'cppunit/SourceLine.cpp',
  'cppunit/StringTools.cpp',
  'cppunit/SynchronizedObject.cpp',
  'cppunit/Test.cpp',
  'cppunit/TestAssert.cpp',
  'cppunit/TestCase.cpp',
  'cppunit/TestCaseDecorator.cpp',
  'cppunit/TestComposite.cpp',
  'cppunit/TestDecorator.cpp',
  'cppunit/TestFactoryRegistry.cpp',
  'cppunit/TestFailure.cpp',
  'cppunit/TestLeaf.cpp',
  'cppunit/TestNamer.cpp',
  'cppunit/TestPath.cpp',
  'cppunit/TestResult.cpp',
  'cppunit/TestResultCollector.cpp',
  'cppunit/TestRunner.cpp',
  'cppunit/TestSetUp.cpp',
  'cppunit/TestSuccessListener.cpp',
  'cppunit/TestSuite.cpp',
  'cppunit/TestSuiteBuilderContext.cpp',
  'cppunit/TextOutputter.cpp',
  'cppunit/TextTestProgressListener.cpp',
  'cppunit/TextTestResult.cpp',
  'cppunit/TextTestRunner.cpp',
  'cppunit/TypeInfoHelper.cpp',
  'cppunit/UnixDynamicLibraryManager.cpp',
  'cppunit/XmlDocument.cpp',
  'cppunit/XmlElement.cpp',
  'cppunit/XmlOutputter.cpp',
  'cppunit/XmlOutputterHook.cpp',
)

lib_cppunit = static_library(
  'cppunit',
  srcs_libcppunit,
  include_directories: [common_inc, cppunit_inc],
  dependencies: [dep_libroot],
  cpp_args: ['-DBUILDING_CPPUNIT'],
  pic: true,
  install: false
)

dep_cppunit = declare_dependency(
  link_with: lib_cppunit,
  include_directories: cppunit_inc
)

srcs_libbetest = files(
  'BTestCase.cpp',
  'BTestSuite.cpp',
  'SemaphoreSyncObject.cpp',
  'TestAssert.cpp',
  'TestApp.cpp',
  'TestListener.cpp',
  'TestShell.cpp',
  'TestUtils.cpp',
  'ThreadedTestCase.cpp',
  'BetestInit.cpp',
)

lib_betest = shared_library(
  'betest',
  srcs_libbetest,
  include_directories: [common_inc, cppunit_inc],
  dependencies: [dep_libroot],
  link_whole: [lib_cppunit],
  link_with: [lib_libbe],
  install: true,
  install_dir: get_option('libdir')
)

dep_betest = declare_dependency(
  link_with: lib_betest,
  include_directories: cppunit_inc
)
have_betest = true

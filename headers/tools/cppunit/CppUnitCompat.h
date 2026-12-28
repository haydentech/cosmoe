// Compatibility shim for old-style Cosmoe tests.
//
// Old-style tests build a test suite by hand: they provide a static Suite()
// method and fill a CppUnit::TestSuite with CppUnit::TestCaller or
// BThreadedTestCaller objects. New-style tests register themselves with
// CPPUNIT_TEST_SUITE_NAMED_REGISTRATION and only provide getTestSuiteName()
// in their addon.
//
// The dual loader in TestShell.cpp keeps both styles working. This header
// keeps the old-style entry points in one place, so old tests do not depend
// on the exact layout of the new cppunit wrapper.
#ifndef _beos_cppunit_compat_h_
#define _beos_cppunit_compat_h_

#include <cppunit/TestCaller.h>
#include <TestSuite.h>
#include <TestUtils.h>
#include <ThreadedTestCaller.h>
#include <ThreadedTestCase.h>

#endif // _beos_cppunit_compat_h_

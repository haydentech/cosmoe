#import <Foundation/NSProcessInfo.h>

int run_unit_tests(int argc, char** argv);

#include <MacOSCompatibility.h>
int
main(int argc, char** argv)
{
	// Most of the suite runs without a visible window. Keep App Nap from
	// suspending the process in the middle of a timed messaging test.
	NSProcessInfo* process = [NSProcessInfo processInfo];
	id activity = [process beginActivityWithOptions:NSActivityUserInitiatedAllowingIdleSystemSleep
		| NSActivityLatencyCritical reason:@"Running kit tests"];
	int result = run_unit_tests(argc, argv);
	[process endActivity:activity];
	return result;
}

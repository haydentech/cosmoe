/*
*/
#include "mergeapp.h"

#if defined(__APPLE__)
#include <MacOSCompatibility.h>
#endif

int main(int argc, char **argv)
{
	MergeApplication app;	
	
	app.Run();

	return 0;
}

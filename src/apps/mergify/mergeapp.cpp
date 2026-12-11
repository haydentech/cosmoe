#include "mergeapp.h"
#include "mergewindow.h"

#include <Alert.h>


MergeApplication::MergeApplication()
	: BApplication ("application/x-vnd.Cosmoe-Mergify"),
	  fWindow(NULL)
{
	BRect rect(20, 20, 780, 540);

	fWindow = new MergeWindow(rect);
	fWindow->Populate();
	fWindow->Show();
}



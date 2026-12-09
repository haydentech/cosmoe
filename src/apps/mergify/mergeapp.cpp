#include "mergeapp.h"
#include "mergewindow.h"

#include <Alert.h>


MergeApplication::MergeApplication()
	: BApplication ("application/x-vnd.Cosmoe-Showcase"),
	  fWindow(NULL)
{
	BRect rect;

	rect.Set(30, 80, 770, 480);
	fWindow = new MergeWindow(rect);
	fWindow->Populate();
	fWindow->Show();
}



#ifndef _MERGEAPP_H
#define _MERGEAPP_H

#include <Application.h>

class MergeWindow;

class MergeApplication : public BApplication 
{
	public :
				MergeApplication();
		virtual	~MergeApplication() {};

	private:
		MergeWindow*		fWindow;
};

#endif

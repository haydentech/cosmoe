#ifndef ICON_TAB_H
#define ICON_TAB_H

#include <Bitmap.h>
#include <String.h>
#include <TabView.h>

// BIconTabView sends this to the window with "tab" and "tab_view" pointers
// and an "index". Verify the tab still belongs to the view before using it.
#define B_REQUEST_CLOSE_TAB	'ClTa'

class BIconTabView;

class IconTab : public BTab {
public:
	static constexpr float	kDrawnIconBoundsWidth = 15.0f;
	static constexpr float	kCloseButtonWidth = 22.0f;

						IconTab(BView* contentsView = NULL, bool closeable = false);
	virtual				~IconTab();

	virtual	void		SetLabel(const char* label);
	virtual	void		SetView(BView* view);

			void		SetIcon(const BBitmap* icon);
			void		ClearIcon();

			void		SetCloseable(bool closeable);
			bool		IsCloseable() const;

	const BBitmap*		Icon() const;

	virtual	void		DrawTab(BView* owner, BRect frame,
							tab_position position, bool full = true);
	virtual	void		DrawLabel(BView* owner, BRect frame);

private:
	friend class BIconTabView;

	BBitmap*			_CloneBitmap(const BBitmap* source) const;
	BRect				_CloseButtonFrame(BRect frame,
						BTabView::tab_side side) const;

	BBitmap*			fIcon;
	BString				fDisplayLabel;
	bool				fCloseable;
	BIconTabView*		fOwner;
	bool				fClosePressed;
};

#endif

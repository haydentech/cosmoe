#ifndef OVERVIEW_MAP_VIEW_H
#define OVERVIEW_MAP_VIEW_H

#include <View.h>

#include <vector>

class BBitmap;


struct OverviewRange {
	int32 start;
	int32 end;
};


inline bool
operator==(const OverviewRange& left, const OverviewRange& right)
{
	return left.start == right.start && left.end == right.end;
}


// A narrow strip that gives an overview of a whole pane: changed units are
// blue, added units are green, and the part that is visible in the pane is
// marked with a gray rectangle.
class OverviewMapView : public BView {
public:
						OverviewMapView(const char* name);
virtual					~OverviewMapView();

virtual	void			Draw(BRect updateRect);

		void			SetData(int32 unitCount,
							const std::vector<OverviewRange>& changed,
							const std::vector<OverviewRange>& added);
		void			SetViewport(float start, float end);
		void			SetMapShown(bool shown);

	// Fraction of the scrolled content that is visible in the given view.
	static	void			ComputeViewport(BView* view, float& start, float& end);

private:
		void			_RebuildCache(int32 width, int32 height);
		void			_FillPixelRect(uint8* bits, int32 bytesPerRow,
							int32 left, int32 top, int32 right, int32 bottom,
							rgb_color color);
		void			_FillRanges(uint8* bits, int32 bytesPerRow,
							const BRect& frame, int32 frameLeft, int32 frameTop,
							int32 frameRight, int32 frameBottom,
							const std::vector<OverviewRange>& ranges,
							rgb_color color);

		int32			fUnitCount;
		std::vector<OverviewRange> fChangedRanges;
		std::vector<OverviewRange> fAddedRanges;
		float			fViewportStart;
		float			fViewportEnd;
		bool			fMapShown;
		BBitmap*		fCache;
		int32			fCacheWidth;
		int32			fCacheHeight;
		bool			fCacheDirty;
};

#endif

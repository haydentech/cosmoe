#include "OverviewMapView.h"

#include <algorithm>
#include <cmath>
#include <stdio.h>

#include <Bitmap.h>
#include <ScrollBar.h>
#include <ScrollView.h>


namespace {

// Wide enough for a readable map, narrow enough to leave the panes room.
const float kMapWidth = 14.0f;
const float kMapInset = 1.0f;

const rgb_color kMapBackgroundColor = {255, 255, 255, 255};
const rgb_color kMapChangedColor = {126, 185, 240, 255};
const rgb_color kMapAddedColor = {150, 218, 105, 255};
const rgb_color kMapBorderColor = {150, 150, 150, 255};
const rgb_color kMapViewportColor = {90, 90, 90, 255};

}


OverviewMapView::OverviewMapView(const char* name)
	:
	BView(name, B_WILL_DRAW | B_FULL_UPDATE_ON_RESIZE | B_SUPPORTS_LAYOUT),
	fUnitCount(0),
	fViewportStart(0.0f),
	fViewportEnd(1.0f),
	fMapShown(true),
	fCache(NULL),
	fCacheWidth(0),
	fCacheHeight(0),
	fCacheDirty(true)
{
	SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
	SetResizingMode(B_FOLLOW_TOP_BOTTOM);
	SetExplicitMinSize(BSize(kMapWidth, B_SIZE_UNSET));
	SetExplicitPreferredSize(BSize(kMapWidth, B_SIZE_UNSET));
	SetExplicitMaxSize(BSize(kMapWidth, B_SIZE_UNLIMITED));
}


OverviewMapView::~OverviewMapView()
{
	delete fCache;
}


// Hide the map without any space left over in the layout, and show it again
// at its normal width.
void
OverviewMapView::SetMapShown(bool shown)
{
	if (fMapShown == shown)
		return;

	fMapShown = shown;
	float width = shown ? kMapWidth : 0.0f;
	SetExplicitMinSize(BSize(width, B_SIZE_UNSET));
	SetExplicitPreferredSize(BSize(width, B_SIZE_UNSET));
	SetExplicitMaxSize(BSize(width, B_SIZE_UNLIMITED));
	if (shown)
		Show();
	else
		Hide();
	Invalidate();
}


void
OverviewMapView::SetData(int32 unitCount,
	const std::vector<OverviewRange>& changed,
	const std::vector<OverviewRange>& added)
{
	if (unitCount < 1)
		unitCount = 1;
	if (fUnitCount == unitCount && fChangedRanges == changed
		&& fAddedRanges == added) {
		return;
	}

	fUnitCount = unitCount;
	fChangedRanges = changed;
	fAddedRanges = added;
	fCacheDirty = true;
	Invalidate();
}


void
OverviewMapView::SetViewport(float start, float end)
{
	start = std::max(0.0f, std::min(start, 1.0f));
	end = std::max(0.0f, std::min(end, 1.0f));
	if (end < start)
		std::swap(start, end);
	if (start == fViewportStart && end == fViewportEnd)
		return;

	fViewportStart = start;
	fViewportEnd = end;
	Invalidate();
}


void
OverviewMapView::Draw(BRect updateRect)
{
	(void)updateRect;
	BRect bounds(Bounds());
	int32 width = bounds.IntegerWidth() + 1;
	int32 height = bounds.IntegerHeight() + 1;
	if (width < 1 || height < 1)
		return;

	if (fCache == NULL || fCacheDirty || fCacheWidth != width
		|| fCacheHeight != height) {
		_RebuildCache(width, height);
	}
	if (fCache == NULL)
		return;

	// The whole map background is cached as a bitmap. Drawing it with one
	// call is much faster than a Cairo fill for every changed range.
	SetDrawingMode(B_OP_COPY);
	DrawBitmap(fCache, BPoint(bounds.left, bounds.top));

	BRect map(bounds);
	map.InsetBy(kMapInset, kMapInset);
	if (map.Width() < 1.0f || map.Height() < 1.0f)
		return;

	// Mark the part of the pane that is visible on screen. A viewport that
	// would be too small to see becomes a single line.
	float heightScale = map.Height() + 1.0f;
	float top = map.top + fViewportStart * heightScale;
	float bottom = map.top + fViewportEnd * heightScale - 1.0f;
	top = std::max(top, map.top);
	bottom = std::min(bottom, map.bottom);
	BRect viewport(map.left, top, map.right, bottom);
	if (viewport.Height() < 3.0f)
		viewport.Set(map.left, top, map.right, top);

	SetHighColor(0, 0, 0, 45);
	SetDrawingMode(B_OP_ALPHA);
	SetBlendingMode(B_CONSTANT_ALPHA, B_ALPHA_OVERLAY);
	FillRect(viewport);
	SetDrawingMode(B_OP_COPY);

	SetHighColor(kMapViewportColor);
	StrokeRect(viewport);

	SetHighColor(kMapBorderColor);
	StrokeRect(map);
}


void
OverviewMapView::_RebuildCache(int32 width, int32 height)
{
	delete fCache;
	fCache = new(std::nothrow) BBitmap(BRect(0, 0, width - 1, height - 1),
		B_RGB32);
	if (fCache == NULL || fCache->InitCheck() != B_OK) {
		delete fCache;
		fCache = NULL;
		fCacheWidth = 0;
		fCacheHeight = 0;
		fCacheDirty = true;
		return;
	}

	fCacheWidth = width;
	fCacheHeight = height;
	fCacheDirty = false;

	uint8* bits = (uint8*)fCache->Bits();
	int32 bytesPerRow = fCache->BytesPerRow();

	_FillPixelRect(bits, bytesPerRow, 0, 0, width - 1, height - 1,
		ViewColor());

	BRect map(Bounds());
	map.InsetBy(kMapInset, kMapInset);
	int32 mapLeft = (int32)ceilf(map.left);
	int32 mapTop = (int32)ceilf(map.top);
	int32 mapRight = (int32)floorf(map.right);
	int32 mapBottom = (int32)floorf(map.bottom);
	if (mapLeft > mapRight || mapTop > mapBottom)
		return;

	_FillPixelRect(bits, bytesPerRow, mapLeft, mapTop, mapRight, mapBottom,
		kMapBackgroundColor);
	_FillRanges(bits, bytesPerRow, map, mapLeft, mapTop, mapRight, mapBottom,
		fAddedRanges, kMapAddedColor);
	_FillRanges(bits, bytesPerRow, map, mapLeft, mapTop, mapRight, mapBottom,
		fChangedRanges, kMapChangedColor);
}


void
OverviewMapView::_FillPixelRect(uint8* bits, int32 bytesPerRow, int32 left,
	int32 top, int32 right, int32 bottom, rgb_color color)
{
	if (bits == NULL || left > right || top > bottom)
		return;

	for (int32 y = top; y <= bottom; y++) {
		uint8* pixel = bits + y * bytesPerRow + left * 4;
		for (int32 x = left; x <= right; x++) {
			pixel[0] = color.blue;
			pixel[1] = color.green;
			pixel[2] = color.red;
			pixel[3] = 255;
			pixel += 4;
		}
	}
}


// Fill one span of the map for every range. The map is drawn proportionally,
// so a range that is smaller than a pixel still becomes one pixel high.
void
OverviewMapView::_FillRanges(uint8* bits, int32 bytesPerRow, const BRect& frame,
	int32 frameLeft, int32 frameTop, int32 frameRight, int32 frameBottom,
	const std::vector<OverviewRange>& ranges, rgb_color color)
{
	if (bits == NULL || fUnitCount < 1 || ranges.empty())
		return;

	float height = frame.Height() + 1.0f;
	for (const OverviewRange& range : ranges) {
		if (range.end <= range.start)
			continue;

		float start = (float)std::max(0, std::min(range.start, fUnitCount));
		float end = (float)std::max(0, std::min(range.end, fUnitCount));
		if (end <= start)
			continue;

		float top = frame.top + floorf(start * height / fUnitCount);
		float bottom = frame.top + ceilf(end * height / fUnitCount) - 1.0f;
		if (bottom < top)
			bottom = top;
		top = std::max(top, frame.top);
		bottom = std::min(bottom, frame.bottom);
		if (bottom < top)
			continue;

		int32 firstRow = std::max(frameTop, (int32)top);
		int32 lastRow = std::min(frameBottom, (int32)bottom);
		if (firstRow <= lastRow) {
			_FillPixelRect(bits, bytesPerRow, frameLeft, firstRow, frameRight,
				lastRow, color);
		}
	}
}


void
OverviewMapView::ComputeViewport(BView* view, float& start, float& end)
{
	start = 0.0f;
	end = 1.0f;
	if (view == NULL)
		return;

	BScrollBar* bar = view->ScrollBar(B_VERTICAL);
	if (bar == NULL)
		return;

	float minimum;
	float maximum;
	bar->GetRange(&minimum, &maximum);
	if (maximum <= minimum)
		return;

	// The scroll bar range holds the highest scroll offset, so the full
	// content is that value plus the height of the visible part.
	float visible = view->Bounds().Height() + 1.0f;
	float content = maximum - minimum + visible;
	if (content <= 0.0f)
		return;

	float top = bar->Value() - minimum;
	top = std::max(0.0f, std::min(top, content - visible));
	start = top / content;
	end = (top + visible) / content;
	if (end > 1.0f)
		end = 1.0f;
}

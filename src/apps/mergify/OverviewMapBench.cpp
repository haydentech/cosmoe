#include "OverviewMapView.h"

#include <algorithm>
#include <cmath>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <Application.h>
#include <Handler.h>
#include <Message.h>
#include <OS.h>
#include <View.h>
#include <Window.h>

#include <vector>


namespace {

const uint32 kBarrier = 'bMap';

const float kMapInset = 1.0f;

const rgb_color kMapBackgroundColor = {255, 255, 255, 255};
const rgb_color kMapChangedColor = {126, 185, 240, 255};
const rgb_color kMapAddedColor = {150, 218, 105, 255};
const rgb_color kMapBorderColor = {150, 150, 150, 255};
const rgb_color kMapViewportColor = {90, 90, 90, 255};


class Barrier : public BHandler {
public:
	Barrier()
		:
		BHandler("overview bench barrier"),
		fSem(create_sem(0, "overview bench barrier"))
	{
	}

	~Barrier()
	{
		if (fSem >= 0)
			delete_sem(fSem);
	}

	void MessageReceived(BMessage* message) override
	{
		if (message->what == kBarrier)
			release_sem(fSem);
		else
			BHandler::MessageReceived(message);
	}

	bool Wait()
	{
		return fSem >= 0
			&& acquire_sem_etc(fSem, 1, B_RELATIVE_TIMEOUT, 5000000)
				== B_OK;
	}

private:
	sem_id fSem;
};


// The drawing path from before the bitmap cache. It is kept here only as the
// baseline for the benchmark.
class LegacyOverviewMapView : public BView {
public:
	LegacyOverviewMapView(const char* name)
		:
		BView(name, B_WILL_DRAW | B_FULL_UPDATE_ON_RESIZE
			| B_SUPPORTS_LAYOUT),
		fUnitCount(0),
		fViewportStart(0.0f),
		fViewportEnd(1.0f),
		fDrawTime(0),
		fDrawCount(0)
	{
		SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
	}

	void SetData(int32 unitCount,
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
		Invalidate();
	}

	void SetViewport(float start, float end)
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

	void Draw(BRect updateRect) override
	{
		bigtime_t drawStart = system_time();

		SetHighColor(ViewColor());
		FillRect(updateRect);

		BRect map(Bounds());
		map.InsetBy(kMapInset, kMapInset);
		if (map.Width() >= 1.0f && map.Height() >= 1.0f) {
			SetHighColor(kMapBackgroundColor);
			FillRect(map);
			_FillRanges(map, fAddedRanges, kMapAddedColor);
			_FillRanges(map, fChangedRanges, kMapChangedColor);

			float height = map.Height() + 1.0f;
			float top = map.top + fViewportStart * height;
			float bottom = map.top + fViewportEnd * height - 1.0f;
			top = std::max(top, map.top);
			bottom = std::min(bottom, map.bottom);
			BRect viewport(map.left, top, map.right, bottom);
			if (viewport.Height() < 3.0f)
				viewport.Set(map.left, top, map.right, top);

			SetDrawingMode(B_OP_ALPHA);
			SetBlendingMode(B_CONSTANT_ALPHA, B_ALPHA_OVERLAY);
			SetHighColor(0, 0, 0, 45);
			FillRect(viewport);
			SetDrawingMode(B_OP_COPY);

			SetHighColor(kMapViewportColor);
			StrokeRect(viewport);
			SetHighColor(kMapBorderColor);
			StrokeRect(map);
		}

		fDrawTime += system_time() - drawStart;
		fDrawCount++;
	}

	bigtime_t DrawTime() const { return fDrawTime; }
	int32 DrawCount() const { return fDrawCount; }

private:
	void _FillRanges(const BRect& frame,
		const std::vector<OverviewRange>& ranges, rgb_color color)
	{
		if (fUnitCount < 1 || ranges.empty())
			return;
		float height = frame.Height() + 1.0f;
		SetHighColor(color);
		for (const OverviewRange& range : ranges) {
			if (range.end <= range.start)
				continue;
			float start = (float)std::max(0,
				std::min(range.start, fUnitCount));
			float end = (float)std::max(0,
				std::min(range.end, fUnitCount));
			if (end <= start)
				continue;
			float top = frame.top + floorf(start * height / fUnitCount);
			float bottom = frame.top + ceilf(end * height / fUnitCount)
				- 1.0f;
			if (bottom < top)
				bottom = top;
			top = std::max(top, frame.top);
			bottom = std::min(bottom, frame.bottom);
			if (bottom < top)
				continue;
			FillRect(BRect(frame.left, top, frame.right, bottom));
		}
	}

	int32 fUnitCount;
	std::vector<OverviewRange> fChangedRanges;
	std::vector<OverviewRange> fAddedRanges;
	float fViewportStart;
	float fViewportEnd;
	bigtime_t fDrawTime;
	int32 fDrawCount;
};


class TimedOverviewMapView : public OverviewMapView {
public:
	TimedOverviewMapView(const char* name)
		:
		OverviewMapView(name),
		fBenchDrawTime(0),
		fBenchDrawCount(0)
	{
	}

	void Draw(BRect updateRect) override
	{
		bigtime_t drawStart = system_time();
		OverviewMapView::Draw(updateRect);
		fBenchDrawTime += system_time() - drawStart;
		fBenchDrawCount++;
	}

	bigtime_t DrawTime() const { return fBenchDrawTime; }
	int32 DrawCount() const { return fBenchDrawCount; }

private:
	bigtime_t fBenchDrawTime;
	int32 fBenchDrawCount;
};


class BenchWindow : public BWindow {
public:
	BenchWindow()
		:
		BWindow(BRect(20, 20, 120, 700), "Overview Map Benchmark",
			B_TITLED_WINDOW, B_NOT_RESIZABLE)
	{
	}
};


struct BenchResult {
	double drawMs;
	double frameMs;
	int32 draws;
};


template<class View, class Update>
bool
RunScenario(View* view, BenchWindow* window, Barrier* barrier, int32 frames,
	const Update& update, BenchResult* result, const char* name)
{
	bigtime_t totalDraw = 0;
	bigtime_t totalFrame = 0;
	int32 totalDraws = 0;
	for (int32 i = 0; i < frames; i++) {
		if (!window->Lock())
			return false;
		bigtime_t drawBefore = view->DrawTime();
		int32 countBefore = view->DrawCount();
		bigtime_t startTime = system_time();
		update(view, i);
		view->Invalidate();
		status_t posted = window->PostMessage(kBarrier, barrier);
		window->Unlock();
		if (posted != B_OK || !barrier->Wait()) {
			fprintf(stderr, "%s: draw did not finish in time\n", name);
			return false;
		}
		if (view->DrawCount() == countBefore) {
			fprintf(stderr, "%s: view did not draw\n", name);
			return false;
		}
		totalFrame += system_time() - startTime;
		totalDraw += view->DrawTime() - drawBefore;
		totalDraws++;
	}
	result->drawMs = (double)totalDraw / totalDraws / 1000.0;
	result->frameMs = (double)totalFrame / totalDraws / 1000.0;
	result->draws = totalDraws;
	return true;
}


bool
WaitForDraw(BWindow* window, Barrier* barrier)
{
	if (!window->Lock())
		return false;
	status_t posted = window->PostMessage(kBarrier, barrier);
	window->Unlock();
	return posted == B_OK && barrier->Wait();
}


void
PrintRow(const char* label, const BenchResult& legacy,
	const BenchResult& modern)
{
	double drawSpeedup = modern.drawMs > 0.0
		? legacy.drawMs / modern.drawMs : 0.0;
	double frameSpeedup = modern.frameMs > 0.0
		? legacy.frameMs / modern.frameMs : 0.0;
	printf("%-18s %10.3f %10.3f %8.1fx   %10.3f %10.3f %8.1fx\n",
		label, legacy.drawMs, modern.drawMs, drawSpeedup,
		legacy.frameMs, modern.frameMs, frameSpeedup);
}

}


int
main(int argc, char** argv)
{
	int32 lines = 60000;
	int32 rangeCount = 2000;
	int32 frames = 15;
	for (int i = 1; i + 1 < argc; i += 2) {
		if (strcmp(argv[i], "--lines") == 0)
			lines = atoi(argv[i + 1]);
		else if (strcmp(argv[i], "--ranges") == 0)
			rangeCount = atoi(argv[i + 1]);
		else if (strcmp(argv[i], "--frames") == 0)
			frames = atoi(argv[i + 1]);
	}
	if (lines < 1)
		lines = 1;
	if (rangeCount < 1)
		rangeCount = 1;
	if (frames < 1)
		frames = 1;

	std::vector<OverviewRange> changed;
	std::vector<OverviewRange> added;
	for (int32 i = 0; i < rangeCount; i++) {
		int32 start = (int32)((int64)i * lines / rangeCount);
		int32 end = std::min(lines, start + (i % 3) + 1);
		if ((i & 1) == 0)
			added.push_back({start, end});
		else
			changed.push_back({start, end});
	}

	BApplication app("application/x-vnd.Cosmoe-MergifyOverviewBench");
	if (app.InitCheck() != B_OK) {
		fprintf(stderr, "Unable to create application: %d\n",
			(int)app.InitCheck());
		return 1;
	}

	BenchWindow* window = new BenchWindow();
	Barrier barrier;
	window->AddHandler(&barrier);

	TimedOverviewMapView* modern = new TimedOverviewMapView("modern_map");
	LegacyOverviewMapView* legacy = new LegacyOverviewMapView("legacy_map");
	modern->MoveTo(10, 10);
	modern->ResizeTo(14, 601);
	legacy->MoveTo(40, 10);
	legacy->ResizeTo(14, 601);
	window->AddChild(modern);
	window->AddChild(legacy);
	modern->SetData(lines, changed, added);
	legacy->SetData(lines, changed, added);
	modern->SetViewport(0.25f, 0.35f);
	legacy->SetViewport(0.25f, 0.35f);
	window->Show();

	if (!WaitForDraw(window, &barrier)) {
		fprintf(stderr, "Unable to draw the benchmark window\n");
		return 1;
	}

	BenchResult legacyScroll = {};
	BenchResult modernScroll = {};
	BenchResult legacyResize = {};
	BenchResult modernResize = {};

	bool ok = true;
	ok = ok && RunScenario(legacy, window, &barrier, frames,
		[](LegacyOverviewMapView* view, int32 i) {
			float start = 0.05f
				+ (float)((i * 37) % 100) / 140.0f;
			view->SetViewport(start, start + 0.08f);
		}, &legacyScroll, "legacy scroll");
	ok = ok && RunScenario(modern, window, &barrier, frames,
		[](TimedOverviewMapView* view, int32 i) {
			float start = 0.05f
				+ (float)((i * 37) % 100) / 140.0f;
			view->SetViewport(start, start + 0.08f);
		}, &modernScroll, "modern scroll");
	ok = ok && RunScenario(legacy, window, &barrier, frames,
		[](LegacyOverviewMapView* view, int32 i) {
			view->ResizeTo(14, (i & 1) == 0 ? 600 : 640);
		}, &legacyResize, "legacy resize");
	ok = ok && RunScenario(modern, window, &barrier, frames,
		[](TimedOverviewMapView* view, int32 i) {
			view->ResizeTo(14, (i & 1) == 0 ? 600 : 640);
		}, &modernResize, "modern resize");

	if (ok) {
		printf("Overview map benchmark: %d lines, %d ranges, %d frames\n",
			(int)lines, (int)rangeCount, (int)frames);
		printf("Times are milliseconds per frame (lower is better).\n");
		printf("%-18s %10s %10s %9s   %10s %10s %9s\n",
			"Scenario", "legacy*", "new*", "speedup",
			"legacy**", "new**", "speedup");
		printf("%-18s %10s %10s %9s   %10s %10s %9s\n",
			"", "Draw", "Draw", "", "Total", "Total", "");
		PrintRow("Scroll update", legacyScroll, modernScroll);
		PrintRow("Resize redraw", legacyResize, modernResize);
		printf("*    time spent inside the map's Draw().\n");
		printf("**   time from invalidation until the redraw is done.\n");
	} else {
		fprintf(stderr, "Benchmark failed.\n");
	}

	if (window->Lock()) {
		window->Hide();
		window->Quit();
	}
	snooze(100000);
	app.PostMessage(B_QUIT_REQUESTED);
	app.Run();
	return ok ? 0 : 1;
}

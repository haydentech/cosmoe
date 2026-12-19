// TextViewCaretTest: the caret after a BTextView's text is where the text, as
// drawn, ends. DrawString() shapes a whole run (kerning, emoji sequences,
// Arabic and Indic shaping), so the caret's x must come from the same
// measurement, not from per-character widths added up. Run it with a display
// (e.g. Xvfb and COSMOE_BACKEND=x11); it prints PASS/FAIL per string and exits
// 1 on a failure.
#include <Application.h>
#include <TextView.h>
#include <Window.h>

#include <math.h>
#include <stdio.h>

int
main()
{
	BApplication app("application/x-vnd.Hokku-TextViewCaretTest");
	BWindow* window = new BWindow(BRect(50, 50, 650, 150), "caret",
		B_TITLED_WINDOW, B_QUIT_ON_WINDOW_CLOSE);
	BTextView* view = new BTextView(window->Bounds(), "text",
		window->Bounds().InsetByCopy(4, 4), B_FOLLOW_ALL, B_WILL_DRAW);
	window->AddChild(view);
	window->Show();

	static const char* kStrings[] = {
		"Hello world",
		"AVAWAYTo",
		"\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD",	// thumbs up, medium skin tone
		"\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7",
			// family (ZWJ sequence)
		"\xF0\x9F\x87\xA9\xF0\x9F\x87\xAA",	// flag of Germany
		"\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7",	// Arabic
		"\xE0\xA4\xA8\xE0\xA4\xAE\xE0\xA4\xB8\xE0\xA5\x8D\xE0\xA4\xA4\xE0\xA5\x87",
			// Devanagari
		"Typing a longer line, as one does in a chat: 1, 2, 3...",
	};

	int failures = 0;
	for (const char* string : kStrings) {
		window->Lock();
		view->SetText(string);
		BFont font;
		view->GetFontAndColor(0, &font);
		float drawn = font.StringWidth(string);
		float caret = view->PointAt(view->TextLength()).x
			- view->TextRect().left;
		window->Unlock();
		bool ok = fabsf(caret - drawn) <= 1.0f;
		printf("%s \"%s\": caret at %.1f, text ends at %.1f\n",
			ok ? "PASS" : "FAIL", string, caret, drawn);
		if (!ok)
			failures++;
	}

	window->Lock();
	window->Quit();
	return failures == 0 ? 0 : 1;
}

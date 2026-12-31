#include "mergefile.h"

#include "FindHelpers.h"
#include "IconTab.h"
#include "IconTabView.h"
#include "OverviewMapView.h"
#include "VectorImageButton.h"
#include "mergewindow.h"

#include <algorithm>
#include <ctype.h>
#include <cmath>
#include <errno.h>
#include <new>
#include <stdint.h>
#include <stdio.h>
#include <string>
#include <string.h>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <Entry.h>
#include <Alert.h>
#include <Bitmap.h>
#include <Catalog.h>
#include <File.h>
#include <FilePanel.h>
#include <Font.h>
#include <GroupLayout.h>
#include <GroupView.h>
#include <IconUtils.h>
#include <LayoutBuilder.h>
#include <Message.h>
#include <MessageFilter.h>
#include <Messenger.h>
#include <Path.h>
#include <ScrollBar.h>
#include <ScrollView.h>
#include <Shape.h>
#include <Size.h>
#include <SplitView.h>
#include <String.h>
#include <Region.h>
#include <TextControl.h>
#include <TextView.h>
#include <Window.h>


#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "MergeFileView"


namespace {

const uint32 BROWSE_LEFT_FILE = 'BrLf';
const uint32 BROWSE_RIGHT_FILE = 'BrRt';
const uint32 SELECT_LEFT_FILE = 'SlLF';
const uint32 SELECT_RIGHT_FILE = 'SlRF';
const uint32 LOAD_FILE = 'LdFl';
const uint32 RECOMPUTE_DIFF = 'RcDf';
const uint32 UPDATE_SPLIT_GEOMETRY = 'UpSG';


struct TextLine {
	const char* text;
	int32 length;
	int32 offset;
	bool terminated;
};


struct LineRange {
	int32 start;
	int32 end;
};

enum ChunkKind {
	kChangedChunk,
	kInsertedChunk
};


// Colors as used by Meld: changed lines are blue, inserted lines are green,
// and changed characters use a stronger blue.
const rgb_color kChangedLineColor = {188, 221, 255, 255};
const rgb_color kChangedCharacterColor = {139, 193, 255, 255};
const rgb_color kInsertedLineColor = {208, 255, 164, 255};
const rgb_color kWhitespaceColor = {180, 180, 180, 255};
const rgb_color kLineNumberColor = {128, 128, 128, 255};
const rgb_color kChangedBorderColor = {120, 170, 230, 255};
const rgb_color kInsertedBorderColor = {128, 195, 90, 255};


struct DifferenceChunk {
	LineRange lines[2];
	LineRange bytes[2];
	ChunkKind kind;
};


struct DiffResult {
	std::vector<LineRange> leftDifferences;
	std::vector<LineRange> rightDifferences;
	std::vector<LineRange> leftInsertions;
	std::vector<LineRange> rightInsertions;
	std::vector<LineRange> leftCharacterDifferences;
	std::vector<LineRange> rightCharacterDifferences;
	std::vector<DifferenceChunk> chunks;
	std::vector<float> leftToRight;
	std::vector<float> rightToLeft;
};


std::vector<TextLine>
SplitIntoLines(const char* text, int32 length)
{
	if (text == NULL)
		text = "";

	std::vector<TextLine> lines;
	int32 lineStart = 0;
	for (int32 i = 0; i < length; i++) {
		if (text[i] != '\n')
			continue;

		int32 lineEnd = i;
		if (lineEnd > lineStart && text[lineEnd - 1] == '\r')
			lineEnd--;
		lines.push_back({text + lineStart, lineEnd - lineStart, lineStart, true});
		lineStart = i + 1;
	}

	if (lineStart < length)
		lines.push_back({text + lineStart, length - lineStart, lineStart, false});
	return lines;
}


bool
LinesEqual(const TextLine& left, const TextLine& right,
	bool ignoreWhitespace)
{
	if (left.terminated != right.terminated)
		return false;
	if (!ignoreWhitespace) {
		return left.length == right.length
			&& (left.length == 0
				|| memcmp(left.text, right.text, left.length) == 0);
	}

	int32 leftIndex = 0;
	int32 rightIndex = 0;
	while (true) {
		while (leftIndex < left.length
			&& isspace((unsigned char)left.text[leftIndex])) {
			leftIndex++;
		}
		while (rightIndex < right.length
			&& isspace((unsigned char)right.text[rightIndex])) {
			rightIndex++;
		}
		if (leftIndex == left.length || rightIndex == right.length)
			return leftIndex == left.length && rightIndex == right.length;
		if (left.text[leftIndex] != right.text[rightIndex])
			return false;
		leftIndex++;
		rightIndex++;
	}
}


int64
LineSimilarity(const TextLine& left, const TextLine& right)
{
	int32 prefix = 0;
	while (prefix < left.length && prefix < right.length
		&& left.text[prefix] == right.text[prefix]) {
		prefix++;
	}
	int32 suffix = 0;
	while (suffix < left.length - prefix && suffix < right.length - prefix
		&& left.text[left.length - suffix - 1]
			== right.text[right.length - suffix - 1]) {
		suffix++;
	}
	return (int64)prefix + suffix;
}


void
AppendAbsoluteRange(std::vector<LineRange>& ranges, int32 start, int32 end)
{
	if (start >= end)
		return;
	if (!ranges.empty() && ranges.back().end == start) {
		ranges.back().end = end;
		return;
	}
	ranges.push_back({start, end});
}


void
AppendCharacterRange(std::vector<LineRange>& ranges, const TextLine& line,
	int32 start, int32 end)
{
	start = std::max(0, std::min(start, line.length));
	end = std::max(start, std::min(end, line.length));
	AppendAbsoluteRange(ranges, line.offset + start, line.offset + end);
}


// Myers difference on the bytes of two lines. The returned matches use
// line-local offsets.
bool
FindCharacterMatches(const char* left, int32 leftLength, const char* right,
	int32 rightLength, std::vector<std::pair<int32, int32>>& matches)
{
	if (leftLength == 0 || rightLength == 0)
		return true;

	// Keep the trace small; very long differing lines get one highlight.
	int64 maxDistance64 = (int64)leftLength + rightLength;
	if (maxDistance64 > 1024)
		return false;
	int32 maxDistance = (int32)maxDistance64;

	std::vector<std::vector<int32>> trace;
	int32 finalDistance = -1;
	for (int32 distance = 0; distance <= maxDistance; distance++) {
		std::vector<int32> current(distance + 1);
		bool found = false;
		for (int32 i = 0; i <= distance; i++) {
			int32 diagonal = -distance + 2 * i;
			int32 x;
			if (distance == 0) {
				x = 0;
			} else {
				const std::vector<int32>& previous = trace.back();
				auto previousX = [&previous, distance](int32 previousDiagonal) {
					return previous[(previousDiagonal + distance - 1) / 2];
				};

				if (diagonal == -distance) {
					x = previousX(diagonal + 1);
				} else if (diagonal == distance) {
					x = previousX(diagonal - 1) + 1;
				} else if (previousX(diagonal - 1)
					< previousX(diagonal + 1)) {
					x = previousX(diagonal + 1);
				} else {
					x = previousX(diagonal - 1) + 1;
				}
			}

			int32 y = x - diagonal;
			while (x < leftLength && y < rightLength && left[x] == right[y]) {
				x++;
				y++;
			}
			current[i] = x;
			if (x >= leftLength && y >= rightLength) {
				found = true;
				break;
			}
		}

		trace.push_back(std::move(current));
		if (found) {
			finalDistance = distance;
			break;
		}
	}

	if (finalDistance < 0)
		return false;

	int32 x = leftLength;
	int32 y = rightLength;
	std::vector<std::pair<int32, int32>> reversedMatches;
	for (int32 distance = finalDistance; distance > 0; distance--) {
		int32 diagonal = x - y;
		const std::vector<int32>& previous = trace[distance - 1];
		auto previousX = [&previous, distance](int32 previousDiagonal) {
			return previous[(previousDiagonal + distance - 1) / 2];
		};

		int32 previousDiagonal;
		if (diagonal == -distance
			|| (diagonal != distance
				&& previousX(diagonal - 1) < previousX(diagonal + 1))) {
			previousDiagonal = diagonal + 1;
		} else {
			previousDiagonal = diagonal - 1;
		}

		int32 previousLeft = previousX(previousDiagonal);
		int32 previousRight = previousLeft - previousDiagonal;
		while (x > previousLeft && y > previousRight) {
			reversedMatches.emplace_back(x - 1, y - 1);
			x--;
			y--;
		}
		if (x == previousLeft)
			y--;
		else
			x--;
	}

	matches.assign(reversedMatches.rbegin(), reversedMatches.rend());
	return true;
}


void
FindCharacterDifferences(const TextLine& left, const TextLine& right,
	std::vector<LineRange>& leftRanges, std::vector<LineRange>& rightRanges)
{
	int32 prefix = 0;
	while (prefix < left.length && prefix < right.length
		&& left.text[prefix] == right.text[prefix]) {
		prefix++;
	}
	int32 suffix = 0;
	while (suffix < left.length - prefix && suffix < right.length - prefix
		&& left.text[left.length - suffix - 1]
			== right.text[right.length - suffix - 1]) {
		suffix++;
	}

	int32 leftMiddleEnd = left.length - suffix;
	int32 rightMiddleEnd = right.length - suffix;
	std::vector<std::pair<int32, int32>> matches;
	if (!FindCharacterMatches(left.text + prefix, leftMiddleEnd - prefix,
			right.text + prefix, rightMiddleEnd - prefix, matches)) {
		AppendCharacterRange(leftRanges, left, prefix, leftMiddleEnd);
		AppendCharacterRange(rightRanges, right, prefix, rightMiddleEnd);
		return;
	}

	int32 leftCursor = 0;
	int32 rightCursor = 0;
	for (const std::pair<int32, int32>& match : matches) {
		AppendCharacterRange(leftRanges, left, prefix + leftCursor,
			prefix + match.first);
		AppendCharacterRange(rightRanges, right, prefix + rightCursor,
			prefix + match.second);
		leftCursor = match.first + 1;
		rightCursor = match.second + 1;
	}
	AppendCharacterRange(leftRanges, left, prefix + leftCursor, leftMiddleEnd);
	AppendCharacterRange(rightRanges, right, prefix + rightCursor,
		rightMiddleEnd);
}


bool
FindMiddleMatches(const std::vector<TextLine>& left,
	int32 leftStart, int32 leftEnd, const std::vector<TextLine>& right,
	int32 rightStart, int32 rightEnd,
	bool ignoreWhitespace, std::vector<std::pair<int32, int32>>& matches)
{
	int32 leftCount = leftEnd - leftStart;
	int32 rightCount = rightEnd - rightStart;
	if (leftCount == 0 || rightCount == 0)
		return true;

	int64 maxDistance64 = (int64)leftCount + rightCount;
	if (maxDistance64 > INT32_MAX)
		return false;
	int32 maxDistance = (int32)maxDistance64;

	const size_t maxTraceBytes = 32 * 1024 * 1024;
	size_t traceBytes = 0;
	std::vector<std::vector<int32>> trace;
	int32 finalDistance = -1;

	for (int32 distance = 0; distance <= maxDistance; distance++) {
		size_t stepBytes = (size_t)(distance + 1) * sizeof(int32);
		if (stepBytes > maxTraceBytes - traceBytes)
			return false;

		std::vector<int32> current(distance + 1);
		bool found = false;
		for (int32 i = 0; i <= distance; i++) {
			int32 diagonal = -distance + 2 * i;
			int32 x;
			if (distance == 0) {
				x = 0;
			} else {
				const std::vector<int32>& previous = trace.back();
				auto previousX = [&previous, distance](int32 previousDiagonal) {
					return previous[(previousDiagonal + distance - 1) / 2];
				};

				if (diagonal == -distance) {
					x = previousX(diagonal + 1);
				} else if (diagonal == distance) {
					x = previousX(diagonal - 1) + 1;
				} else if (previousX(diagonal - 1)
					< previousX(diagonal + 1)) {
					x = previousX(diagonal + 1);
				} else {
					x = previousX(diagonal - 1) + 1;
				}
			}

			int32 y = x - diagonal;
			while (x < leftCount && y < rightCount
				&& LinesEqual(left[leftStart + x], right[rightStart + y],
					ignoreWhitespace)) {
				x++;
				y++;
			}
			current[i] = x;
			if (x >= leftCount && y >= rightCount) {
				found = true;
				break;
			}
		}

		traceBytes += stepBytes;
		trace.push_back(std::move(current));
		if (found) {
			finalDistance = distance;
			break;
		}
	}

	if (finalDistance < 0)
		return false;

	int32 x = leftCount;
	int32 y = rightCount;
	std::vector<std::pair<int32, int32>> reversedMatches;
	for (int32 distance = finalDistance; distance > 0; distance--) {
		int32 diagonal = x - y;
		const std::vector<int32>& previous = trace[distance - 1];
		auto previousX = [&previous, distance](int32 previousDiagonal) {
			return previous[(previousDiagonal + distance - 1) / 2];
		};

		int32 previousDiagonal;
		if (diagonal == -distance
			|| (diagonal != distance
				&& previousX(diagonal - 1) < previousX(diagonal + 1))) {
			previousDiagonal = diagonal + 1;
		} else {
			previousDiagonal = diagonal - 1;
		}

		int32 previousLeft = previousX(previousDiagonal);
		int32 previousRight = previousLeft - previousDiagonal;
		while (x > previousLeft && y > previousRight) {
			reversedMatches.emplace_back(leftStart + x - 1,
				rightStart + y - 1);
			x--;
			y--;
		}
		if (x == previousLeft)
			y--;
		else
			x--;
	}
	while (x > 0 && y > 0
		&& LinesEqual(left[leftStart + x - 1], right[rightStart + y - 1],
			ignoreWhitespace)) {
		reversedMatches.emplace_back(leftStart + x - 1,
			rightStart + y - 1);
		x--;
		y--;
	}

	matches.assign(reversedMatches.rbegin(), reversedMatches.rend());
	return true;
}


struct LineOccurrence {
	int32 count;
	int32 index;
};


std::vector<std::pair<int32, int32>>
FindPatienceAnchors(const std::vector<TextLine>& left,
	int32 leftStart, int32 leftEnd, const std::vector<TextLine>& right,
	int32 rightStart, int32 rightEnd, bool ignoreWhitespace)
{
	if (ignoreWhitespace)
		return {};

	// Terminated and unterminated lines must not become false anchors.
	std::unordered_map<std::string_view, LineOccurrence> leftOccurrences;
	std::unordered_map<std::string_view, LineOccurrence> rightOccurrences;
	leftOccurrences.reserve(leftEnd - leftStart);
	rightOccurrences.reserve(rightEnd - rightStart);

	for (int32 i = leftStart; i < leftEnd; i++) {
		std::string_view line(left[i].text, left[i].length);
		auto it = leftOccurrences.try_emplace(line,
			LineOccurrence{0, i}).first;
		it->second.count++;
	}
	for (int32 i = rightStart; i < rightEnd; i++) {
		std::string_view line(right[i].text, right[i].length);
		auto it = rightOccurrences.try_emplace(line,
			LineOccurrence{0, i}).first;
		it->second.count++;
	}

	std::vector<std::pair<int32, int32>> candidates;
	for (int32 i = leftStart; i < leftEnd; i++) {
		std::string_view line(left[i].text, left[i].length);
		auto leftOccurrence = leftOccurrences.find(line);
		auto rightOccurrence = rightOccurrences.find(line);
		if (leftOccurrence->second.count == 1
			&& rightOccurrence != rightOccurrences.end()
			&& rightOccurrence->second.count == 1
			&& LinesEqual(left[i], right[rightOccurrence->second.index], false)) {
			candidates.emplace_back(i, rightOccurrence->second.index);
		}
	}

	std::vector<int32> tails;
	std::vector<int32> tailCandidates;
	std::vector<int32> previous(candidates.size(), -1);
	for (int32 i = 0; i < (int32)candidates.size(); i++) {
		int32 rightIndex = candidates[i].second;
		auto tail = std::lower_bound(tails.begin(), tails.end(), rightIndex);
		int32 position = (int32)(tail - tails.begin());
		if (position > 0)
			previous[i] = tailCandidates[position - 1];
		if (tail == tails.end()) {
			tails.push_back(rightIndex);
			tailCandidates.push_back(i);
		} else {
			*tail = rightIndex;
			tailCandidates[position] = i;
		}
	}

	std::vector<std::pair<int32, int32>> anchors;
	if (!tailCandidates.empty()) {
		int32 candidate = tailCandidates.back();
		while (candidate >= 0) {
			anchors.push_back(candidates[candidate]);
			candidate = previous[candidate];
		}
		std::reverse(anchors.begin(), anchors.end());
	}
	return anchors;
}


void
BuildLineMap(int32 sourceCount, int32 targetCount,
	const std::vector<std::pair<int32, int32>>& matches, bool reverse,
	std::vector<float>& lineMap)
{
	lineMap.resize(sourceCount);
	int32 sourceAnchor = -1;
	int32 targetAnchor = -1;

	auto mapTo = [&](int32 sourceEnd, int32 targetEnd) {
		int32 span = sourceEnd - sourceAnchor;
		for (int32 line = sourceAnchor + 1;
				line <= sourceEnd && line < sourceCount; line++) {
			float fraction = span > 0
				? (float)(line - sourceAnchor) / span : 1.0f;
			lineMap[line] = targetAnchor
				+ fraction * (targetEnd - targetAnchor);
		}
		sourceAnchor = sourceEnd;
		targetAnchor = targetEnd;
	};

	for (const std::pair<int32, int32>& match : matches) {
		mapTo(reverse ? match.second : match.first,
			reverse ? match.first : match.second);
	}
	mapTo(sourceCount, targetCount);
}


struct FilteredLineSet {
	std::vector<std::string> storage;
	std::vector<std::vector<int32>> originalOffsets;
	std::vector<TextLine> lines;
};


void
BuildFilteredLineSet(const std::vector<TextLine>& original,
	const TextFilterEngine& engine, FilteredLineSet& result)
{
	result.storage.reserve(original.size());
	result.originalOffsets.reserve(original.size());
	for (const TextLine& line : original) {
		result.storage.emplace_back();
		result.originalOffsets.emplace_back();
		engine.ApplyLine(line.text, line.length, result.storage.back(),
			result.originalOffsets.back());
	}

	result.lines.reserve(original.size());
	for (size_t i = 0; i < original.size(); i++) {
		const std::string& text = result.storage[i];
		result.lines.push_back({text.data(), (int32)text.size(),
			original[i].offset, original[i].terminated});
	}
}


void
FindFilteredCharacterDifferences(const TextLine& leftFiltered,
	const TextLine& rightFiltered, const std::vector<int32>& leftOffsets,
	const std::vector<int32>& rightOffsets,
	const TextLine& leftOriginal, const TextLine& rightOriginal,
	std::vector<LineRange>& leftRanges,
	std::vector<LineRange>& rightRanges)
{
	TextLine left = leftFiltered;
	TextLine right = rightFiltered;
	left.offset = 0;
	right.offset = 0;

	std::vector<LineRange> leftLocal;
	std::vector<LineRange> rightLocal;
	FindCharacterDifferences(left, right, leftLocal, rightLocal);

	auto appendMapped = [](const std::vector<LineRange>& localRanges,
		const std::vector<int32>& offsets, int32 originalLineOffset,
		std::vector<LineRange>& output) {
		for (const LineRange& range : localRanges) {
			bool haveRun = false;
			int32 runStart = 0;
			int32 runEnd = 0;
			for (int32 i = range.start; i < range.end; i++) {
				if (i < 0 || i >= (int32)offsets.size())
					continue;
				int32 position = originalLineOffset + offsets[i];
				if (haveRun && position == runEnd) {
					runEnd++;
					continue;
				}
				if (haveRun)
					AppendAbsoluteRange(output, runStart, runEnd);
				runStart = position;
				runEnd = position + 1;
				haveRun = true;
			}
			if (haveRun)
				AppendAbsoluteRange(output, runStart, runEnd);
		}
	};

	appendMapped(leftLocal, leftOffsets, leftOriginal.offset, leftRanges);
	appendMapped(rightLocal, rightOffsets, rightOriginal.offset, rightRanges);
}


DiffResult
ComputeLineDiff(const char* leftText, int32 leftLength,
	const char* rightText, int32 rightLength, bool ignoreWhitespace,
	const TextFilterList& textFilters)
{
	std::vector<TextLine> leftOriginal = SplitIntoLines(leftText, leftLength);
	std::vector<TextLine> rightOriginal = SplitIntoLines(rightText,
		rightLength);

	TextFilterEngine filterEngine(textFilters);
	bool filtering = filterEngine.HasActiveFilters();
	FilteredLineSet leftFiltered;
	FilteredLineSet rightFiltered;
	if (filtering) {
		BuildFilteredLineSet(leftOriginal, filterEngine, leftFiltered);
		BuildFilteredLineSet(rightOriginal, filterEngine, rightFiltered);
	}
	const std::vector<TextLine>& left = filtering
		? leftFiltered.lines : leftOriginal;
	const std::vector<TextLine>& right = filtering
		? rightFiltered.lines : rightOriginal;

	int32 leftCount = (int32)left.size();
	int32 rightCount = (int32)right.size();
	std::vector<std::pair<int32, int32>> matches;

	int32 prefix = 0;
	while (prefix < leftCount && prefix < rightCount
		&& LinesEqual(left[prefix], right[prefix], ignoreWhitespace)) {
		matches.emplace_back(prefix, prefix);
		prefix++;
	}

	int32 suffix = 0;
	while (suffix < leftCount - prefix && suffix < rightCount - prefix
		&& LinesEqual(left[leftCount - suffix - 1],
			right[rightCount - suffix - 1], ignoreWhitespace)) {
		suffix++;
	}

	std::vector<std::pair<int32, int32>> anchors = FindPatienceAnchors(left,
		prefix, leftCount - suffix, right, prefix, rightCount - suffix,
		ignoreWhitespace);
	int32 gapLeftCursor = prefix;
	int32 gapRightCursor = prefix;
	for (const std::pair<int32, int32>& anchor : anchors) {
		std::vector<std::pair<int32, int32>> middleMatches;
		FindMiddleMatches(left, gapLeftCursor, anchor.first, right,
			gapRightCursor, anchor.second, ignoreWhitespace, middleMatches);
		matches.insert(matches.end(), middleMatches.begin(),
			middleMatches.end());
		matches.push_back(anchor);
		gapLeftCursor = anchor.first + 1;
		gapRightCursor = anchor.second + 1;
	}
	std::vector<std::pair<int32, int32>> middleMatches;
	FindMiddleMatches(left, gapLeftCursor, leftCount - suffix, right,
		gapRightCursor, rightCount - suffix, ignoreWhitespace, middleMatches);
	matches.insert(matches.end(), middleMatches.begin(), middleMatches.end());
	for (int32 i = suffix; i > 0; i--) {
		matches.emplace_back(leftCount - i, rightCount - i);
	}

	DiffResult result;
	int32 leftCursor = 0;
	int32 rightCursor = 0;
	auto addChunk = [&](int32 leftEnd, int32 rightEnd) {
		if (leftCursor == leftEnd && rightCursor == rightEnd)
			return;
		auto offset = [](const std::vector<TextLine>& lines, int32 index,
			int32 length) {
			return index < (int32)lines.size() ? lines[index].offset : length;
		};
		bool inserted = leftCursor == leftEnd || rightCursor == rightEnd;
		DifferenceChunk chunk = {
			{{leftCursor, leftEnd}, {rightCursor, rightEnd}},
			{{offset(leftOriginal, leftCursor, leftLength),
					offset(leftOriginal, leftEnd, leftLength)},
				{offset(rightOriginal, rightCursor, rightLength),
					offset(rightOriginal, rightEnd, rightLength)}},
			inserted ? kInsertedChunk : kChangedChunk
		};
		result.chunks.push_back(chunk);
		std::vector<LineRange>& leftLines = inserted
			? result.leftInsertions : result.leftDifferences;
		std::vector<LineRange>& rightLines = inserted
			? result.rightInsertions : result.rightDifferences;
		if (leftCursor < leftEnd)
			leftLines.push_back(chunk.lines[0]);
		if (rightCursor < rightEnd)
			rightLines.push_back(chunk.lines[1]);

		// An inserted block has nothing to compare on the other side.
		if (inserted)
			return;

		// Pair the lines that still have characters in common. Only paired
		// lines get character differences; the others are added or removed
		// as a whole.
		int32 chunkLeft = leftEnd - leftCursor;
		int32 chunkRight = rightEnd - rightCursor;
		std::vector<int32> leftPair(chunkLeft, -1);
		std::vector<int32> rightPair(chunkRight, -1);
		int32 leftIndex = 0;
		int32 rightIndex = 0;
		while (leftIndex < chunkLeft && rightIndex < chunkRight) {
			const TextLine& leftLine = left[leftCursor + leftIndex];
			const TextLine& rightLine = right[rightCursor + rightIndex];
			if (LineSimilarity(leftLine, rightLine) > 0) {
				leftPair[leftIndex] = rightIndex;
				rightPair[rightIndex] = leftIndex;
				leftIndex++;
				rightIndex++;
				continue;
			}

			// Skip the line that does not match the other side.
			int64 skipLeft = leftIndex + 1 < chunkLeft
				? LineSimilarity(left[leftCursor + leftIndex + 1], rightLine)
				: -1;
			int64 skipRight = rightIndex + 1 < chunkRight
				? LineSimilarity(leftLine, right[rightCursor + rightIndex + 1])
				: -1;
			if (skipLeft >= skipRight && leftIndex + 1 < chunkLeft)
				leftIndex++;
			else
				rightIndex++;
		}

		for (int32 i = 0; i < chunkLeft; i++) {
			const TextLine& line = left[leftCursor + i];
			const TextLine& originalLine = leftOriginal[leftCursor + i];
			if (leftPair[i] < 0) {
				AppendCharacterRange(result.leftCharacterDifferences,
					originalLine, 0, originalLine.length);
				continue;
			}
			const TextLine& other = right[rightCursor + leftPair[i]];
			if (line.length == other.length
				&& (line.length == 0
					|| memcmp(line.text, other.text, line.length) == 0)) {
				continue;
			}
			if (!filtering) {
				FindCharacterDifferences(line, other,
					result.leftCharacterDifferences,
					result.rightCharacterDifferences);
				continue;
			}

			int32 otherIndex = rightCursor + leftPair[i];
			std::vector<LineRange> leftLocal;
			std::vector<LineRange> rightLocal;
			FindFilteredCharacterDifferences(line, other,
				leftFiltered.originalOffsets[leftCursor + i],
				rightFiltered.originalOffsets[otherIndex],
				originalLine, rightOriginal[otherIndex], leftLocal, rightLocal);
			for (const LineRange& range : leftLocal)
				AppendAbsoluteRange(result.leftCharacterDifferences,
					range.start, range.end);
			for (const LineRange& range : rightLocal)
				AppendAbsoluteRange(result.rightCharacterDifferences,
					range.start, range.end);
		}
		for (int32 i = 0; i < chunkRight; i++) {
			if (rightPair[i] >= 0)
				continue;
			const TextLine& line = rightOriginal[rightCursor + i];
			AppendCharacterRange(result.rightCharacterDifferences, line, 0,
				line.length);
		}
	};
	for (const std::pair<int32, int32>& match : matches) {
		addChunk(match.first, match.second);
		leftCursor = match.first + 1;
		rightCursor = match.second + 1;
	}
	addChunk(leftCount, rightCount);

	BuildLineMap(leftCount, rightCount, matches, false,
		result.leftToRight);
	BuildLineMap(rightCount, leftCount, matches, true,
		result.rightToLeft);
	return result;
}


status_t
LoadFileContents(const char* path, BString* contents)
{
	BFile file(path, B_READ_ONLY);
	status_t status = file.InitCheck();
	if (status != B_OK) {
		fprintf(stderr, "Unable to open file '%s': %d\n", path, status);
		return status;
	}

	char buffer[64 * 1024];
	while (true) {
		ssize_t bytesRead = file.Read(buffer, sizeof(buffer));
		if (bytesRead < 0) {
			fprintf(stderr, "Unable to read file '%s': %s\n", path,
				strerror(errno));
			return B_ERROR;
		}
		if (bytesRead == 0)
			break;
		if (contents->Length() > INT32_MAX - bytesRead)
			return B_BAD_VALUE;

		contents->Append(buffer, bytesRead);
	}

	return B_OK;
}


} // namespace


class EmptyPaneOverlayView : public BView {
public:
	EmptyPaneOverlayView(BTextView* textView)
		:
		BView("empty_pane_overlay", B_WILL_DRAW),
		fTextView(textView),
		fInfoIcon(NULL)
	{
		rgb_color background = ui_color(B_PANEL_BACKGROUND_COLOR);
		SetViewColor(background);
		SetLowColor(background);
		SetResizingMode(B_FOLLOW_NONE);
	}

	~EmptyPaneOverlayView() override
	{
		delete fInfoIcon;
	}

	// This view never takes focus; clicks go to the text view below it.
	void MakeFocus(bool focus = true) override
	{
	}

	void MouseDown(BPoint where) override
	{
		if (fTextView != NULL)
			fTextView->MouseDown(ConvertToParent(where));
	}

	void MouseUp(BPoint where) override
	{
		if (fTextView != NULL)
			fTextView->MouseUp(ConvertToParent(where));
	}

	void MouseMoved(BPoint where, uint32 code,
		const BMessage* dragMessage) override
	{
		if (fTextView != NULL && dragMessage == NULL)
			fTextView->MouseMoved(ConvertToParent(where), code, NULL);
	}

	void Draw(BRect updateRect) override
	{
		BRect viewport = Bounds();
		float margin = 12.0f;
		float padding = 12.0f;
		float iconSize = 32.0f;
		float gap = 12.0f;

		BRect box(viewport.left + margin, viewport.top + margin,
			viewport.right - margin, viewport.bottom - margin);
		if (box.Width() < iconSize + gap + 32.0f || box.Height() <= 0.0f)
			return;

		BFont font(be_plain_font);
		font_height metrics;
		font.GetHeight(&metrics);
		float lineHeight = ceilf(metrics.ascent + metrics.descent
			+ metrics.leading);
		float textWidth = box.Width() - 2.0f * padding - iconSize - gap;

		BString text(B_TRANSLATE("No file is loaded in this pane. "
			"Choose a file with the field and button above, or type or "
			"paste text here."));
		std::vector<BString> lines;
		BString current;
		int32 position = 0;
		while (position < text.Length()) {
			while (position < text.Length() && text[position] == ' ')
				position++;
			int32 start = position;
			while (position < text.Length() && text[position] != ' ')
				position++;
			if (start == position)
				break;

			BString word(text.String() + start, position - start);
			BString candidate(current);
			if (candidate.Length() > 0)
				candidate << " ";
			candidate << word;
			if (current.Length() > 0
				&& font.StringWidth(candidate.String()) > textWidth) {
				lines.push_back(current);
				current = word;
			} else {
				current = candidate;
			}
		}
		if (current.Length() > 0)
			lines.push_back(current);

		float rowsHeight = std::max(iconSize,
			lineHeight * (float)lines.size());
		box.bottom = box.top + 2.0f * padding + rowsHeight - 1.0f;

		rgb_color panelColor = ui_color(B_PANEL_BACKGROUND_COLOR);
		rgb_color textColor = ui_color(B_PANEL_TEXT_COLOR);
		SetDrawingMode(B_OP_COPY);
		SetHighColor(tint_color(panelColor, B_LIGHTEN_1_TINT));
		FillRoundRect(box, 6.0f, 6.0f);
		SetHighColor(tint_color(panelColor, B_DARKEN_2_TINT));
		StrokeRoundRect(box, 6.0f, 6.0f);

		float iconX = box.left + padding;
		float iconY = box.top + padding;
		if (fInfoIcon == NULL) {
			fInfoIcon = new(std::nothrow) BBitmap(
				BRect(0, 0, (int32)iconSize - 1, (int32)iconSize - 1),
				B_RGBA32);
			if (fInfoIcon == NULL
				|| BIconUtils::GetSystemIcon("dialog-information",
					fInfoIcon) != B_OK) {
				delete fInfoIcon;
				fInfoIcon = NULL;
			}
		}
		if (fInfoIcon != NULL) {
			SetDrawingMode(B_OP_OVER);
			DrawBitmap(fInfoIcon, fInfoIcon->Bounds(),
				BRect(iconX, iconY, iconX + iconSize - 1.0f,
					iconY + iconSize - 1.0f),
				B_FILTER_BITMAP_BILINEAR);
		}

		BFont oldFont;
		GetFont(&oldFont);
		SetFont(&font);
		SetHighColor(textColor);
		SetDrawingMode(B_OP_OVER);
		float textX = iconX + iconSize + gap;
		float baseline = box.top + padding + metrics.ascent + 1.0f;
		for (const BString& line : lines) {
			MovePenTo(textX, floorf(baseline));
			DrawString(line.String());
			baseline += lineHeight;
		}
		SetDrawingMode(B_OP_COPY);
		SetFont(&oldFont);
	}

private:
	BTextView*			fTextView;
	BBitmap*				fInfoIcon;
};


class DifferenceTextView : public BTextView {
public:
	DifferenceTextView(const char* name, MergeFileView* owner)
		:
		// BTextView updates its own scrollbar ranges as its viewport changes.
		BTextView(name, be_fixed_font, NULL,
			B_WILL_DRAW | B_PULSE_NEEDED | B_SCROLL_VIEW_AWARE),
		fOwner(owner),
		fOther(NULL),
		fEmptyOverlay(NULL),
		fShowWhitespace(false),
		fShowLineNumbers(false),
		fLineNumberWidth(0.0f),
		fDifferenceVersion(0),
		fSuppressChanges(false),
		fApplyingMerge(false),
		fHasMergeUndo(false),
		fMergeOffset(0),
		fModified(false),
		fSyncing(false)
	{
		MakeEditable(true);
		MakeSelectable(true);
		SetDoesUndo(true);
		SetWordWrap(false);

		// The pane is always inside a BScrollView. Without this, a layout
		// invalidation (for example from hiding the empty-pane overlay) makes
		// the text view report its full text height as minimum size, which
		// expands the scroll view past the window instead of scrolling.
		SetExplicitMinSize(BSize(0, 0));

		fEmptyOverlay = new EmptyPaneOverlayView(this);
		AddChild(fEmptyOverlay);
		fEmptyOverlay->Hide();
	}

	void SetOther(DifferenceTextView* other)
	{
		fOther = other;
	}

	void AttachedToWindow() override
	{
		BTextView::AttachedToWindow();
		_UpdateEmptyBackground();
		_UpdateEmptyOverlay();
	}

	void FrameResized(float width, float height) override
	{
		BTextView::FrameResized(width, height);
		_UpdateEmptyOverlay();
		Invalidate();
		if (fOwner != NULL)
			fOwner->_InvalidateLinks();
	}

	void SetContents(const char* text, int32 length)
	{
		fSuppressChanges = true;
		fHasMergeUndo = false;
		SetDoesUndo(false);
		BTextView::SetText(text, length);
		SetDoesUndo(true);
		fSavedText.assign(Text(), TextLength());
		fModified = false;
		fSuppressChanges = false;
		_UpdateLineNumberWidth();
		_UpdateEmptyBackground();
		_UpdateEmptyOverlay();
		Invalidate();
	}

	bool IsModified() const { return fModified; }

	// Exchange text, saved state, selection and scroll position with another
	// pane, without touching the files on disk.
	void SwapContentsWith(DifferenceTextView* other)
	{
		if (other == NULL || other == this)
			return;

		std::string otherText(other->Text(), other->TextLength());
		std::string otherSaved(other->fSavedText);
		bool otherModified = other->fModified;
		BPoint otherScroll(other->Bounds().LeftTop());
		int32 otherStart;
		int32 otherEnd;
		other->GetSelection(&otherStart, &otherEnd);

		std::string text(Text(), TextLength());
		std::string saved(fSavedText);
		bool modified = fModified;
		BPoint scroll(Bounds().LeftTop());
		int32 start;
		int32 end;
		GetSelection(&start, &end);

		_RestoreContents(otherText, otherSaved, otherModified, otherScroll,
			otherStart, otherEnd);
		other->_RestoreContents(text, saved, modified, scroll, start, end);
	}

	void MarkSaved()
	{
		fSavedText.assign(Text(), TextLength());
		fModified = false;
	}

	void MakeFocus(bool focus = true) override
	{
		BTextView::MakeFocus(focus);
		if (fOwner == NULL)
			return;
		if (focus && IsFocus())
			fOwner->_SetActiveTextView(this);
		else
			fOwner->_UpdateNavigationState();
	}

	void Select(int32 startOffset, int32 endOffset) override
	{
		BTextView::Select(startOffset, endOffset);
		if (fOwner != NULL)
			fOwner->_UpdateNavigationState();
	}

	void Merge(int32 start, int32 end, const std::string& text)
	{
		fMergeText = text;
		fMergeOffset = start;
		fApplyingMerge = true;
		Select(start, end);
		// Clear records the original range in BTextView's native undo buffer.
		Clear();
		if (!fMergeText.empty())
			Insert(start, fMergeText.data(), (int32)fMergeText.size());
		Select(start + (int32)fMergeText.size(),
			start + (int32)fMergeText.size());
		fHasMergeUndo = true;
		fApplyingMerge = false;
	}

	void Undo(BClipboard* clipboard) override
	{
		bool isRedo = false;
		if (!fHasMergeUndo || UndoState(&isRedo) != B_UNDO_CLEAR) {
			fHasMergeUndo = false;
			BTextView::Undo(clipboard);
			return;
		}

		fApplyingMerge = true;
		// The native undo restores or clears the old range; handle the new
		// range around it so its undo/redo state stays in sync.
		if (!isRedo && !fMergeText.empty())
			Delete(fMergeOffset, fMergeOffset + (int32)fMergeText.size());
		BTextView::Undo(clipboard);
		if (isRedo) {
			if (!fMergeText.empty())
				Insert(fMergeOffset, fMergeText.data(), (int32)fMergeText.size());
			Select(fMergeOffset + (int32)fMergeText.size(),
				fMergeOffset + (int32)fMergeText.size());
		}
		fApplyingMerge = false;
	}

	void SetShowWhitespace(bool showWhitespace)
	{
		if (fShowWhitespace == showWhitespace)
			return;

		fShowWhitespace = showWhitespace;
		Invalidate();
	}

	// The line numbers are drawn in a gutter to the left of the text. The
	// text itself is shifted right with a left inset, so the numbers are
	// never part of the buffer.
	void SetShowLineNumbers(bool showLineNumbers)
	{
		if (fShowLineNumbers == showLineNumbers)
			return;

		fShowLineNumbers = showLineNumbers;
		_UpdateLineNumberWidth();
		Invalidate();
	}

	void SetDifferenceData(const std::vector<LineRange>& changedLines,
		const std::vector<LineRange>& insertedLines,
		const std::vector<LineRange>& characterRanges,
		const std::vector<float>& lineMap)
	{
		fDifferenceRanges = changedLines;
		fInsertedRanges = insertedLines;
		fCharacterRanges = characterRanges;
		fLineToPeer = lineMap;
		fDifferenceVersion++;
		Invalidate();
	}

	const std::vector<LineRange>& DifferenceRanges() const
	{
		return fDifferenceRanges;
	}

	const std::vector<LineRange>& InsertedRanges() const
	{
		return fInsertedRanges;
	}

	uint64 DifferenceVersion() const
	{
		return fDifferenceVersion;
	}

	void ScrollTo(BPoint where) override
	{
		BTextView::ScrollTo(where);
		if (TextLength() == 0)
			_UpdateEmptyOverlay();
		if (fOwner != NULL)
			fOwner->_InvalidateLinks();

		if (fOther == NULL || fSyncing || fOther->fSyncing)
			return;

		BScrollBar* peerHorizontal = fOther->ScrollBar(B_HORIZONTAL);
		BScrollBar* peerVertical = fOther->ScrollBar(B_VERTICAL);
		float horizontalValue = Bounds().left;
		float verticalValue = 0.0f;
		if (!fLineToPeer.empty() && fOther->CountLines() > 0) {
			int32 sourceLine = LineAt(BPoint(0, Bounds().top));
			sourceLine = std::max(0, std::min(sourceLine,
				(int32)fLineToPeer.size() - 1));

			float sourceHeight = LineHeight(sourceLine);
			float sourceTop = PointAt(OffsetAt(sourceLine)).y;
			float sourceFraction = sourceHeight > 0
				? (Bounds().top - sourceTop) / sourceHeight : 0.0f;
			sourceFraction = std::max(0.0f,
				std::min(sourceFraction, 1.0f));

			float peerLine = fLineToPeer[sourceLine];
			if (sourceLine + 1 < (int32)fLineToPeer.size()) {
				peerLine += sourceFraction
					* (fLineToPeer[sourceLine + 1] - peerLine);
			} else {
				peerLine += sourceFraction;
			}
			peerLine = std::max(0.0f, std::min(peerLine,
				(float)fOther->CountLines() - 1));
			int32 destinationLine = (int32)floorf(peerLine);
			float destinationFraction = peerLine - destinationLine;
			float destinationTop
				= fOther->PointAt(fOther->OffsetAt(destinationLine)).y;
			verticalValue = destinationTop
				+ destinationFraction * fOther->LineHeight(destinationLine);
		} else if (peerVertical != NULL) {
			BScrollBar* sourceVertical = ScrollBar(B_VERTICAL);
			float sourceMinimum = 0.0f;
			float sourceMaximum = 0.0f;
			float peerMinimum;
			float peerMaximum;
			peerVertical->GetRange(&peerMinimum, &peerMaximum);
			float progress = 0.0f;
			if (sourceVertical != NULL) {
				sourceVertical->GetRange(&sourceMinimum, &sourceMaximum);
				if (sourceMaximum > sourceMinimum) {
					progress = (sourceVertical->Value() - sourceMinimum)
						/ (sourceMaximum - sourceMinimum);
				}
			}
			verticalValue = peerMinimum
				+ progress * (peerMaximum - peerMinimum);
		}

		fSyncing = true;
		if (peerHorizontal != NULL) {
			float minimum;
			float maximum;
			peerHorizontal->GetRange(&minimum, &maximum);
			peerHorizontal->SetValue(std::max(minimum,
				std::min(horizontalValue, maximum)));
		}
		if (peerVertical != NULL) {
			float minimum;
			float maximum;
			peerVertical->GetRange(&minimum, &maximum);
			peerVertical->SetValue(std::max(minimum,
				std::min(verticalValue, maximum)));
		}
		fSyncing = false;
	}

	void Draw(BRect updateRect) override
	{
		BTextView::Draw(updateRect);

		_DrawLineBackgrounds(fDifferenceRanges, kChangedLineColor, updateRect);
		_DrawLineBackgrounds(fInsertedRanges, kInsertedLineColor, updateRect);

		// Paint the differing characters with a stronger shade and draw their
		// glyphs again on top. BTextView re-clips itself while it draws, so
		// the region cannot be used as a drawing clip here.
		rgb_color characterColor = kChangedCharacterColor;
		BRegion visible(updateRect & Bounds());
		int32 selectionStart, selectionEnd;
		GetSelection(&selectionStart, &selectionEnd);

		// Leave the caret column unpainted; the fill would hide it.
		BRect caretRect;
		bool hasCaret = IsFocus() && selectionStart == selectionEnd;
		if (hasCaret) {
			float height = 0.0f;
			BPoint point = PointAt(selectionStart, &height);
			caretRect.Set(point.x, point.y, point.x, point.y + height - 1.0f);
		}

		for (const LineRange& range : fCharacterRanges) {
			BRegion region;
			GetTextRegion(range.start, range.end, &region);
			region.IntersectWith(&visible);
			if (hasCaret)
				region.Exclude(caretRect);
			if (region.CountRects() == 0)
				continue;

			SetHighColor(characterColor);
			FillRegion(&region, B_SOLID_HIGH);
			_DrawCharacterText(range.start, range.end);

			// The fill removed the inverted selection; put it back.
			bool active = Window() != NULL && Window()->IsActive();
			if (active && selectionStart < selectionEnd
				&& selectionStart < range.end && selectionEnd > range.start) {
				Highlight(std::max(selectionStart, range.start),
					std::min(selectionEnd, range.end));
			}
		}

		if (fShowWhitespace)
			_DrawWhitespace();

		if (fShowLineNumbers)
			_DrawLineNumbers(updateRect);
	}

protected:
	void InsertText(const char* text, int32 length, int32 offset,
		const text_run_array* runs) override
	{
		bool wasEmpty = TextLength() == 0;
		if (!fApplyingMerge)
			fHasMergeUndo = false;
		BTextView::InsertText(text, length, offset, runs);
		_UpdateLineNumberWidth();
		if (wasEmpty != (TextLength() == 0)) {
			_UpdateEmptyBackground();
			_UpdateEmptyOverlay();
			Invalidate();
		}
		if (!fSuppressChanges && fOwner != NULL) {
			_UpdateModified();
			fOwner->_RequestDiffUpdate();
		}
	}

	void DeleteText(int32 fromOffset, int32 toOffset) override
	{
		bool wasEmpty = TextLength() == 0;
		if (!fApplyingMerge)
			fHasMergeUndo = false;
		BTextView::DeleteText(fromOffset, toOffset);
		_UpdateLineNumberWidth();
		if (wasEmpty != (TextLength() == 0)) {
			_UpdateEmptyBackground();
			_UpdateEmptyOverlay();
			Invalidate();
		}
		if (!fSuppressChanges && fOwner != NULL) {
			_UpdateModified();
			fOwner->_RequestDiffUpdate();
		}
	}

private:
	// Show the overlay above the text view only while the pane has no text,
	// and keep it the same size as the visible part of the text view.
	void _UpdateEmptyOverlay()
	{
		if (fEmptyOverlay == NULL)
			return;
		if (TextLength() != 0) {
			if (!fEmptyOverlay->IsHidden())
				fEmptyOverlay->Hide();
			return;
		}

		BRect bounds = Bounds();
		fEmptyOverlay->MoveTo(bounds.LeftTop());
		fEmptyOverlay->ResizeTo(bounds.Width(), bounds.Height());
		if (fEmptyOverlay->IsHidden())
			fEmptyOverlay->Show();
	}

	// The empty pane paints the overlay background itself, so the pane's
	// background pass and the overlay never paint different colors over each
	// other during a resize.
	void _UpdateEmptyBackground()
	{
		if (TextLength() == 0) {
			rgb_color background = ui_color(B_PANEL_BACKGROUND_COLOR);
			SetViewColor(background);
			SetLowColor(background);
		} else {
			SetViewUIColor(B_DOCUMENT_BACKGROUND_COLOR);
			SetLowUIColor(B_DOCUMENT_BACKGROUND_COLOR);
		}
	}

	void _DrawLineBackgrounds(const std::vector<LineRange>& ranges,
		rgb_color color, BRect updateRect)
	{
		rgb_color previousViewColor = ViewColor();
		for (const LineRange& range : ranges) {
			int32 firstLine = std::max(0, range.start);
			int32 endLine = std::min(CountLines(), range.end);
			for (int32 line = firstLine; line < endLine; line++) {
				float height = LineHeight(line);
				if (height <= 0.0f)
					continue;
				float top = PointAt(OffsetAt(line)).y;
				BRect lineFrame(Bounds().left, top, Bounds().right,
					top + height - 1.0f);
				BRect drawFrame = lineFrame & updateRect;
				if (!drawFrame.IsValid())
					continue;

				BRegion clip(drawFrame);
				ConstrainClippingRegion(&clip);
				SetViewColor(color);
				BTextView::Draw(drawFrame);
				SetViewColor(previousViewColor);
				SetLowColor(previousViewColor);
				ConstrainClippingRegion(NULL);
			}
		}
	}

	// Draw the text of a character difference again, on top of the darker
	// highlight. Tab stops are handled by drawing each segment separately.
	void _DrawCharacterText(int32 start, int32 end)
	{
		const char* text = Text();
		int32 length = TextLength();
		end = std::min(end, length);
		if (start >= end)
			return;

		BFont font;
		rgb_color color;
		GetFontAndColor(start, &font, &color);
		font_height metrics;
		font.GetHeight(&metrics);

		SetFont(&font);
		SetHighColor(color);
		SetDrawingMode(B_OP_OVER);

		int32 position = start;
		while (position < end) {
			if (text[position] == '\t') {
				position++;
				continue;
			}

			int32 segmentEnd = position;
			while (segmentEnd < end && text[segmentEnd] != '\t')
				segmentEnd++;
			// Keep whole UTF-8 characters, so the drawn text stays valid.
			while (segmentEnd < length
				&& ((unsigned char)text[segmentEnd] & 0xC0) == 0x80) {
				segmentEnd++;
			}

			int32 segmentStart = position;
			while (segmentStart > 0
				&& ((unsigned char)text[segmentStart] & 0xC0) == 0x80) {
				segmentStart--;
			}

			int32 count = segmentEnd - segmentStart;
			if (count > 0) {
				BPoint point = PointAt(segmentStart);
				MovePenTo(point.x, point.y + metrics.ascent + 1.0f);
				DrawString(text + segmentStart, count);
			}
			position = segmentEnd;
		}

		SetDrawingMode(B_OP_COPY);
	}

	// Mark spaces with a dot, tabs and line ends with an arrow, like Meld does.
	void _DrawWhitespace()
	{
		const char* text = Text();
		int32 length = TextLength();
		int32 lineCount = CountLines();
		if (length == 0 || lineCount == 0)
			return;

		BFont font;
		GetFont(&font);
		font_height metrics;
		font.GetHeight(&metrics);

		int32 firstLine = std::max(0, LineAt(BPoint(0, Bounds().top)));
		int32 lastLine = std::min(lineCount - 1,
			LineAt(BPoint(0, Bounds().bottom)));

		SetHighColor(kWhitespaceColor);
		for (int32 line = firstLine; line <= lastLine; line++) {
			int32 start = OffsetAt(line);
			int32 end = line + 1 < lineCount ? OffsetAt(line + 1) : length;
			if (end <= start)
				continue;

			float height = LineHeight(line);
			if (height <= 0.0f)
				continue;
			float top = PointAt(start).y;
			float y = floorf(top + metrics.ascent);
			float yCenter = floorf(top + height / 2.0f);
			float lineEnd = PointAt(start).x + LineWidth(line);

			for (int32 offset = start; offset < end; offset++) {
				char c = text[offset];
				if (c != ' ' && c != '\t')
					continue;

				float left = PointAt(offset).x;
				float right = offset + 1 < end ? PointAt(offset + 1).x
					: lineEnd;
				if (right <= left)
					continue;

				// Space: a small dot in the middle of the line.
				if (c == ' ') {
					float x = floorf((left + right) / 2.0f);
					FillRect(BRect(x, yCenter - 1.0f, x + 1.0f, yCenter));
					continue;
				}

				// Tab: a line up to the next tab stop, with an arrow tip.
				StrokeLine(BPoint(left + 1.0f, y), BPoint(right - 1.0f, y));
				StrokeLine(BPoint(right - 3.0f, y - 2.0f), BPoint(right - 1.0f, y));
				StrokeLine(BPoint(right - 3.0f, y + 2.0f), BPoint(right - 1.0f, y));
			}

			if (text[end - 1] == '\n') {
				// Line end: an arrow that points back to the text.
				float x = lineEnd + 2.0f;
				StrokeLine(BPoint(x, y), BPoint(x + 7.0f, y));
				StrokeLine(BPoint(x, y), BPoint(x + 2.0f, y - 2.0f));
				StrokeLine(BPoint(x, y), BPoint(x + 2.0f, y + 2.0f));
				StrokeLine(BPoint(x + 7.0f, y - 3.0f), BPoint(x + 7.0f, y));
			}
		}
	}

	void _RestoreContents(const std::string& text, const std::string& saved,
		bool modified, BPoint scroll, int32 start, int32 end)
	{
		SetContents(text.data(), (int32)text.size());
		fSavedText = saved;
		fModified = modified;

		int32 length = TextLength();
		start = std::max(0, std::min(start, length));
		end = std::max(start, std::min(end, length));
		Select(start, end);
		ScrollTo(scroll);
		Invalidate();
	}

	void _UpdateModified()
	{
		bool modified = fSavedText.size() != (size_t)TextLength()
			|| fSavedText.compare(0, fSavedText.size(), Text(),
				TextLength()) != 0;
		if (modified != fModified) {
			fModified = modified;
			fOwner->_TextChanged();
		}
	}

	// Count the digits of the line count, with room for two digits.
	int32 _LineNumberDigits() const
	{
		int32 digits = 1;
		for (int32 lines = CountLines(); lines >= 10; lines /= 10)
			digits++;
		return std::max(2, digits);
	}

	// Shift the text right by the width of the gutter. SetTextRect() is used
	// here instead of SetInsets(), because SetInsets() invalidates the layout
	// and the layout then grows the view to the size of the whole text.
	void _SetTextInset(float inset)
	{
		BRect textRect(Bounds());
		textRect.left = Bounds().left + inset;
		SetTextRect(textRect);
	}

	// Keep the gutter wide enough for the line count and shift the text right
	// by the same amount with a left inset.
	void _UpdateLineNumberWidth()
	{
		if (!fShowLineNumbers) {
			if (fLineNumberWidth == 0.0f)
				return;
			fLineNumberWidth = 0.0f;
			_SetTextInset(0.0f);
			return;
		}

		char sample[16];
		int32 digits = std::min(_LineNumberDigits(),
			(int32)sizeof(sample) - 1);
		for (int32 i = 0; i < digits; i++)
			sample[i] = '8';
		sample[digits] = '\0';

		BFont font;
		GetFont(&font);
		float width = ceilf(font.StringWidth(sample)) + 10.0f;
		if (width < 24.0f)
			width = 24.0f;
		fLineNumberWidth = width;
		// SetTextRect() does nothing when the text rect is unchanged.
		_SetTextInset(width);
	}

	// The background of a line in the gutter. The merge chunk colors win over
	// the plain view color, in the same order as _DrawLineBackgrounds.
	rgb_color _LineBackgroundColor(int32 line) const
	{
		for (const LineRange& range : fInsertedRanges) {
			if (line >= range.start && line < range.end)
				return kInsertedLineColor;
		}
		for (const LineRange& range : fDifferenceRanges) {
			if (line >= range.start && line < range.end)
				return kChangedLineColor;
		}
		return ViewColor();
	}

	// Draw the line numbers along the left edge. The text is clipped at the
	// inset, so the numbers never touch the buffer or its selection.
	void _DrawLineNumbers(BRect updateRect)
	{
		if (fLineNumberWidth <= 0.0f || CountLines() <= 0)
			return;

		BRect gutter(Bounds().left, Bounds().top,
			Bounds().left + fLineNumberWidth - 1.0f, Bounds().bottom);
		BRect dirty = gutter & updateRect;
		if (!dirty.IsValid())
			return;

		BRegion clip(dirty);
		ConstrainClippingRegion(&clip);

		BFont font;
		GetFont(&font);
		font_height metrics;
		font.GetHeight(&metrics);
		SetFont(&font);

		int32 firstLine = std::max(0, LineAt(BPoint(0.0f, dirty.top)));
		int32 lastLine = std::min(CountLines() - 1,
			LineAt(BPoint(0.0f, dirty.bottom)));

		SetHighColor(ViewColor());
		FillRect(dirty);

		// Keep the line background of a merge chunk in the number area too.
		rgb_color viewColor = ViewColor();
		for (int32 line = firstLine; line <= lastLine; line++) {
			rgb_color color = _LineBackgroundColor(line);
			if (color == viewColor)
				continue;
			float rowHeight = LineHeight(line);
			if (rowHeight <= 0.0f)
				continue;
			float rowTop = PointAt(OffsetAt(line)).y;
			BRect row = BRect(gutter.left, rowTop, gutter.right,
				rowTop + rowHeight - 1.0f) & dirty;
			if (!row.IsValid())
				continue;
			SetHighColor(color);
			FillRect(row);
		}

		SetHighColor(tint_color(viewColor, B_DARKEN_1_TINT));
		StrokeLine(BPoint(gutter.right, dirty.top),
			BPoint(gutter.right, dirty.bottom));

		SetHighColor(kLineNumberColor);
		SetDrawingMode(B_OP_OVER);
		for (int32 line = firstLine; line <= lastLine; line++) {
			float height = LineHeight(line);
			if (height <= 0.0f)
				continue;
			float top = PointAt(OffsetAt(line)).y;
			if (top + height <= dirty.top || top > dirty.bottom)
				continue;

			char number[16];
			snprintf(number, sizeof(number), "%d", (int)(line + 1));
			float x = gutter.right - 4.0f
				- ceilf(font.StringWidth(number));
			MovePenTo(x, floorf(top + metrics.ascent + 1.0f));
			DrawString(number);
		}

		SetDrawingMode(B_OP_COPY);
		ConstrainClippingRegion(NULL);
	}

	MergeFileView* fOwner;
	DifferenceTextView* fOther;
	EmptyPaneOverlayView* fEmptyOverlay;
	bool fShowWhitespace;
	bool fShowLineNumbers;
	float fLineNumberWidth;
	uint64 fDifferenceVersion;
	std::vector<LineRange> fDifferenceRanges;
	std::vector<LineRange> fInsertedRanges;
	std::vector<LineRange> fCharacterRanges;
	std::vector<float> fLineToPeer;
	bool fSuppressChanges;
	bool fApplyingMerge;
	bool fHasMergeUndo;
	int32 fMergeOffset;
	std::string fMergeText;
	std::string fSavedText;
	bool fModified;
	bool fSyncing;
};

class DifferenceLinksView : public BView {
public:
	DifferenceLinksView(MergeFileView* owner, DifferenceTextView* left,
		DifferenceTextView* right)
		:
		BView("difference_links", B_WILL_DRAW | B_SUPPORTS_LAYOUT
			| B_FULL_UPDATE_ON_RESIZE),
		fOwner(owner),
		fHoverIndex(-1),
		fHoverSide(-1),
		fPressedIndex(-1),
		fPressedSide(-1),
		fMouseInside(false)
	{
		fViews[0] = left;
		fViews[1] = right;
		SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
		SetExplicitMinSize(BSize(64, B_SIZE_UNSET));
		SetExplicitPreferredSize(BSize(64, B_SIZE_UNSET));
		SetExplicitMaxSize(BSize(64, B_SIZE_UNLIMITED));
	}

	void SetChunks(const std::vector<DifferenceChunk>& chunks)
	{
		fChunks = chunks;
		fHoverIndex = fHoverSide = fPressedIndex = fPressedSide = -1;
		_UpdateHover();
		Invalidate();
	}

	const std::vector<DifferenceChunk>& Chunks() const { return fChunks; }

	void GeometryChanged()
	{
		_UpdateHover();
		Invalidate();
	}

	void Draw(BRect updateRect) override
	{
		SetHighColor(ViewColor());
		FillRect(updateRect);
		BRect visible = Bounds();
		for (int side = 0; side < 2; side++)
			visible = visible & _VisibleBounds(side);
		if (!visible.IsValid())
			return;
		BRegion clip(visible);
		ConstrainClippingRegion(&clip);
		for (size_t i = 0; i < fChunks.size(); i++) {
			float top[2], bottom[2];
			for (int side = 0; side < 2; side++)
				_ChunkExtent(fChunks[i], side, top[side], bottom[side]);
			if (std::max(bottom[0], bottom[1]) < Bounds().top
				|| std::min(top[0], top[1]) > Bounds().bottom)
				continue;

			// Limit off-screen coordinates while retaining the visible curve.
			for (int side = 0; side < 2; side++) {
				top[side] = std::max(Bounds().top - 10000.0f,
					std::min(top[side], Bounds().bottom + 10000.0f));
				bottom[side] = std::max(Bounds().top - 10000.0f,
					std::min(bottom[side], Bounds().bottom + 10000.0f));
			}
			float left = Bounds().left;
			float right = Bounds().right;
			float middle = (left + right) / 2.0f;
			BShape shape;
			shape.MoveTo(BPoint(left - 1.0f, top[0]));
			shape.BezierTo(BPoint(middle, top[0]), BPoint(middle, top[1]),
				BPoint(right + 1.0f, top[1]));
			shape.LineTo(BPoint(right + 1.0f, bottom[1]));
			shape.BezierTo(BPoint(middle, bottom[1]), BPoint(middle, bottom[0]),
				BPoint(left - 1.0f, bottom[0]));
			shape.Close();
			bool inserted = fChunks[i].kind == kInsertedChunk;
			MovePenTo(B_ORIGIN);
			SetHighColor(inserted ? kInsertedLineColor : kChangedLineColor);
			FillShape(&shape);
			SetHighColor(inserted ? kInsertedBorderColor : kChangedBorderColor);
			StrokeShape(&shape);
		}
		for (size_t i = 0; i < fChunks.size(); i++) {
			for (int side = 0; side < 2; side++) {
				BRect button;
				if (_ButtonRect(i, side, button))
					_DrawArrow(button, side, (int32)i == fHoverIndex
						&& side == fHoverSide);
			}
		}
		ConstrainClippingRegion(NULL);
	}

	void MouseMoved(BPoint where, uint32 transit, const BMessage*) override
	{
		int32 previousIndex = fHoverIndex;
		int32 previousSide = fHoverSide;
		fMousePosition = where;
		fMouseInside = transit != B_EXITED_VIEW && transit != B_OUTSIDE_VIEW;
		_UpdateHover();
		if (previousIndex != fHoverIndex || previousSide != fHoverSide)
			Invalidate();
	}

	void MouseDown(BPoint where) override
	{
		BMessage* message = Window() != NULL ? Window()->CurrentMessage() : NULL;
		int32 buttons;
		if (message != NULL && message->FindInt32("buttons", &buttons) == B_OK
			&& (buttons & B_PRIMARY_MOUSE_BUTTON) == 0)
			return;
		_HitTest(where, fPressedIndex, fPressedSide);
		if (fPressedIndex < 0)
			return;
		status_t status = SetMouseEventMask(B_POINTER_EVENTS,
			B_LOCK_WINDOW_FOCUS | B_NO_POINTER_HISTORY);
		if (status != B_OK) {
			fprintf(stderr, "Unable to track merge arrow: %d\n", status);
			fPressedIndex = fPressedSide = -1;
		}
	}

	void MouseUp(BPoint where) override
	{
		int32 index, side;
		_HitTest(where, index, side);
		bool activate = index >= 0 && index == fPressedIndex
			&& side == fPressedSide;
		fPressedIndex = fPressedSide = -1;
		if (activate)
			fOwner->_MergeChunk(index, side);
	}

private:
	void _UpdateHover()
	{
		fHoverIndex = fHoverSide = -1;
		if (fMouseInside && Window() != NULL)
			_HitTest(fMousePosition, fHoverIndex, fHoverSide);
	}

	BRect _VisibleBounds(int side) const
	{
		BRect visible = fViews[side]->Bounds();
		fViews[side]->ConvertToScreen(&visible);
		ConvertFromScreen(&visible);
		visible.left = Bounds().left;
		visible.right = Bounds().right;
		return visible;
	}

	void _ChunkExtent(const DifferenceChunk& chunk, int side, float& top,
		float& bottom) const
	{
		DifferenceTextView* view = fViews[side];
		const LineRange& bytes = chunk.bytes[side];
		BPoint start = view->PointAt(bytes.start);
		BPoint end = view->PointAt(bytes.end);
		if (bytes.end > bytes.start && bytes.end == view->TextLength()
			&& view->ByteAt(bytes.end - 1) != '\n') {
			float height;
			view->PointAt(bytes.end, &height);
			end.y += height;
		}
		view->ConvertToScreen(&start);
		view->ConvertToScreen(&end);
		ConvertFromScreen(&start);
		ConvertFromScreen(&end);
		top = start.y;
		bottom = std::max(top, end.y);
	}

	bool _ButtonRect(size_t index, int side, BRect& rect) const
	{
		float top, bottom;
		_ChunkExtent(fChunks[index], side, top, bottom);
		BRect visible = Bounds() & _VisibleBounds(side);
		if (!visible.IsValid() || bottom < visible.top || top > visible.bottom)
			return false;
		float y = std::max(top, visible.top);
		y = std::min(y, visible.bottom - 13.0f);
		float x = side == 0 ? Bounds().left + 1.0f : Bounds().right - 14.0f;
		rect = BRect(x, y + 3.0f, x + 13.0f, y + 16.0f);
		return true;
	}

	void _HitTest(BPoint where, int32& index, int32& side) const
	{
		index = side = -1;
		if (!Bounds().Contains(where))
			return;
		for (size_t i = 0; i < fChunks.size(); i++) {
			for (int32 s = 0; s < 2; s++) {
				BRect button;
				if (_ButtonRect(i, s, button) && button.Contains(where)) {
					index = (int32)i;
					side = s;
					return;
				}
			}
		}
	}

	void _DrawArrow(BRect rect, int side, bool hover)
	{
		if (hover) {
			SetHighColor(255, 255, 255);
			FillRoundRect(rect, 2, 2);
			SetHighColor(130, 100, 40);
			StrokeRoundRect(rect, 2, 2);
		}
		float centerX = floorf((rect.left + rect.right) / 2.0f);
		float centerY = floorf((rect.top + rect.bottom) / 2.0f);
		float direction = side == 0 ? 1.0f : -1.0f;
		BPoint points[] = {
			BPoint(centerX - direction * 5, centerY - 1),
			BPoint(centerX + direction, centerY - 1),
			BPoint(centerX + direction, centerY - 4),
			BPoint(centerX + direction * 5, centerY),
			BPoint(centerX + direction, centerY + 4),
			BPoint(centerX + direction, centerY + 1),
			BPoint(centerX - direction * 5, centerY + 1)
		};
		SetHighColor(25, 25, 25);
		FillPolygon(points, 7);
	}

	MergeFileView* fOwner;
	DifferenceTextView* fViews[2];
	std::vector<DifferenceChunk> fChunks;
	int32 fHoverIndex;
	int32 fHoverSide;
	int32 fPressedIndex;
	int32 fPressedSide;
	BPoint fMousePosition;
	bool fMouseInside;
};


class FilePathSplitView : public BSplitView {
public:
	FilePathSplitView()
		:
		BSplitView(B_HORIZONTAL, B_USE_DEFAULT_SPACING),
		fContentRow(NULL),
		fLinksView(NULL),
		fUpdatePending(false)
	{
		SetName("file_path_split");
		fFileRows[0] = fFileRows[1] = NULL;
	}

	void SetContent(BView* leftRow, BView* rightRow, BGroupView* contentRow,
		DifferenceLinksView* linksView)
	{
		fFileRows[0] = leftRow;
		fFileRows[1] = rightRow;
		fContentRow = contentRow;
		fLinksView = linksView;
	}

	void AttachedToWindow() override
	{
		BSplitView::AttachedToWindow();
		_RequestUpdate();
	}

	void MouseMoved(BPoint where, uint32 transit, const BMessage* message) override
	{
		BRect oldFrame = fFileRows[0] != NULL ? fFileRows[0]->Frame() : BRect();
		BSplitView::MouseMoved(where, transit, message);
		if (fFileRows[0] != NULL && fFileRows[0]->Frame() != oldFrame)
			_RequestUpdate();
	}

	void MessageReceived(BMessage* message) override
	{
		if (message->what == UPDATE_SPLIT_GEOMETRY) {
			fUpdatePending = false;
			_UpdateContent();
		} else
			BSplitView::MessageReceived(message);
	}

protected:
	void DoLayout() override
	{
		BSplitView::DoLayout();
		_RequestUpdate();
	}

private:
	void _RequestUpdate()
	{
		if (fUpdatePending || Looper() == NULL)
			return;
		status_t status = Looper()->PostMessage(UPDATE_SPLIT_GEOMETRY, this);
		if (status == B_OK)
			fUpdatePending = true;
		else
			fprintf(stderr, "Unable to update comparison split: %d\n", status);
	}

	void _UpdateContent()
	{
		if (fContentRow == NULL || fLinksView == NULL
			|| fFileRows[0] == NULL || fFileRows[1] == NULL)
			return;

		BGroupLayout* layout = fContentRow->GroupLayout();
		BPoint leftEdge = fFileRows[0]->ConvertToScreen(
			BPoint(fFileRows[0]->Bounds().right, 0));
		BPoint rightEdge = fFileRows[1]->ConvertToScreen(B_ORIGIN);
		BPoint contentOrigin = fContentRow->ConvertToScreen(B_ORIGIN);
		float splitCenter = (leftEdge.x + rightEdge.x) / 2.0f;
		float linkCenter = fLinksView->ConvertToScreen(
			BPoint(fLinksView->Bounds().Width() / 2.0f, 0)).x;
		if (fabsf(splitCenter - linkCenter) < 1.0f)
			return;

		float spacing = layout->Spacing();
		float linkWidth = fLinksView->Bounds().Width() + 1.0f;
		float available = fContentRow->Bounds().Width() + 1.0f
			- linkWidth - 2.0f * spacing;
		if (available <= 0.0f)
			return;

		float leftWidth = splitCenter - contentOrigin.x - spacing
			- (linkWidth - 1.0f) / 2.0f;
		leftWidth = std::max(0.0f, std::min(leftWidth, available));
		if (fabsf(layout->ItemWeight(0) - leftWidth) < 0.1f
			&& fabsf(layout->ItemWeight(2) - (available - leftWidth)) < 0.1f)
			return;
		layout->SetItemWeight(0, leftWidth);
		layout->SetItemWeight(2, available - leftWidth);
		fContentRow->Relayout();
	}

	BView* fFileRows[2];
	BGroupView* fContentRow;
	DifferenceLinksView* fLinksView;
	bool fUpdatePending;
};


MergeFileView::MergeFileView(const char* name)
	:
	BView(name, B_WILL_DRAW | B_SUPPORTS_LAYOUT),
	fFindFields{NULL, NULL},
	fFindRows{NULL, NULL},
	fFindNextButtons{NULL, NULL},
	fFindPrevButtons{NULL, NULL},
	fLastFocusedSide(0),
	fFileFields{NULL, NULL},
	fFileButtons{NULL, NULL},
	fTextViews{NULL, NULL},
	fLinksView(NULL),
	fOverviewMaps{NULL, NULL},
	fActiveSide(-1),
	fDiffUpdatePending(false),
	fDiffNeedsUpdate(false),
	fIgnoreWhitespace(false),
	fTextFilters(DefaultTextFilters()),
	fShowWhitespace(false),
	fShowLineNumbers(false),
	fShowOverviewMaps(true),
	fOverviewUnitCount{-1, -1},
	fOverviewDataVersion{0, 0}
{
	SetResizingMode(B_FOLLOW_ALL);
	SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
	SetLayout(new BGroupLayout(B_VERTICAL, B_USE_DEFAULT_SPACING));

	DifferenceTextView* textViews[2] = {NULL, NULL};
	BScrollView* contentAreas[2] = {NULL, NULL};
	auto createFileRow = [this, &textViews, &contentAreas](
		const char* paneName,
		const char* fieldName, const char* buttonName,
							const char* contentName, uint32 browseMessage,
		int32 side) -> BView* {
		FindRowViews findViews = CreateFindRow(
			side == 0 ? "left_find_field" : "right_find_field",
			side == 0 ? "left_find_row" : "right_find_row", side, this);
		BTextControl* findField = findViews.field;
		BGroupView* findRow = findViews.row;
		fFindFields[side] = findField;
		fFindRows[side] = findRow;
		fFindNextButtons[side] = findViews.nextButton;
		fFindPrevButtons[side] = findViews.prevButton;

		BTextControl* fileField = new BTextControl(fieldName, B_TRANSLATE("File:"), "",
			NULL);
		fFileFields[side] = fileField;
		fileField->TextView()->AddFilter(
			CreateEnterKeyMessageFilter(LOAD_FILE, this));

		BVectorImageButton* fileButton = new BVectorImageButton(
			"folder_icon", BSize(16, 16), new BMessage(browseMessage));
		fileButton->SetName(buttonName);
		fFileButtons[side] = fileButton;
		status_t status = fileButton->InitCheck();
		if (status != B_OK) {
			fprintf(stderr, "Failed to load document icon for %s: %d\n",
				buttonName, status);
		}

		BGroupView* fileRow = new BGroupView(B_HORIZONTAL,
			B_USE_DEFAULT_SPACING);
		fileRow->SetName(paneName);
		BLayoutBuilder::Group<>(fileRow, B_HORIZONTAL, B_USE_DEFAULT_SPACING)
			.Add(fileField, 1.0f)
			.Add(fileButton, 0.0f);

		BGroupView* pane = new BGroupView(B_VERTICAL,
			B_USE_DEFAULT_SPACING);
		pane->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
		BLayoutBuilder::Group<>(pane, B_VERTICAL, B_USE_DEFAULT_SPACING)
			.Add(fileRow, 0.0f)
			.Add(findRow, 0.0f);

		DifferenceTextView* textView
			= new DifferenceTextView(contentName, this);
		textView->SetViewUIColor(B_DOCUMENT_BACKGROUND_COLOR);
		fTextViews[side] = textView;
		textViews[side] = textView;

		BString scrollName(paneName);
		scrollName << "_content_scroll";
		contentAreas[side] = new BScrollView(scrollName.String(),
			textView, 0, true, true, B_NO_BORDER);
		contentAreas[side]->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
		return pane;
	};

	BView* leftFileRow = createFileRow("left_file_row", "left_file_field",
		"left_file_button", "left_file_content", BROWSE_LEFT_FILE, 0);
	BView* rightFileRow = createFileRow("right_file_row", "right_file_field",
		"right_file_button", "right_file_content", BROWSE_RIGHT_FILE, 1);
	textViews[0]->SetOther(textViews[1]);
	textViews[1]->SetOther(textViews[0]);

	FilePathSplitView* filePathSplit = new FilePathSplitView();
	BLayoutBuilder::Split<>(filePathSplit)
		.Add(leftFileRow)
		.Add(rightFileRow);
	filePathSplit->SetCollapsible(false);

	fLinksView = new DifferenceLinksView(this, textViews[0], textViews[1]);
	BGroupView* contentRow = new BGroupView(B_HORIZONTAL, 0);
	BLayoutBuilder::Group<>(contentRow, B_HORIZONTAL, 0)
		.Add(contentAreas[0], 1.0f)
		.Add(fLinksView, 0.0f)
		.Add(contentAreas[1], 1.0f);
	filePathSplit->SetContent(leftFileRow, rightFileRow, contentRow, fLinksView);

	BGroupView* comparisonContent = new BGroupView(B_VERTICAL,
		B_USE_DEFAULT_SPACING);
	BLayoutBuilder::Group<>(comparisonContent, B_VERTICAL,
			B_USE_DEFAULT_SPACING)
		.Add(filePathSplit, 0.0f)
		.Add(contentRow, 1.0f);

	// The maps sit on the window edges, outside of their own pane.
	fOverviewMaps[0] = new OverviewMapView("left_overview_map");
	fOverviewMaps[1] = new OverviewMapView("right_overview_map");
	fOverviewMaps[0]->SetMapShown(fShowOverviewMaps);
	fOverviewMaps[1]->SetMapShown(fShowOverviewMaps);

	BLayoutBuilder::Group<>(this, B_HORIZONTAL, 0.0f)
		.SetInsets(0, B_USE_WINDOW_SPACING, 0, 0)
		.Add(fOverviewMaps[0], 0.0f)
		.Add(comparisonContent, 1.0f)
		.Add(fOverviewMaps[1], 0.0f);
}


MergeFileView::~MergeFileView()
{
}


void
MergeFileView::AttachedToWindow()
{
	BView::AttachedToWindow();
	_UpdateTabLabel();
	BMessenger target(this);
	for (int32 side = 0; side < 2; side++) {
		if (fFileButtons[side] != NULL) {
			status_t status = fFileButtons[side]->SetTarget(target);
			if (status != B_OK) {
				fprintf(stderr, "Unable to target file browse button: %d\n",
					status);
			}
		}
		if (fFindNextButtons[side] != NULL)
			fFindNextButtons[side]->SetTarget(target);
		if (fFindPrevButtons[side] != NULL)
			fFindPrevButtons[side]->SetTarget(target);
		if (fFindFields[side] != NULL)
			fFindFields[side]->SetTarget(target);
	}
	if (fDiffNeedsUpdate)
		_RequestDiffUpdate();
	UpdateOverviewMaps();
}


void
MergeFileView::DetachedFromWindow()
{
	if (fDiffUpdatePending) {
		fDiffUpdatePending = false;
		fDiffNeedsUpdate = true;
	}
	BView::DetachedFromWindow();
}


void
MergeFileView::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case BROWSE_LEFT_FILE:
		case BROWSE_RIGHT_FILE:
		{
			int32 side = message->what == BROWSE_LEFT_FILE ? 0 : 1;
			MergeWindow* mergeWindow = dynamic_cast<MergeWindow*>(Window());
			BFilePanel* panel = mergeWindow != NULL
				? mergeWindow->OpenPanel() : NULL;
			if (panel == NULL) {
				fprintf(stderr, "Unable to allocate file selection panel\n");
				break;
			}
			BMessage selection(side == 0 ? SELECT_LEFT_FILE
				: SELECT_RIGHT_FILE);
			panel->SetTarget(BMessenger(this));
			panel->SetMessage(&selection);
			panel->SetNodeFlavors(B_FILE_NODE);
			panel->Refresh();
			panel->Show();
			break;
		}

		case LOAD_FILE:
			_LoadComparison();
			break;

		case RECOMPUTE_DIFF:
			fDiffUpdatePending = false;
			_RecomputeDiff();
			break;

		case SELECT_LEFT_FILE:
			_HandleFileSelection(message, true);
			break;

		case SELECT_RIGHT_FILE:
			_HandleFileSelection(message, false);
			break;

		case FIND_NEXT:
		case FIND_PREV:
		{
			int32 side = fLastFocusedSide;
			if (message->FindInt32("side", &side) != B_OK
				|| side < 0 || side > 1) {
				side = fLastFocusedSide;
			}
			_FindMatch(side, message->what == FIND_NEXT);
			break;
		}

		case FIND_CHANGED:
		{
			int32 side = fLastFocusedSide;
			if (message->FindInt32("side", &side) != B_OK
				|| side < 0 || side > 1) {
				side = fLastFocusedSide;
			}
			const char* text = fFindFields[side] != NULL
				? fFindFields[side]->Text() : NULL;
			if (text != NULL && strlen(text) >= 3)
				_FindMatch(side, true, true);
			break;
		}

		default:
			BView::MessageReceived(message);
			break;
	}
}


void
MergeFileView::LoadFiles(const char* leftPath, const char* rightPath)
{
	fFileFields[0]->SetText(leftPath != NULL ? leftPath : "");
	fFileFields[1]->SetText(rightPath != NULL ? rightPath : "");

	BLooper* looper = Looper();
	if (looper == NULL) {
		fprintf(stderr, "Cannot load files before file comparison is attached\n");
		return;
	}

	status_t status = looper->PostMessage(LOAD_FILE, this);
	if (status != B_OK) {
		fprintf(stderr, "Unable to post initial file load request: %d\n",
			status);
	}
}


void
MergeFileView::SetIgnoreWhitespace(bool ignoreWhitespace)
{
	if (fIgnoreWhitespace == ignoreWhitespace)
		return;

	fIgnoreWhitespace = ignoreWhitespace;
	_RequestDiffUpdate();
}


void
MergeFileView::SetTextFilters(const TextFilterList& filters)
{
	if (TextFilterListsEqual(fTextFilters, filters))
		return;

	fTextFilters = filters;
	_RequestDiffUpdate();
}


void
MergeFileView::SetShowWhitespace(bool showWhitespace)
{
	if (fShowWhitespace == showWhitespace)
		return;

	fShowWhitespace = showWhitespace;
	fTextViews[0]->SetShowWhitespace(showWhitespace);
	fTextViews[1]->SetShowWhitespace(showWhitespace);
}


void
MergeFileView::SetShowLineNumbers(bool showLineNumbers)
{
	if (fShowLineNumbers == showLineNumbers)
		return;

	fShowLineNumbers = showLineNumbers;
	fTextViews[0]->SetShowLineNumbers(showLineNumbers);
	fTextViews[1]->SetShowLineNumbers(showLineNumbers);
}


void
MergeFileView::SetShowOverviewMaps(bool showOverviewMaps)
{
	if (fShowOverviewMaps == showOverviewMaps)
		return;

	fShowOverviewMaps = showOverviewMaps;
	for (int32 side = 0; side < 2; side++) {
		if (fOverviewMaps[side] != NULL)
			fOverviewMaps[side]->SetMapShown(showOverviewMaps);
	}
	UpdateOverviewMaps();
	_InvalidateLinks();
}


void
MergeFileView::UpdateOverviewMaps()
{
	if (!fShowOverviewMaps || fOverviewMaps[0] == NULL
		|| fOverviewMaps[1] == NULL) {
		return;
	}

	for (int32 side = 0; side < 2; side++) {
		DifferenceTextView* view = fTextViews[side];
		int32 unitCount = std::max(1, view->CountLines());
		uint64 version = view->DifferenceVersion();

		// Scrolling and resizing do not change the difference data. Only
		// rebuild the range lists when the difference or line count changes.
		if (fOverviewUnitCount[side] != unitCount
			|| fOverviewDataVersion[side] != version) {
			fOverviewUnitCount[side] = unitCount;
			fOverviewDataVersion[side] = version;

			std::vector<OverviewRange>& changed = fOverviewChanged[side];
			std::vector<OverviewRange>& inserted = fOverviewAdded[side];
			const std::vector<LineRange>& differenceRanges
				= view->DifferenceRanges();
			const std::vector<LineRange>& insertedRanges
				= view->InsertedRanges();
			changed.clear();
			changed.reserve(differenceRanges.size());
			for (const LineRange& range : differenceRanges)
				changed.push_back({range.start, range.end});
			inserted.clear();
			inserted.reserve(insertedRanges.size());
			for (const LineRange& range : insertedRanges)
				inserted.push_back({range.start, range.end});

			fOverviewMaps[side]->SetData(unitCount, changed, inserted);
		}

		float start;
		float end;
		OverviewMapView::ComputeViewport(view, start, end);
		fOverviewMaps[side]->SetViewport(start, end);
	}
}

bool
MergeFileView::HasDifferences() const
{
	return !fDiffUpdatePending && !fDiffNeedsUpdate && fLinksView != NULL
		&& !fLinksView->Chunks().empty();
}


int32
MergeFileView::_ChunkAtCaret(int32 side) const
{
	if (fDiffUpdatePending || fDiffNeedsUpdate || fLinksView == NULL
		|| side < 0 || side > 1 || fTextViews[side] == NULL) {
		return -1;
	}
	const std::vector<DifferenceChunk>& chunks = fLinksView->Chunks();
	if (chunks.empty())
		return -1;

	DifferenceTextView* view = fTextViews[side];
	int32 start;
	int32 end;
	view->GetSelection(&start, &end);
	int32 offset = start;
	int32 length = view->TextLength();
	for (size_t i = 0; i < chunks.size(); i++) {
		const LineRange& range = chunks[i].bytes[side];
		if (range.start < 0 || range.end < range.start || range.end > length)
			continue;
		if (range.start == range.end) {
			if (offset == range.start)
				return (int32)i;
			continue;
		}
		if (offset >= range.start && offset < range.end)
			return (int32)i;
		if (offset == range.end && range.end == length
			&& view->ByteAt(range.end - 1) != '\n') {
			return (int32)i;
		}
	}
	return -1;
}


bool
MergeFileView::CanCopyFromSide(int32 side) const
{
	if (fDiffUpdatePending || fDiffNeedsUpdate || fLinksView == NULL
		|| side < 0 || side > 1 || fTextViews[side] == NULL) {
		return false;
	}
	if (Window() == NULL || Window()->CurrentFocus() != fTextViews[side])
		return false;
	return _ChunkAtCaret(side) >= 0;
}


bool
MergeFileView::CopyFromSide(int32 side)
{
	if (!CanCopyFromSide(side)) {
		fprintf(stderr, "No difference at insertion point to copy\n");
		return false;
	}
	int32 index = _ChunkAtCaret(side);
	if (index < 0)
		return false;
	_MergeChunk(index, side);
	return true;
}


void
MergeFileView::_UpdateNavigationState()
{
	MergeWindow* window = dynamic_cast<MergeWindow*>(Window());
	if (window != NULL)
		window->UpdateNavigationState();
}


void
MergeFileView::NavigateDifference(bool forward)
{
	if (!HasDifferences()) {
		fprintf(stderr, "Cannot navigate without file differences\n");
		return;
	}
	const std::vector<DifferenceChunk>& chunks = fLinksView->Chunks();
	int32 side = fActiveSide >= 0 ? fActiveSide : 0;
	int32 index = 0;
	if (fActiveSide >= 0) {
		int32 start;
		int32 end;
		fTextViews[side]->GetSelection(&start, &end);
		int32 position = forward ? end : start;
		if (forward) {
			for (size_t i = 0; i < chunks.size(); i++) {
				if (chunks[i].bytes[side].start > position) {
					index = (int32)i;
					break;
				}
			}
		} else {
			index = (int32)chunks.size() - 1;
			for (int32 i = (int32)chunks.size() - 1; i >= 0; i--) {
				if (chunks[i].bytes[side].start < position) {
					index = i;
					break;
				}
			}
		}
	}
	DifferenceTextView* view = fTextViews[side];
	int32 offset = chunks[index].bytes[side].start;
	view->MakeFocus();
	view->Select(offset, offset);
	view->ScrollToSelection();
	float lineHeight = 0.0f;
	BPoint point = view->PointAt(offset, &lineHeight);
	view->ScrollTo(BPoint(view->Bounds().left,
		point.y + lineHeight / 2.0f - (view->Bounds().Height() + 1.0f) / 2.0f));
}

bool
MergeFileView::ActivePaneModified() const
{
	return PaneModified(fActiveSide);
}


const char*
MergeFileView::ActiveFilePath() const
{
	return FilePath(fActiveSide);
}


status_t
MergeFileView::SaveActiveFile()
{
	return SaveFile(fActiveSide);
}


bool
MergeFileView::PaneModified(int32 side) const
{
	return side >= 0 && side < 2 && fTextViews[side]->IsModified();
}


const char*
MergeFileView::FilePath(int32 side) const
{
	return side >= 0 && side < 2 ? fLoadedPaths[side].String() : "";
}


status_t
MergeFileView::SaveFile(int32 side)
{
	if (!PaneModified(side))
		return B_BAD_VALUE;

	const char* path = FilePath(side);
	if (path[0] == '\0') {
		fprintf(stderr, "Cannot save a pane without a loaded file path\n");
		return B_ENTRY_NOT_FOUND;
	}

	BFile file(path, B_WRITE_ONLY);
	status_t status = file.InitCheck();
	DifferenceTextView* text = fTextViews[side];
	int32 length = text->TextLength();
	int32 offset = 0;
	while (status == B_OK && offset < length) {
		ssize_t written = file.Write(text->Text() + offset, length - offset);
		if (written <= 0)
			status = written < 0 ? (status_t)written : B_IO_ERROR;
		else
			offset += written;
	}
	if (status == B_OK)
		status = file.SetSize(length);
	if (status == B_OK)
		status = file.Sync();
	if (status != B_OK) {
		fprintf(stderr, "Unable to save file '%s': %d\n", path, status);
		return status;
	}

	text->MarkSaved();
	_TextChanged();
	return B_OK;
}


void
MergeFileView::SwapPanes()
{
	BString leftPath(fFileFields[0]->Text());
	fFileFields[0]->SetText(fFileFields[1]->Text());
	fFileFields[1]->SetText(leftPath.String());

	BString path(fLoadedPaths[0]);
	fLoadedPaths[0] = fLoadedPaths[1];
	fLoadedPaths[1] = path;

	fTextViews[0]->SwapContentsWith(fTextViews[1]);

	_TextChanged();
	_RequestDiffUpdate();
}


void
MergeFileView::_LoadComparison()
{
	BString contents[2];
	BString loadedPaths[2];
	bool hasPath = false;
	for (int32 side = 0; side < 2; side++) {
		const char* path = fFileFields[side]->Text();
		if (path[0] == '\0')
			continue;

		hasPath = true;
		BPath loadedPath;
		status_t status = loadedPath.SetTo(path);
		if (status != B_OK) {
			fprintf(stderr, "Unable to resolve comparison path '%s': %d\n",
				path, status);
			return;
		}
		loadedPaths[side] = loadedPath.Path();
		status = LoadFileContents(loadedPaths[side].String(), &contents[side]);
		if (status != B_OK)
			return;
	}
	if (!hasPath) {
		fprintf(stderr, "Enter at least one file path to load\n");
		return;
	}

	for (int32 side = 0; side < 2; side++) {
		fLoadedPaths[side] = loadedPaths[side];
		fTextViews[side]->SetContents(contents[side].String(),
			contents[side].Length());
		fTextViews[side]->ScrollTo(B_ORIGIN);
	}
	_TextChanged();
	_RequestDiffUpdate();

	BMessage recent(M_RECORD_RECENT_FILE_DIFF);
	status_t status = recent.AddString("left_path", fFileFields[0]->Text());
	if (status == B_OK)
		status = recent.AddString("right_path", fFileFields[1]->Text());
	BMessenger target(Window());
	if (status == B_OK)
		status = target.SendMessage(&recent);
	if (status != B_OK) {
		fprintf(stderr, "Unable to record recent file comparison: %d\n",
			status);
	}
}

void
MergeFileView::_TextChanged()
{
	MergeWindow* window = dynamic_cast<MergeWindow*>(Window());
	if (window != NULL) {
		_UpdateTabLabel();
		window->UpdateSaveState();
	}
}


void
MergeFileView::SetFocusedSide(int32 side)
{
	if (side >= 0 && side <= 1)
		fLastFocusedSide = side;
}


void
MergeFileView::ShowFind()
{
	int32 side = fActiveSide >= 0 ? fActiveSide : fLastFocusedSide;
	BView* focus = Window() != NULL ? Window()->CurrentFocus() : NULL;
	for (int32 i = 0; i < 2; i++) {
		if (focus == NULL)
			continue;
		if ((fFindFields[i] != NULL
				&& (focus == fFindFields[i]
					|| focus == fFindFields[i]->TextView()))
			|| (fTextViews[i] != NULL && focus == fTextViews[i])
			|| (fFileFields[i] != NULL
				&& (focus == fFileFields[i]
					|| focus == fFileFields[i]->TextView()))) {
			side = i;
		}
	}

	fLastFocusedSide = side;
	ShowFindRows(fFindRows, fFindFields, side);
}


void
MergeFileView::_FindMatch(int32 side, bool forward, bool fromStart)
{
	if (side < 0 || side > 1 || fTextViews[side] == NULL
		|| fFindFields[side] == NULL) {
		return;
	}
	const char* searchText = fFindFields[side]->Text();
	if (searchText == NULL || searchText[0] == '\0')
		return;

	DifferenceTextView* view = fTextViews[side];
	const char* text = view->Text();
	int32 length = view->TextLength();
	int32 needleLength = (int32)strlen(searchText);
	if (text == NULL || length <= 0 || needleLength > length)
		return;

	std::vector<int32> matches;
	for (int32 start = 0; start <= length - needleLength; start++) {
		if (ContainsCaseInsensitive(text + start, needleLength, searchText,
				needleLength)) {
			matches.push_back(start);
		}
	}
	if (matches.empty())
		return;

	int32 selStart;
	int32 selEnd;
	view->GetSelection(&selStart, &selEnd);
	int32 chosen = -1;
	if (fromStart) {
		chosen = forward ? matches.front() : matches.back();
	} else if (forward) {
		for (int32 pos : matches) {
			if ((selStart == selEnd && pos >= selStart) || pos > selStart) {
				chosen = pos;
				break;
			}
		}
		if (chosen < 0)
			chosen = matches.front();
	} else {
		for (auto it = matches.rbegin(); it != matches.rend(); ++it) {
			if (*it < selStart) {
				chosen = *it;
				break;
			}
		}
		if (chosen < 0)
			chosen = matches.back();
	}

	view->Select(chosen, chosen + needleLength);
	view->ScrollToSelection();
	_UpdateNavigationState();
}


void
MergeFileView::_SetActiveTextView(DifferenceTextView* view)
{
	for (int32 side = 0; side < 2; side++) {
		if (fTextViews[side] == view) {
			fActiveSide = side;
			fLastFocusedSide = side;
			HideFindRows(fFindRows);
			MergeWindow* window = dynamic_cast<MergeWindow*>(Window());
			if (window != NULL) {
				window->UpdateSaveState();
				window->UpdateNavigationState();
			}
			return;
		}
	}
}


void
MergeFileView::_RequestDiffUpdate()
{
	if (fLinksView != NULL)
		fLinksView->SetChunks({});
	MergeWindow* window = dynamic_cast<MergeWindow*>(Window());
	if (window != NULL)
		window->UpdateNavigationState();
	if (fDiffUpdatePending)
		return;

	BLooper* looper = Looper();
	if (looper == NULL) {
		fDiffNeedsUpdate = true;
		return;
	}

	fDiffNeedsUpdate = false;
	fDiffUpdatePending = true;
	status_t status = looper->PostMessage(RECOMPUTE_DIFF, this);
	if (status != B_OK) {
		fDiffUpdatePending = false;
		fDiffNeedsUpdate = true;
		fprintf(stderr, "Unable to post file difference update: %d\n", status);
	}
}


void
MergeFileView::_RecomputeDiff()
{
	DiffResult result = ComputeLineDiff(fTextViews[0]->Text(),
		fTextViews[0]->TextLength(), fTextViews[1]->Text(),
		fTextViews[1]->TextLength(), fIgnoreWhitespace, fTextFilters);
	fTextViews[0]->SetDifferenceData(result.leftDifferences,
		result.leftInsertions, result.leftCharacterDifferences,
		result.leftToRight);
	fTextViews[1]->SetDifferenceData(result.rightDifferences,
		result.rightInsertions, result.rightCharacterDifferences,
		result.rightToLeft);
	fLinksView->SetChunks(result.chunks);
	UpdateOverviewMaps();
	MergeWindow* window = dynamic_cast<MergeWindow*>(Window());
	if (window != NULL)
		window->UpdateNavigationState();
}


void
MergeFileView::_InvalidateLinks()
{
	if (fLinksView != NULL)
		fLinksView->GeometryChanged();
	UpdateOverviewMaps();
}


void
MergeFileView::_MergeChunk(int32 index, int32 sourceSide)
{
	const std::vector<DifferenceChunk>& chunks = fLinksView->Chunks();
	if (fDiffUpdatePending || index < 0 || index >= (int32)chunks.size()
		|| sourceSide < 0 || sourceSide > 1) {
		fprintf(stderr, "Cannot merge a stale or invalid difference\n");
		return;
	}

	DifferenceChunk chunk = chunks[index];
	int32 targetSide = 1 - sourceSide;
	DifferenceTextView* source = fTextViews[sourceSide];
	DifferenceTextView* target = fTextViews[targetSide];
	const LineRange& from = chunk.bytes[sourceSide];
	const LineRange& to = chunk.bytes[targetSide];
	if (from.start < 0 || from.end < from.start
		|| from.end > source->TextLength() || to.start < 0
		|| to.end < to.start || to.end > target->TextLength()) {
		fprintf(stderr, "Cannot merge invalid difference offsets\n");
		return;
	}
	std::string text(source->Text() + from.start, from.end - from.start);
	int64 newLength = (int64)target->TextLength() - (to.end - to.start)
		+ text.size();
	if (text.find('\0') != std::string::npos || newLength > target->MaxBytes()) {
		(new BAlert("Merge failed", "The chunk contains unsupported text or "
			"would exceed the text view's size limit.", "OK", NULL, NULL,
			B_WIDTH_AS_USUAL, B_WARNING_ALERT))->Go();
		return;
	}

	target->Merge(to.start, to.end, text);
	target->MakeFocus();
}


void
MergeFileView::_UpdateTabLabel()
{
	const char* paths[2] = {fLoadedPaths[0].String(), fLoadedPaths[1].String()};
	BPath pathObjects[2];
	const char* leaves[2] = {"", ""};
	for (int32 side = 0; side < 2; side++) {
		if (paths[side][0] == '\0')
			continue;

		status_t status = pathObjects[side].SetTo(paths[side]);
		if (status != B_OK) {
			fprintf(stderr, "Unable to resolve comparison path '%s': %d\n",
				paths[side], status);
			return;
		}
		leaves[side] = pathObjects[side].Leaf();
		if (leaves[side][0] == '\0')
			leaves[side] = pathObjects[side].Path();
	}

	BView* parent = Parent();
	BView* tabViewParent = parent != NULL ? parent->Parent() : NULL;
	BTabView* tabView = dynamic_cast<BTabView*>(tabViewParent);
	if (tabView == NULL) {
		fprintf(stderr, "Unable to find file comparison tab view\n");
		return;
	}

	for (int32 i = 0; i < tabView->CountTabs(); i++) {
		if (tabView->ViewForTab(i) != this)
			continue;

		IconTab* tab = dynamic_cast<IconTab*>(tabView->TabAt(i));
		if (tab == NULL) {
			fprintf(stderr, "File comparison tab has an unexpected type\n");
			return;
		}

		// TODO: should be improved to have the names of the parent directories first, like:
		// [cosmoe : haiku] ByteOrder.h
		const char* labelText = leaves[0][0] != '\0' ? leaves[0]
			: (leaves[1][0] != '\0' ? leaves[1] : B_TRANSLATE("File Comparison"));
		BString label(labelText);
		if (fTextViews[0]->IsModified() || fTextViews[1]->IsModified())
			label << "*";
		tab->SetLabel(label.String());
		return;
	}

	fprintf(stderr, "Unable to find tab for file comparison view\n");
}


void
MergeFileView::_HandleFileSelection(BMessage* message, bool leftSide)
{
	if (message == NULL) {
		fprintf(stderr, "File panel selection has no message\n");
		return;
	}

	type_code refsType;
	int32 refsCount;
	status_t status = message->GetInfo("refs", &refsType, &refsCount);
	if (status != B_OK || refsType != B_REF_TYPE || refsCount != 1) {
		fprintf(stderr, "File selection must contain exactly one ref"
			" (status %d, count %d)\n", status,
			status == B_OK ? refsCount : 0);
		return;
	}

	entry_ref ref;
	status = message->FindRef("refs", 0, &ref);
	if (status != B_OK) {
		fprintf(stderr, "Unable to read selected file ref: %d\n", status);
		return;
	}

	BEntry entry(&ref, true);
	status = entry.InitCheck();
	if (status != B_OK || !entry.IsFile()) {
		fprintf(stderr, "Selected entry is not a valid file: %d\n", status);
		return;
	}

	BPath path(&entry);
	status = path.InitCheck();
	if (status != B_OK) {
		fprintf(stderr, "Unable to resolve selected file path: %d\n", status);
		return;
	}

	int32 side = leftSide ? 0 : 1;
	fFileFields[side]->SetText(path.Path());
}

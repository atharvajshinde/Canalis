// A small line diff for tool cards: Edit old/new strings, Write content, MultiEdit edits.
// Inputs are snippets the model sent, not whole files, so a plain LCS is fast enough.
#pragma once

#include <QString>
#include <QVariantList>

#include <vector>

namespace canalis::diff {

struct Line {
    enum class Kind { Context, Added, Removed, Gap };
    Kind kind = Kind::Context;
    int oldNo = 0; // 1-based line in the old text, 0 if none
    int newNo = 0; // 1-based line in the new text, 0 if none
    QString text;  // for Gap: "N unchanged lines"
};

struct Result {
    std::vector<Line> lines;
    int added = 0;
    int removed = 0;
    bool truncated = false; // more lines than `maxLines`; the rest were dropped
};

// Unified diff of two texts. Unchanged runs longer than 2*context are folded into a Gap line.
// If the texts are too big for an LCS (more than ~4M line pairs after trimming the common
// head and tail), it falls back to "all removed, then all added".
Result diffLines(const QString &oldText, const QString &newText, int context = 3, int maxLines = 400);

// Every line of `text` as added (a new file).
Result addedLines(const QString &text, int maxLines = 400);

// Appends `other` to `into`, with a Gap line between them when both are non-empty.
void append(Result &into, const Result &other, const QString &gapText = {});

// For QML: a list of maps {kind: " "|"+"|"-"|"~", oldNo, newNo, text}.
QVariantList toVariantList(const Result &result);

} // namespace canalis::diff

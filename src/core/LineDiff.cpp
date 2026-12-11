#include "LineDiff.h"

#include <QStringList>
#include <QVariantMap>

#include <algorithm>

namespace canalis::diff {

namespace {

constexpr qint64 kMaxLcsCells = 4'000'000;

QStringList splitLines(const QString &text)
{
    if (text.isEmpty())
        return {};
    QStringList lines = text.split(u'\n');
    if (lines.size() > 1 && lines.last().isEmpty())
        lines.removeLast(); // a trailing newline is not an extra empty line
    return lines;
}

QString gapText(int n)
{
    return n == 1 ? QStringLiteral("1 unchanged line") : QStringLiteral("%1 unchanged lines").arg(n);
}

// Raw edit script without folding: Context/Added/Removed lines.
std::vector<Line> editScript(const QStringList &a, const QStringList &b)
{
    std::vector<Line> out;
    const qsizetype n = a.size();
    const qsizetype m = b.size();

    // Common head and tail first: Edit snippets usually differ only in the middle.
    qsizetype head = 0;
    while (head < n && head < m && a[head] == b[head])
        ++head;
    qsizetype tail = 0;
    while (tail < n - head && tail < m - head && a[n - 1 - tail] == b[m - 1 - tail])
        ++tail;

    for (qsizetype i = 0; i < head; ++i)
        out.push_back({Line::Kind::Context, int(i + 1), int(i + 1), a[i]});

    const qsizetype an = n - head - tail;
    const qsizetype bm = m - head - tail;
    if (an * bm > kMaxLcsCells) {
        for (qsizetype i = 0; i < an; ++i)
            out.push_back({Line::Kind::Removed, int(head + i + 1), 0, a[head + i]});
        for (qsizetype j = 0; j < bm; ++j)
            out.push_back({Line::Kind::Added, 0, int(head + j + 1), b[head + j]});
    } else if (an > 0 || bm > 0) {
        // lcs[i][j] = LCS length of a[head+i..] and b[head+j..]
        const qsizetype w = bm + 1;
        std::vector<int> lcs(static_cast<size_t>((an + 1) * w), 0);
        for (qsizetype i = an - 1; i >= 0; --i) {
            for (qsizetype j = bm - 1; j >= 0; --j) {
                const size_t at = static_cast<size_t>(i * w + j);
                lcs[at] = a[head + i] == b[head + j] ? lcs[static_cast<size_t>((i + 1) * w + j + 1)] + 1
                                                     : std::max(lcs[static_cast<size_t>((i + 1) * w + j)],
                                                                lcs[static_cast<size_t>(i * w + j + 1)]);
            }
        }
        qsizetype i = 0;
        qsizetype j = 0;
        while (i < an || j < bm) {
            if (i < an && j < bm && a[head + i] == b[head + j]) {
                out.push_back({Line::Kind::Context, int(head + i + 1), int(head + j + 1), a[head + i]});
                ++i;
                ++j;
            } else if (j < bm && (i == an || lcs[static_cast<size_t>(i * w + j + 1)] >= lcs[static_cast<size_t>((i + 1) * w + j)])) {
                out.push_back({Line::Kind::Added, 0, int(head + j + 1), b[head + j]});
                ++j;
            } else {
                out.push_back({Line::Kind::Removed, int(head + i + 1), 0, a[head + i]});
                ++i;
            }
        }
        // Show removals before additions inside each changed run, like `diff -u`.
        for (size_t k = 0; k < out.size();) {
            if (out[k].kind == Line::Kind::Context) {
                ++k;
                continue;
            }
            size_t end = k;
            while (end < out.size() && out[end].kind != Line::Kind::Context)
                ++end;
            std::stable_partition(out.begin() + static_cast<std::ptrdiff_t>(k),
                                  out.begin() + static_cast<std::ptrdiff_t>(end),
                                  [](const Line &l) { return l.kind == Line::Kind::Removed; });
            k = end;
        }
    }

    for (qsizetype t = 0; t < tail; ++t)
        out.push_back({Line::Kind::Context, int(n - tail + t + 1), int(m - tail + t + 1), a[n - tail + t]});
    return out;
}

void finish(Result &r, std::vector<Line> lines, int maxLines)
{
    for (const Line &l : lines) {
        if (l.kind == Line::Kind::Added)
            ++r.added;
        else if (l.kind == Line::Kind::Removed)
            ++r.removed;
    }
    if (maxLines > 0 && lines.size() > static_cast<size_t>(maxLines)) {
        lines.resize(static_cast<size_t>(maxLines));
        r.truncated = true;
    }
    r.lines = std::move(lines);
}

} // namespace

Result diffLines(const QString &oldText, const QString &newText, int context, int maxLines)
{
    const std::vector<Line> script = editScript(splitLines(oldText), splitLines(newText));

    // Keep context lines within `context` of a change; fold the rest.
    std::vector<bool> keep(script.size(), false);
    for (size_t i = 0; i < script.size(); ++i) {
        if (script[i].kind == Line::Kind::Context)
            continue;
        const size_t from = i >= static_cast<size_t>(context) ? i - static_cast<size_t>(context) : 0;
        const size_t to = std::min(script.size(), i + static_cast<size_t>(context) + 1);
        for (size_t k = from; k < to; ++k)
            keep[k] = true;
    }
    std::vector<Line> folded;
    for (size_t i = 0; i < script.size();) {
        if (keep[i]) {
            folded.push_back(script[i++]);
            continue;
        }
        size_t end = i;
        while (end < script.size() && !keep[end])
            ++end;
        const int run = static_cast<int>(end - i);
        // Folding a single line saves nothing.
        if (run == 1)
            folded.push_back(script[i]);
        else
            folded.push_back({Line::Kind::Gap, 0, 0, gapText(run)});
        i = end;
    }

    Result r;
    finish(r, std::move(folded), maxLines);
    return r;
}

Result addedLines(const QString &text, int maxLines)
{
    std::vector<Line> lines;
    const QStringList split = splitLines(text);
    lines.reserve(static_cast<size_t>(split.size()));
    for (qsizetype i = 0; i < split.size(); ++i)
        lines.push_back({Line::Kind::Added, 0, int(i + 1), split[i]});
    Result r;
    finish(r, std::move(lines), maxLines);
    return r;
}

void append(Result &into, const Result &other, const QString &gap)
{
    if (!into.lines.empty() && !other.lines.empty())
        into.lines.push_back({Line::Kind::Gap, 0, 0, gap});
    into.lines.insert(into.lines.end(), other.lines.begin(), other.lines.end());
    into.added += other.added;
    into.removed += other.removed;
    into.truncated = into.truncated || other.truncated;
}

QVariantList toVariantList(const Result &result)
{
    QVariantList out;
    out.reserve(static_cast<qsizetype>(result.lines.size()));
    for (const Line &l : result.lines) {
        QString kind;
        switch (l.kind) {
        case Line::Kind::Context:
            kind = QStringLiteral(" ");
            break;
        case Line::Kind::Added:
            kind = QStringLiteral("+");
            break;
        case Line::Kind::Removed:
            kind = QStringLiteral("-");
            break;
        case Line::Kind::Gap:
            kind = QStringLiteral("~");
            break;
        }
        out.append(QVariantMap{{QStringLiteral("kind"), kind},
                               {QStringLiteral("oldNo"), l.oldNo},
                               {QStringLiteral("newNo"), l.newNo},
                               {QStringLiteral("text"), l.text}});
    }
    return out;
}

} // namespace canalis::diff

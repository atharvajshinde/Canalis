// Code to Qt rich-text HTML with syntax colours.
// Uses KSyntaxHighlighting when Canalis is built with it (CANALIS_HAVE_KSYNTAX); otherwise plain escaped text.
#pragma once

#include <QString>

namespace canalis::markdown {

// Returns a <pre> fragment. `language` is the fence info string ("python", "c++", "sh"...), may be empty.
QString highlightCode(const QString &code, const QString &language, bool dark);

// True when built with KSyntaxHighlighting.
bool highlightingAvailable();

} // namespace canalis::markdown

#include "CliVersion.h"

#include <QRegularExpression>

namespace canalis::claudecode {

std::optional<CliVersion> CliVersion::parse(const QString &text)
{
    static const QRegularExpression re(QStringLiteral(R"((\d{1,9})\.(\d{1,9})\.(\d{1,9}))"));
    const QRegularExpressionMatch m = re.match(text);
    if (!m.hasMatch())
        return std::nullopt;
    return CliVersion{m.captured(1).toInt(), m.captured(2).toInt(), m.captured(3).toInt()};
}

QString CliVersion::toString() const
{
    return QStringLiteral("%1.%2.%3").arg(major).arg(minor).arg(patch);
}

} // namespace canalis::claudecode
